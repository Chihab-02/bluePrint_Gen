// Minimal self-contained test helpers shared by the test executables.
#pragma once

#include <cstdlib>
#include <iostream>
#include <string_view>

namespace bp::test {

inline int g_failed = 0;
inline int g_passed = 0;

inline void check(bool condition, std::string_view name) {
    if (condition) {
        ++g_passed;
    } else {
        ++g_failed;
        std::cerr << "FAIL: " << name << '\n';
    }
}

inline bool contains(std::string_view haystack, std::string_view needle) {
    return haystack.find(needle) != std::string_view::npos;
}

inline int report() {
    std::cout << g_passed << " passed, " << g_failed << " failed\n";
    return g_failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}

}  // namespace bp::test
