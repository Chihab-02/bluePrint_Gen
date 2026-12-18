#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "blueprint/model.hpp"

namespace bp::render {

// One peripheral signal and every pin that can carry it.
struct SignalRoute {
    std::string signal;              // "TX"
    std::vector<std::string> pins;   // "PA9", "PB6" (pinout order)
};

// One peripheral instance ("USART1") with its signals.
struct PeripheralRoutes {
    std::string instance;            // "USART1"
    std::string group;               // "USART"
    std::vector<SignalRoute> signals;
};

// Instance name for functions without an "<INSTANCE>_<SIGNAL>" form.
inline constexpr std::string_view kOtherInstance = "OTHER";

// Inverts the pinout: for every peripheral instance, which pins can carry
// each of its signals. Functions are split at the first '_' ("USART1_TX" ->
// USART1 / TX; USB_OTG_FS and USB_OTG_HS are kept whole); functions without
// '_' go to the OTHER instance. A pin's own name (its reset function) is
// skipped. Instances are ordered by peripheral group (system, communication,
// timers, analog, then alphabetical), and instances and signals use natural
// order (TIM2 before TIM10).
std::vector<PeripheralRoutes> build_peripheral_map(const std::vector<Pin>& pinout);

// Peripheral group of an instance: first '_'-separated part with trailing
// digits removed ("I2C1" -> "I2C", "USB_OTG_FS" -> "USB").
std::string peripheral_group(std::string_view instance);

// Natural string order: digit runs compare by value ("CH2" < "CH10").
bool natural_less(std::string_view a, std::string_view b);

}  // namespace bp::render
