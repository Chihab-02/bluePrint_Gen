#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "blueprint/model.hpp"
#include "blueprint/net/http.hpp"
#include "blueprint/result.hpp"

namespace bp::sources {

// Data from STMicroelectronics' STM32_open_pin_data repository (BSD-3-Clause),
// a subset of the STM32CubeMX database: one XML file per MCU group.
struct StPin {
    std::string name;                  // "PA9", "VDD_1", "PC13-TAMPER-RTC"
    int position = 0;                  // physical pin number
    std::string type;                  // "I/O", "Power", "Reset", "Boot", ...
    std::vector<std::string> signals;  // alternate functions, without "GPIO"
    std::string variant;               // non-empty for remapped duplicates ("PINREMAP")
};

struct StIp {
    std::string name;       // "USART"
    std::string instance;   // "USART1"
};

struct StMcu {
    std::string ref_name;   // "STM32F103C(8-B)Tx"
    std::string family;     // "STM32F1"
    std::string line;       // "STM32F103"
    std::string package;    // "LQFP48"
    std::string core;       // "Arm Cortex-M3"
    std::optional<double> frequency_mhz;
    std::optional<double> ram_kb;
    std::vector<double> flash_kb;   // all flash sizes covered by this file
    std::optional<double> vdd_min_v;
    std::optional<double> vdd_max_v;
    std::optional<double> temp_min_c;
    std::optional<double> temp_max_c;
    std::vector<StIp> ips;
    std::vector<StPin> pins;
    std::string source_url;
    std::optional<char> flash_code;   // the part-number character selecting the flash size
    std::optional<char> temp_code;    // the part-number character selecting the temperature grade
};

// True if `part_number` (e.g. "STM32F103C8T6") belongs to the ST file-name
// pattern `ref_name` (e.g. "STM32F103C(8-B)Tx"). `(a-b)` lists alternatives,
// lowercase `x` matches any character, and extra part-number suffixes are allowed.
bool matches_ref_name(std::string_view ref_name, std::string_view part_number,
                      std::optional<char>* group_char = nullptr,
                      std::optional<char>* wildcard_char = nullptr);

class StPinDataClient {
public:
    explicit StPinDataClient(const net::HttpClient& http);

    // Locates and downloads the MCU file for an STM32 part number.
    Result<StMcu> fetch(std::string_view part_number) const;

private:
    Result<std::vector<std::string>> list_mcu_files() const;

    const net::HttpClient& http_;
};

// Merges ST data into a Blueprint: pinout, identity, specs, supply range and
// interfaces. Adds a Source entry and tags every merged fact with it.
void apply_st_mcu(Blueprint& blueprint, const StMcu& mcu, std::string_view retrieved_at);

}  // namespace bp::sources
