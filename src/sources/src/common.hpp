#pragma once

// Helpers shared by the distributor sources (internal to bp_sources).

#include <string>
#include <string_view>

#include "blueprint/model.hpp"

namespace bp::sources::detail {

inline std::string lower(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

inline bool contains(std::string_view haystack, std::string_view needle) {
    return haystack.find(needle) != std::string_view::npos;
}

inline DeviceType type_from_category(std::string_view category) {
    const std::string c = lower(category);
    if (contains(c, "microcontroller")) return DeviceType::Mcu;
    if (contains(c, "microprocessor") || contains(c, "system on a chip") || contains(c, "soc")) return DeviceType::SoC;
    if (contains(c, "development board") || contains(c, "development kit") || contains(c, "evaluation"))
        return DeviceType::DevBoard;
    if (contains(c, "module")) return DeviceType::Module;
    if (contains(c, "sensor")) return DeviceType::Sensor;
    return DeviceType::Unknown;
}

inline bool lifecycle_is_risky(std::string_view status) {
    const std::string s = lower(status);
    return contains(s, "not recommended") || contains(s, "not for new designs") || contains(s, "obsolete") ||
           contains(s, "end of life") || contains(s, "eol") || contains(s, "discontinued") ||
           contains(s, "last time buy");
}

inline void add_spec_if_missing(Blueprint& bp, std::string_view name, const std::string& value,
                                const std::string& source_id) {
    if (value.empty()) return;
    for (const Spec& spec : bp.specs) {
        if (spec.name == name) return;
    }
    bp.specs.push_back(Spec{.name = std::string(name), .value = value, .unit = std::nullopt,
                            .source_id = source_id});
}

}  // namespace bp::sources::detail
