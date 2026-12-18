#include "blueprint/render/peripheral_map.hpp"

#include <algorithm>
#include <array>
#include <map>

namespace bp::render {

namespace {

bool is_digit(char c) { return c >= '0' && c <= '9'; }

// Groups listed first, in this order; others follow alphabetically, OTHER last.
constexpr std::array<std::string_view, 30> kGroupOrder = {
    "SYS", "DEBUG", "RCC", "PWR", "RTC",
    "USART", "UART", "LPUART", "SPI", "I2S", "I2C", "FDCAN", "CAN", "USB", "UCPD",
    "SDIO", "SDMMC", "ETH", "QUADSPI", "OCTOSPI", "FMC", "FSMC",
    "TIM", "LPTIM", "HRTIM", "ADC", "DAC", "COMP", "OPAMP", "DFSDM",
};

// Instance names that themselves contain '_'.
constexpr std::array<std::string_view, 2> kCompoundInstances = {"USB_OTG_FS", "USB_OTG_HS"};

// Length of the instance prefix of `function`, or 0 if it has none.
std::size_t instance_length(std::string_view function) {
    for (const std::string_view compound : kCompoundInstances) {
        if (function.size() > compound.size() + 1 && function.starts_with(compound) &&
            function[compound.size()] == '_') {
            return compound.size();
        }
    }
    const auto underscore = function.find('_');
    if (underscore == std::string_view::npos || underscore == 0 || underscore + 1 >= function.size()) return 0;
    return underscore;
}

std::size_t group_rank(std::string_view group) {
    if (group == kOtherInstance) return kGroupOrder.size() + 1;
    const auto it = std::find(kGroupOrder.begin(), kGroupOrder.end(), group);
    return it == kGroupOrder.end() ? kGroupOrder.size() : static_cast<std::size_t>(it - kGroupOrder.begin());
}

}  // namespace

bool natural_less(std::string_view a, std::string_view b) {
    std::size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (is_digit(a[i]) && is_digit(b[j])) {
            std::size_t ei = i, ej = j;
            while (ei < a.size() && is_digit(a[ei])) ++ei;
            while (ej < b.size() && is_digit(b[ej])) ++ej;
            // Compare digit runs by value without converting: strip leading
            // zeros, then a longer run is larger, else compare lexically.
            std::string_view da = a.substr(i, ei - i), db = b.substr(j, ej - j);
            while (da.size() > 1 && da.front() == '0') da.remove_prefix(1);
            while (db.size() > 1 && db.front() == '0') db.remove_prefix(1);
            if (da.size() != db.size()) return da.size() < db.size();
            if (da != db) return da < db;
            i = ei;
            j = ej;
        } else {
            if (a[i] != b[j]) return a[i] < b[j];
            ++i;
            ++j;
        }
    }
    return a.size() - i < b.size() - j;
}

std::string peripheral_group(std::string_view instance) {
    instance = instance.substr(0, instance.find('_'));
    std::size_t end = instance.size();
    while (end > 0 && is_digit(instance[end - 1])) --end;
    return std::string(instance.substr(0, end == 0 ? instance.size() : end));
}

std::vector<PeripheralRoutes> build_peripheral_map(const std::vector<Pin>& pinout) {
    // instance -> signal -> pins, filled in pinout order.
    std::map<std::string, std::map<std::string, std::vector<std::string>>> table;

    for (const Pin& pin : pinout) {
        for (const std::string& function : pin.functions) {
            if (function.empty() || function == pin.name) continue;
            const std::size_t length = instance_length(function);
            const std::string instance = length > 0 ? function.substr(0, length) : std::string(kOtherInstance);
            const std::string signal = length > 0 ? function.substr(length + 1) : function;

            std::vector<std::string>& pins = table[instance][signal];
            if (std::find(pins.begin(), pins.end(), pin.name) == pins.end()) pins.push_back(pin.name);
        }
    }

    std::vector<PeripheralRoutes> result;
    result.reserve(table.size());
    for (auto& [instance, signals] : table) {
        PeripheralRoutes routes;
        routes.instance = instance;
        routes.group = instance == kOtherInstance ? std::string(kOtherInstance) : peripheral_group(instance);
        for (auto& [signal, pins] : signals) {
            routes.signals.push_back(SignalRoute{.signal = signal, .pins = std::move(pins)});
        }
        std::sort(routes.signals.begin(), routes.signals.end(),
                  [](const SignalRoute& a, const SignalRoute& b) { return natural_less(a.signal, b.signal); });
        result.push_back(std::move(routes));
    }

    std::sort(result.begin(), result.end(), [](const PeripheralRoutes& a, const PeripheralRoutes& b) {
        const std::size_t ra = group_rank(a.group), rb = group_rank(b.group);
        if (ra != rb) return ra < rb;
        if (a.group != b.group) return a.group < b.group;
        return natural_less(a.instance, b.instance);
    });
    return result;
}

}  // namespace bp::render
