#include "blueprint/config.hpp"

#include <cstdlib>
#include <fstream>

namespace bp {

namespace {

std::string_view trim(std::string_view s) {
    const auto first = s.find_first_not_of(" \t\r");
    if (first == std::string_view::npos) return {};
    const auto last = s.find_last_not_of(" \t\r");
    return s.substr(first, last - first + 1);
}

std::optional<std::string> from_environment(const std::string& name) {
    const char* value = std::getenv(name.c_str());
    if (value == nullptr || *value == '\0') return std::nullopt;
    return std::string(value);
}

std::optional<std::string> from_dotenv(std::string_view name, const std::filesystem::path& path) {
    std::ifstream file(path);
    if (!file) return std::nullopt;

    std::string line;
    while (std::getline(file, line)) {
        const std::string_view text = trim(line);
        if (text.empty() || text.front() == '#') continue;

        const auto eq = text.find('=');
        if (eq == std::string_view::npos) continue;

        if (trim(text.substr(0, eq)) == name) {
            const std::string_view value = trim(text.substr(eq + 1));
            if (value.empty()) return std::nullopt;
            return std::string(value);
        }
    }
    return std::nullopt;
}

}  // namespace

std::optional<std::string> read_setting(std::string_view name,
                                        const std::filesystem::path& dotenv_path) {
    if (auto value = from_environment(std::string(name))) return value;
    return from_dotenv(name, dotenv_path);
}

}  // namespace bp
