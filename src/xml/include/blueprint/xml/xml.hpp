#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "blueprint/result.hpp"

namespace bp::xml {

// An XML element. Comments, processing instructions and the DOCTYPE are
// skipped; CDATA and character data are merged into `text`.
struct Element {
    std::string name;
    std::vector<std::pair<std::string, std::string>> attributes;
    std::vector<Element> children;
    std::string text;

    // nullptr if the attribute is absent.
    const std::string* attribute(std::string_view key) const;
    std::string attribute_or(std::string_view key, std::string_view fallback = {}) const;

    // First child with this name, or nullptr.
    const Element* child(std::string_view child_name) const;

    // Text with leading/trailing whitespace removed.
    std::string trimmed_text() const;
};

// Parses a well-formed XML document and returns its root element.
// Namespaces are not interpreted: prefixed names are kept as-is.
Result<Element> parse(std::string_view text);

}  // namespace bp::xml
