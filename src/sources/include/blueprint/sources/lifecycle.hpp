#pragma once

#include <string>
#include <string_view>

namespace bp::sources {

// True for lifecycle / product-status text that warns against new designs:
// "Not Recommended for New Designs", "Obsolete", "Last Time Buy", ...
inline bool lifecycle_is_risky(std::string_view status) {
    std::string s(status);
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    const auto has = [&](std::string_view needle) { return s.find(needle) != std::string::npos; };
    return has("not recommended") || has("not for new designs") || has("obsolete") || has("end of life") ||
           has("eol") || has("discontinued") || has("last time buy");
}

}  // namespace bp::sources
