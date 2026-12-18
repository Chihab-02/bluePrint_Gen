#include "blueprint/xml/xml.hpp"

#include <charconv>
#include <cstdint>

namespace bp::xml {

const std::string* Element::attribute(std::string_view key) const {
    for (const auto& [k, v] : attributes) {
        if (k == key) return &v;
    }
    return nullptr;
}

std::string Element::attribute_or(std::string_view key, std::string_view fallback) const {
    const std::string* value = attribute(key);
    return value != nullptr ? *value : std::string(fallback);
}

const Element* Element::child(std::string_view child_name) const {
    for (const Element& c : children) {
        if (c.name == child_name) return &c;
    }
    return nullptr;
}

std::string Element::trimmed_text() const {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

namespace {

constexpr int kMaxDepth = 128;

bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

bool is_name_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == '_' || c == ':' || c == '-' || c == '.' || static_cast<unsigned char>(c) >= 0x80;
}

// XML 1.0 Char production (section 2.2), additionally excluding Unicode
// noncharacters (U+FDD0..U+FDEF and U+xxFFFE/U+xxFFFF in every plane).
bool is_allowed_char(std::uint32_t cp) {
    if (cp == 0x9 || cp == 0xA || cp == 0xD) return true;
    if (cp < 0x20) return false;
    if (cp >= 0xD800 && cp <= 0xDFFF) return false;
    if (cp > 0x10FFFF) return false;
    if (cp >= 0xFDD0 && cp <= 0xFDEF) return false;
    if ((cp & 0xFFFE) == 0xFFFE) return false;
    return true;
}

// Fails on values that have no UTF-8 encoding (surrogates, > U+10FFFF).
bool append_utf8(std::string& out, std::uint32_t cp) {
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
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
    return true;
}

class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) {}

    Result<Element> parse_document() {
        if (auto ok = skip_misc(); !ok) return std::unexpected(ok.error());
        if (peek() != '<') return error("expected root element");
        auto root = parse_element(0);
        if (!root) return root;
        if (auto ok = skip_misc(); !ok) return std::unexpected(ok.error());
        if (!at_end()) return error("unexpected content after root element");
        return root;
    }

private:
    bool at_end() const { return pos_ >= text_.size(); }
    char peek() const { return at_end() ? '\0' : text_[pos_]; }
    bool starts_with(std::string_view s) const { return text_.substr(pos_, s.size()) == s; }

    void skip_whitespace() {
        while (!at_end() && is_space(text_[pos_])) ++pos_;
    }

    std::unexpected<Error> error(std::string_view what) const {
        return fail("XML parse error at offset " + std::to_string(pos_) + ": " + std::string(what));
    }

    // Skips past `terminator`; fails if it never appears.
    Result<bool> skip_past(std::string_view terminator) {
        const auto end = text_.find(terminator, pos_);
        if (end == std::string_view::npos) return error("unterminated construct");
        pos_ = end + terminator.size();
        return true;
    }

    // Skips a DOCTYPE declaration without interpreting it. The internal subset
    // ([...]) may contain '>' inside declarations, quoted literals, comments and
    // processing instructions, so only a '>' outside all of those ends it.
    // Entities declared there are not expanded; references to them fail later
    // as unknown entities.
    Result<bool> skip_doctype() {
        pos_ += 9;  // "<!DOCTYPE"
        int bracket_depth = 0;
        while (!at_end()) {
            if (starts_with("<!--")) {
                if (auto ok = skip_past("-->"); !ok) return ok;
                continue;
            }
            if (starts_with("<?")) {
                if (auto ok = skip_past("?>"); !ok) return ok;
                continue;
            }
            const char c = text_[pos_];
            if (c == '"' || c == '\'') {
                const auto end = text_.find(c, pos_ + 1);
                if (end == std::string_view::npos) return error("unterminated literal in DOCTYPE");
                pos_ = end + 1;
                continue;
            }
            if (c == '[') {
                ++bracket_depth;
            } else if (c == ']') {
                if (bracket_depth == 0) return error("unbalanced ']' in DOCTYPE");
                --bracket_depth;
            } else if (c == '>' && bracket_depth == 0) {
                ++pos_;
                return true;
            }
            ++pos_;
        }
        return error("unterminated DOCTYPE");
    }

    // Whitespace, comments, processing instructions and DOCTYPE.
    Result<bool> skip_misc() {
        while (true) {
            skip_whitespace();
            Result<bool> ok = true;
            if (starts_with("<?")) {
                ok = skip_past("?>");
            } else if (starts_with("<!--")) {
                ok = skip_past("-->");
            } else if (starts_with("<!DOCTYPE")) {
                ok = skip_doctype();
            } else {
                return true;
            }
            if (!ok) return ok;
        }
    }

