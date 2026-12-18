#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "blueprint/result.hpp"

namespace bp::sexpr {

// One S-expression node: an atom (bare word or quoted string) or a list.
// KiCad files are lists whose first element names the node:
//   (pin bidirectional line (name "PB0") (number "14"))
struct Node {
    bool is_list = false;
    bool quoted = false;          // atom came from a "quoted string"
    std::string atom;             // atom text (unescaped), empty for lists
    std::vector<Node> items;      // list elements

    // First element of a list if it is an atom ("pin"), else empty.
    std::string_view head() const;

    // Atom at position `index` of a list (0 = head), or nullptr.
    const std::string* atom_at(std::size_t index) const;

    // First / all child lists whose head equals `name`.
    const Node* find(std::string_view name) const;
    std::vector<const Node*> find_all(std::string_view name) const;
};

// Parses a single top-level S-expression. Fails on malformed input,
// trailing content, or nesting deeper than 128 levels.
Result<Node> parse(std::string_view text);

}  // namespace bp::sexpr
