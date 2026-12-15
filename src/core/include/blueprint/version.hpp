#pragma once

#include <string_view>

namespace bp {

// Program version, e.g. "0.1.0" (taken from the CMake project version).
std::string_view version() noexcept;

}  // namespace bp
