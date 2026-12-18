#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "blueprint/resolve/resolve.hpp"

namespace bp::resolve {

struct Settings {
    bool offline = false;                         // no network; cached data only
    std::filesystem::path cache_dir = "cache";
    std::optional<std::string> mouser_api_key;
    std::optional<std::string> digikey_client_id;
    std::optional<std::string> digikey_client_secret;
    std::string today;                            // ISO date stamped on every source
};

// The built-in sources in registration order: ST pin data, built-in sample,
// DigiKey, Mouser, KiCad symbols. DigiKey identifies before Mouser because its
// keyword search also resolves family and alias names.
std::vector<std::unique_ptr<Source>> make_default_sources(const Settings& settings);

}  // namespace bp::resolve
