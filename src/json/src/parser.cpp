#include <charconv>
#include <cstdint>
#include <optional>
#include <string>

#include "blueprint/json/json.hpp"

namespace bp::json {

namespace {

// Bounded recursion: deeply nested input cannot exhaust the stack.
constexpr int kMaxDepth = 64;

// Not std::isdigit: char is signed on x86, and negative values are UB there.
bool is_digit(char c) { return c >= '0' && c <= '9'; }

std::optional<std::uint32_t> hex_value(char c) {
    if (c >= '0' && c <= '9') return static_cast<std::uint32_t>(c - '0');
    if (c >= 'a' && c <= 'f') return static_cast<std::uint32_t>(c - 'a' + 10);
    if (c >= 'A' && c <= 'F') return static_cast<std::uint32_t>(c - 'A' + 10);
    return std::nullopt;
}

// Appends a Unicode code point as 1 to 4 UTF-8 bytes.
void append_utf8(std::string& out, std::uint32_t cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) {}

    Result<Value> parse_document() {
        skip_whitespace();
        auto value = parse_value(0);
        if (!value) return value;
        skip_whitespace();
        if (pos_ != text_.size()) return error("unexpected trailing characters");
        return value;
    }

private:
    // ---- helpers ----------------------------------------------------------
    bool at_end() const { return pos_ >= text_.size(); }
    char peek() const { return at_end() ? '\0' : text_[pos_]; }

    void skip_whitespace() {
        while (!at_end()) {
            const char c = text_[pos_];
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r') break;
            ++pos_;
        }
    }

    std::unexpected<Error> error(std::string_view what) const {
        return fail("JSON parse error at offset " + std::to_string(pos_) + ": " + std::string(what));
    }

    // Consumes one or more digits; false if there is none.
    bool consume_digits() {
        if (!is_digit(peek())) return false;
        while (is_digit(peek())) ++pos_;
        return true;
    }

    // Reads the 4 hex digits after "\u".
    std::optional<std::uint32_t> parse_hex4() {
        if (text_.size() - pos_ < 4) return std::nullopt;
        std::uint32_t value = 0;
        for (int i = 0; i < 4; ++i) {
            const auto digit = hex_value(text_[pos_]);
            if (!digit) return std::nullopt;
            value = value * 16 + *digit;
            ++pos_;
        }
        return value;
    }

    // ---- grammar ----------------------------------------------------------
    Result<Value> parse_value(int depth) {
        if (depth > kMaxDepth) return error("nesting too deep");
        skip_whitespace();
        switch (peek()) {
            case '{': return parse_object(depth);
            case '[': return parse_array(depth);
            case '"': {
                auto s = parse_string();
                if (!s) return std::unexpected(s.error());
                return Value(std::move(*s));
            }
            case 't': return parse_literal("true", Value(true));
            case 'f': return parse_literal("false", Value(false));
            case 'n': return parse_literal("null", Value(nullptr));
            default:  return parse_number();
        }
    }

    Result<Value> parse_literal(std::string_view word, Value result) {
        if (text_.substr(pos_, word.size()) != word) return error("invalid literal");
        pos_ += word.size();
        return result;
    }

    // number = [-] ( 0 | 1-9 digits ) [ . digits ] [ (e|E) [+|-] digits ]
    Result<Value> parse_number() {
        const std::size_t start = pos_;

        if (peek() == '-') ++pos_;

        if (peek() == '0') {
            ++pos_;
        } else if (!consume_digits()) {
            return error("invalid number");
        }

        if (peek() == '.') {
            ++pos_;
            if (!consume_digits()) return error("invalid number: digit expected after '.'");
        }

        if (peek() == 'e' || peek() == 'E') {
            ++pos_;
            if (peek() == '+' || peek() == '-') ++pos_;
            if (!consume_digits()) return error("invalid number: digit expected in exponent");
        }

        double result = 0.0;
        const char* first = text_.data() + start;
        const char* last  = text_.data() + pos_;
        const auto [ptr, ec] = std::from_chars(first, last, result);
        if (ec != std::errc{} || ptr != last) return error("invalid number");
        return Value(result);
    }

    Result<std::string> parse_string() {
        ++pos_;  // opening quote
        std::string out;

        while (true) {
            if (at_end()) return error("unterminated string");
            const char c = text_[pos_];

            if (c == '"') {
                ++pos_;
                return out;
            }
            if (static_cast<unsigned char>(c) < 0x20) {
                return error("control character in string");
            }
            if (c != '\\') {
                out += c;
                ++pos_;
                continue;
            }

            ++pos_;  // backslash
            if (at_end()) return error("unterminated escape");
            const char esc = text_[pos_++];
            switch (esc) {
                case '"':  out += '"';  break;
                case '\\': out += '\\'; break;
                case '/':  out += '/';  break;
                case 'b':  out += '\b'; break;
                case 'f':  out += '\f'; break;
                case 'n':  out += '\n'; break;
                case 'r':  out += '\r'; break;
                case 't':  out += '\t'; break;
                case 'u': {
                    auto cp = parse_hex4();
                    if (!cp) return error("invalid \\u escape");

                    if (*cp >= 0xD800 && *cp <= 0xDBFF) {
                        // High surrogate: must be followed by \u + low surrogate.
                        if (text_.substr(pos_, 2) != "\\u") return error("unpaired surrogate");
                        pos_ += 2;
                        const auto low = parse_hex4();
                        if (!low || *low < 0xDC00 || *low > 0xDFFF) return error("invalid low surrogate");
                        *cp = 0x10000 + ((*cp - 0xD800) << 10) + (*low - 0xDC00);
                    } else if (*cp >= 0xDC00 && *cp <= 0xDFFF) {
                        return error("unpaired surrogate");
                    }
                    append_utf8(out, *cp);
                    break;
                }
                default:
                    return error("invalid escape sequence");
            }
        }
    }

    Result<Value> parse_array(int depth) {
        ++pos_;  // '['
        Array items;

        skip_whitespace();
        if (peek() == ']') {
            ++pos_;
            return Value(std::move(items));
        }

        while (true) {
            auto element = parse_value(depth + 1);
            if (!element) return element;
            items.push_back(std::move(*element));

            skip_whitespace();
            if (peek() == ',') {
                ++pos_;
                skip_whitespace();
                if (peek() == ']') return error("trailing comma in array");
                continue;
            }
            if (peek() == ']') {
                ++pos_;
                return Value(std::move(items));
            }
            return error("expected ',' or ']'");
        }
    }

    Result<Value> parse_object(int depth) {
        ++pos_;  // '{'
        Object members;

        skip_whitespace();
        if (peek() == '}') {
            ++pos_;
            return Value(std::move(members));
        }

        while (true) {
            skip_whitespace();
            if (peek() != '"') return error("expected string key");
            auto key = parse_string();
            if (!key) return std::unexpected(key.error());

            skip_whitespace();
            if (peek() != ':') return error("expected ':'");
            ++pos_;

            auto value = parse_value(depth + 1);
            if (!value) return value;
            members[std::move(*key)] = std::move(*value);  // duplicate keys: last wins

            skip_whitespace();
            if (peek() == ',') {
                ++pos_;
                skip_whitespace();
                if (peek() == '}') return error("trailing comma in object");
                continue;
            }
            if (peek() == '}') {
                ++pos_;
                return Value(std::move(members));
            }
            return error("expected ',' or '}'");
        }
    }

    std::string_view text_;
    std::size_t pos_ = 0;
};

}  // namespace

Result<Value> parse(std::string_view text) {
    return Parser(text).parse_document();
}

}  // namespace bp::json
