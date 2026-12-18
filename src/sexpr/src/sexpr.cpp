#include "blueprint/sexpr/sexpr.hpp"

namespace bp::sexpr {

std::string_view Node::head() const {
    if (!is_list || items.empty() || items.front().is_list) return {};
    return items.front().atom;
}

const std::string* Node::atom_at(std::size_t index) const {
    if (!is_list || index >= items.size() || items[index].is_list) return nullptr;
    return &items[index].atom;
}

const Node* Node::find(std::string_view name) const {
    for (const Node& item : items) {
        if (item.head() == name) return &item;
    }
    return nullptr;
}

std::vector<const Node*> Node::find_all(std::string_view name) const {
    std::vector<const Node*> found;
    for (const Node& item : items) {
        if (item.head() == name) found.push_back(&item);
    }
    return found;
}

namespace {

constexpr int kMaxDepth = 128;

bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) {}

    Result<Node> parse_document() {
        skip_whitespace();
        auto node = parse_node(0);
        if (!node) return node;
        skip_whitespace();
        if (pos_ < text_.size()) return error("unexpected content after expression");
        return node;
    }

private:
    void skip_whitespace() {
        while (pos_ < text_.size() && is_space(text_[pos_])) ++pos_;
    }

    std::unexpected<Error> error(std::string_view what) const {
        return fail("S-expression parse error at offset " + std::to_string(pos_) + ": " + std::string(what));
    }

    Result<Node> parse_node(int depth) {
        if (pos_ >= text_.size()) return error("unexpected end of input");
        const char c = text_[pos_];
        if (c == '(') return parse_list(depth);
        if (c == ')') return error("unexpected ')'");
        if (c == '"') return parse_string();
        return parse_atom();
    }

    Result<Node> parse_list(int depth) {
        if (depth >= kMaxDepth) return error("nesting too deep");
        ++pos_;  // '('
        Node list;
        list.is_list = true;
        while (true) {
            skip_whitespace();
            if (pos_ >= text_.size()) return error("unterminated list");
            if (text_[pos_] == ')') {
                ++pos_;
                return list;
            }
            auto item = parse_node(depth + 1);
            if (!item) return item;
            list.items.push_back(std::move(*item));
        }
    }

    Result<Node> parse_string() {
        ++pos_;  // opening quote
        Node node;
        node.quoted = true;
        while (pos_ < text_.size()) {
            const char c = text_[pos_++];
            if (c == '"') return node;
            if (c != '\\') {
                node.atom += c;
                continue;
            }
            if (pos_ >= text_.size()) break;
            const char escaped = text_[pos_++];
            switch (escaped) {
                case 'n': node.atom += '\n'; break;
                case 't': node.atom += '\t'; break;
                case 'r': node.atom += '\r'; break;
                default:  node.atom += escaped; break;   // \" \\ and anything else literally
            }
        }
        return error("unterminated string");
    }

    Result<Node> parse_atom() {
        const std::size_t start = pos_;
        while (pos_ < text_.size() && !is_space(text_[pos_]) && text_[pos_] != '(' &&
               text_[pos_] != ')' && text_[pos_] != '"') {
            ++pos_;
        }
        Node node;
        node.atom = std::string(text_.substr(start, pos_ - start));
        return node;
    }

    std::string_view text_;
    std::size_t pos_ = 0;
};

}  // namespace

Result<Node> parse(std::string_view text) {
    return Parser(text).parse_document();
}

}  // namespace bp::sexpr
