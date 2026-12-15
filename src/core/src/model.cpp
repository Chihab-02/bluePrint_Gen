#include "blueprint/model.hpp"

namespace bp {

// No `default:` labels: -Wswitch flags unhandled enum values at compile time.
std::string_view to_string(DeviceType type) noexcept {
    switch (type) {
        case DeviceType::Unknown:  return "Unknown";
        case DeviceType::Mcu:      return "MCU";
        case DeviceType::SoC:      return "SoC";
        case DeviceType::Module:   return "Module";
        case DeviceType::DevBoard: return "Development board";
        case DeviceType::Sensor:   return "Sensor";
        case DeviceType::Ic:       return "IC";
        case DeviceType::Product:  return "Product";
    }
    return "Invalid";
}

std::string_view to_string(DocumentKind kind) noexcept {
    switch (kind) {
        case DocumentKind::Datasheet:         return "Datasheet";
        case DocumentKind::ReferenceManual:   return "Reference manual";
        case DocumentKind::ProgrammingManual: return "Programming manual";
        case DocumentKind::Errata:            return "Errata";
        case DocumentKind::DesignGuide:       return "Design guide";
        case DocumentKind::AppNote:           return "Application note";
        case DocumentKind::Schematic:         return "Schematic";
        case DocumentKind::Other:             return "Other";
    }
    return "Invalid";
}

std::string_view to_string(Confidence confidence) noexcept {
    switch (confidence) {
        case Confidence::Low:    return "low";
        case Confidence::Medium: return "medium";
        case Confidence::High:   return "high";
    }
    return "Invalid";
}

}  // namespace bp