    std::string read_name() {
        const std::size_t start = pos_;
        while (!at_end() && is_name_char(text_[pos_])) ++pos_;
        return std::string(text_.substr(start, pos_ - start));
    }

    // Decodes &amp; &lt; &gt; &quot; &apos; &#NN; &#xHH;
    Result<std::string> decode(std::string_view raw) {
        std::string out;
        out.reserve(raw.size());
        for (std::size_t i = 0; i < raw.size(); ++i) {
            if (raw[i] != '&') {
                out += raw[i];
                continue;
            }
            const auto semi = raw.find(';', i);
            if (semi == std::string_view::npos) return error("unterminated entity");
            const std::string_view entity = raw.substr(i + 1, semi - i - 1);
            if (entity == "amp") out += '&';
            else if (entity == "lt") out += '<';
            else if (entity == "gt") out += '>';
            else if (entity == "quot") out += '"';
            else if (entity == "apos") out += '\'';
            else if (entity.size() > 1 && entity[0] == '#') {
                const bool hex = entity[1] == 'x' || entity[1] == 'X';
                const std::string_view digits = entity.substr(hex ? 2 : 1);
                std::uint32_t cp = 0;
                const auto [ptr, ec] = std::from_chars(digits.data(), digits.data() + digits.size(), cp, hex ? 16 : 10);
                if (ec != std::errc{} || ptr != digits.data() + digits.size() ||
                    !is_allowed_char(cp) || !append_utf8(out, cp)) {
                    return error("invalid character reference");
                }
            } else {
                return error("unknown entity &" + std::string(entity) + ";");
            }
            i = semi;
        }
        return out;
    }

    Result<Element> parse_element(int depth) {
        if (depth > kMaxDepth) return error("nesting too deep");
        ++pos_;  // '<'
        Element element;
        element.name = read_name();
        if (element.name.empty()) return error("expected element name");

        // Attributes.
        while (true) {
            skip_whitespace();
            if (starts_with("/>")) {
                pos_ += 2;
                return element;
            }
            if (peek() == '>') {
                ++pos_;
                break;
            }
            std::string key = read_name();
            if (key.empty()) return error("expected attribute name");
            skip_whitespace();
            if (peek() != '=') return error("expected '=' after attribute name");
            ++pos_;
            skip_whitespace();
            const char quote = peek();
            if (quote != '"' && quote != '\'') return error("expected quoted attribute value");
            ++pos_;
            const auto end = text_.find(quote, pos_);
            if (end == std::string_view::npos) return error("unterminated attribute value");
            auto value = decode(text_.substr(pos_, end - pos_));
            if (!value) return std::unexpected(value.error());
            pos_ = end + 1;
            element.attributes.emplace_back(std::move(key), std::move(*value));
        }

        // Content.
        while (true) {
            if (at_end()) return error("unterminated element <" + element.name + ">");
            if (starts_with("</")) {
                pos_ += 2;
                const std::string closing = read_name();
                if (closing != element.name) {
                    return error("mismatched closing tag </" + closing + "> for <" + element.name + ">");
                }
                skip_whitespace();
                if (peek() != '>') return error("expected '>'");
                ++pos_;
                return element;
            }
            if (starts_with("<!--")) {
                if (auto ok = skip_past("-->"); !ok) return std::unexpected(ok.error());
            } else if (starts_with("<![CDATA[")) {
                pos_ += 9;
                const auto end = text_.find("]]>", pos_);
                if (end == std::string_view::npos) return error("unterminated CDATA");
                element.text += text_.substr(pos_, end - pos_);
                pos_ = end + 3;
            } else if (starts_with("<?")) {
                if (auto ok = skip_past("?>"); !ok) return std::unexpected(ok.error());
            } else if (peek() == '<') {
                auto child = parse_element(depth + 1);
                if (!child) return child;
                element.children.push_back(std::move(*child));
            } else {
                const auto end = text_.find('<', pos_);
                const auto stop = end == std::string_view::npos ? text_.size() : end;
                auto chunk = decode(text_.substr(pos_, stop - pos_));
                if (!chunk) return std::unexpected(chunk.error());
                element.text += *chunk;
                pos_ = stop;
            }
        }
    }

    std::string_view text_;
    std::size_t pos_ = 0;
};

}  // namespace

Result<Element> parse(std::string_view text) {
    return Parser(text).parse_document();
}

}  // namespace bp::xml
