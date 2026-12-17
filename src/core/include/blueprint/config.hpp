#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace bp {

// Looks up a setting: process environment first, then KEY=VALUE lines in
// `dotenv_path`. Returns nullopt if not found or empty.
std::optional<std::string> read_setting(std::string_view name,
                                        const std::filesystem::path& dotenv_path = ".env");

}  // namespace bp
