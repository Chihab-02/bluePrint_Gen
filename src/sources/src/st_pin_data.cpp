#include "blueprint/sources/st_pin_data.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <map>

#include "blueprint/json/json.hpp"
#include "blueprint/xml/xml.hpp"

namespace bp::sources {

namespace {

constexpr std::string_view kTreeUrl =
    "https://api.github.com/repos/STMicroelectronics/STM32_open_pin_data/git/trees/master?recursive=1";
constexpr std::string_view kRawBase =
    "https://raw.githubusercontent.com/STMicroelectronics/STM32_open_pin_data/master/mcu/";

char to_upper(char c) { return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c; }

std::optional<double> to_double(std::string_view text) {
    double value = 0.0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec != std::errc{} || ptr != text.data() + text.size()) return std::nullopt;
    return value;
}

std::optional<double> attribute_number(const xml::Element* element, std::string_view key) {
    if (element == nullptr) return std::nullopt;
    const std::string* value = element->attribute(key);
    return value != nullptr ? to_double(*value) : std::nullopt;
}

std::optional<double> text_number(const xml::Element* element) {
    return element != nullptr ? to_double(element->trimmed_text()) : std::nullopt;
}

// STM32 flash-size code (the character after the pin-count code).
std::optional<double> flash_kb_from_code(char code) {
    switch (code) {
        case '4': return 16;    case '6': return 32;    case '8': return 64;
        case 'B': return 128;   case 'Z': return 192;   case 'C': return 256;
        case 'D': return 384;   case 'E': return 512;   case 'F': return 768;
        case 'G': return 1024;  case 'H': return 1536;  case 'I': return 2048;
        default:  return std::nullopt;
    }
}

// STM32 temperature-grade code (last character of the order code).
std::optional<std::string> temp_range_from_code(char code) {
    switch (code) {
        case '6': return "-40..+85 °C";
        case '7': return "-40..+105 °C";
        case '3': return "-40..+125 °C";
        default:  return std::nullopt;
    }
}

std::string format_number(double value) {
    return value == std::floor(value) ? std::format("{:.0f}", value) : std::format("{}", value);
}

// Peripheral groups worth showing, in display order (excludes middleware and core infrastructure).
constexpr std::string_view kPeripheralOrder[] = {
    "USART", "UART", "LPUART", "SPI", "I2S", "I2C", "CAN", "FDCAN", "USB", "USB_OTG_FS", "USB_OTG_HS",
    "ETH", "SDIO", "SDMMC", "QUADSPI", "OCTOSPI", "FMC", "FSMC", "ADC", "DAC", "COMP", "OPAMP",
    "TIM", "LPTIM", "RTC", "DMA", "RNG", "AES", "HASH", "CRC", "IWDG", "WWDG",
};

std::string strip_instance_number(std::string_view instance) {
    std::size_t end = instance.size();
    while (end > 0 && instance[end - 1] >= '0' && instance[end - 1] <= '9') --end;
    return std::string(instance.substr(0, end));
}

void set_spec(Blueprint& bp, std::string_view name, std::string value,
              std::optional<std::string> unit, const std::string& source_id) {
    for (Spec& spec : bp.specs) {
        if (spec.name == name) {
            spec.value = std::move(value);
            spec.unit = std::move(unit);
            spec.source_id = source_id;
            return;
        }
    }
    bp.specs.push_back(Spec{.name = std::string(name), .value = std::move(value),
                            .unit = std::move(unit), .source_id = source_id});
}

}  // namespace

bool matches_ref_name(std::string_view ref_name, std::string_view part_number,
                      std::optional<char>* group_char, std::optional<char>* wildcard_char) {
    std::size_t pi = 0, qi = 0;
    std::optional<char> group;
    std::optional<char> wildcard;
    while (pi < ref_name.size()) {
        if (qi >= part_number.size()) return false;
        const char want = ref_name[pi];
        const char have = to_upper(part_number[qi]);
        if (want == '(') {
            const auto close = ref_name.find(')', pi);
            if (close == std::string_view::npos) return false;
            const std::string_view options = ref_name.substr(pi + 1, close - pi - 1);
            bool found = false;
            for (const char option : options) {
                if (option != '-' && to_upper(option) == have) found = true;
            }
            if (!found) return false;
            group = have;
            pi = close + 1;
        } else if (want == 'x') {
            wildcard = have;
            pi += 1;
        } else {
            if (to_upper(want) != have) return false;
            pi += 1;
        }
        qi += 1;
    }
    if (group_char != nullptr) *group_char = group;
    if (wildcard_char != nullptr) *wildcard_char = wildcard;
    return true;
}

StPinDataClient::StPinDataClient(const net::HttpClient& http) : http_(http) {}

Result<std::vector<std::string>> StPinDataClient::list_mcu_files() const {
    auto response = http_.get(std::string(kTreeUrl));
    if (!response) return std::unexpected(response.error());
    if (response->status != 200) {
        return fail("GitHub API returned HTTP " + std::to_string(response->status) +
                    " while listing ST pin data");
    }
    auto doc = json::parse(response->body);
    if (!doc) return std::unexpected(doc.error());

    const json::Value* tree = doc->find("tree");
    const json::Array* entries = tree != nullptr ? tree->as_array() : nullptr;
    if (entries == nullptr) return fail("unexpected GitHub tree response");

    std::vector<std::string> names;
    for (const json::Value& entry : *entries) {
        const std::string path = entry.string_or("path");
        constexpr std::string_view prefix = "mcu/";
        if (!path.starts_with(prefix) || !path.ends_with(".xml")) continue;
        const std::string_view stem = std::string_view(path).substr(prefix.size(), path.size() - prefix.size() - 4);
        if (stem.find('/') != std::string_view::npos || !stem.starts_with("STM32")) continue;
        names.emplace_back(stem);
    }
    return names;
}

Result<StMcu> StPinDataClient::fetch(std::string_view part_number) const {
    auto files = list_mcu_files();
    if (!files) return std::unexpected(files.error());

    // Several patterns may match a prefix; the longest one is the most specific.
    const std::string* best = nullptr;
    std::optional<char> best_group, best_wildcard;
    for (const std::string& name : *files) {
        std::optional<char> group, wildcard;
        if (matches_ref_name(name, part_number, &group, &wildcard) &&
            (best == nullptr || name.size() > best->size())) {
            best = &name;
            best_group = group;
            best_wildcard = wildcard;
        }
    }
    if (best == nullptr) return fail("no ST pin data file matches " + std::string(part_number));

    StMcu mcu;
    mcu.source_url = std::string(kRawBase) + *best + ".xml";
    auto response = http_.get(mcu.source_url);
    if (!response) return std::unexpected(response.error());
    if (response->status != 200) {
        return fail("ST pin data download returned HTTP " + std::to_string(response->status));
    }

    auto root = xml::parse(response->body);
    if (!root) return std::unexpected(root.error());
    if (root->name != "Mcu") return fail("unexpected root element <" + root->name + "> in ST pin data");

    mcu.ref_name = root->attribute_or("RefName", *best);
    mcu.family = root->attribute_or("Family");
    mcu.line = root->attribute_or("Line");
    mcu.package = root->attribute_or("Package");
    mcu.flash_code = best_group;
    mcu.temp_code = best_wildcard;

    for (const xml::Element& child : root->children) {
        if (child.name == "Core") {
            mcu.core = child.trimmed_text();
        } else if (child.name == "Frequency") {
            mcu.frequency_mhz = text_number(&child);
        } else if (child.name == "Ram") {
            mcu.ram_kb = text_number(&child);
        } else if (child.name == "Flash") {
            if (auto kb = text_number(&child)) mcu.flash_kb.push_back(*kb);
        } else if (child.name == "Voltage") {
            mcu.vdd_min_v = attribute_number(&child, "Min");
            mcu.vdd_max_v = attribute_number(&child, "Max");
        } else if (child.name == "Temperature") {
            mcu.temp_min_c = attribute_number(&child, "Min");
            mcu.temp_max_c = attribute_number(&child, "Max");
        } else if (child.name == "IP") {
            mcu.ips.push_back(StIp{.name = child.attribute_or("Name"),
                                   .instance = child.attribute_or("InstanceName")});
        } else if (child.name == "Pin") {
            StPin pin;
            pin.name = child.attribute_or("Name");
            pin.type = child.attribute_or("Type");
            pin.variant = child.attribute_or("Variant");
            pin.position = static_cast<int>(attribute_number(&child, "Position").value_or(0));
            for (const xml::Element& signal : child.children) {
                if (signal.name != "Signal") continue;
                const std::string signal_name = signal.attribute_or("Name");
                if (!signal_name.empty() && signal_name != "GPIO") pin.signals.push_back(signal_name);
            }
            mcu.pins.push_back(std::move(pin));
        }
    }
    if (mcu.pins.empty()) return fail("ST pin data file contains no pins");
    return mcu;
}

void apply_st_mcu(Blueprint& bp, const StMcu& mcu, std::string_view retrieved_at) {
    const std::string source_id = "s" + std::to_string(bp.sources.size() + 1);
    bp.sources.push_back(Source{.id = source_id, .url = mcu.source_url, .page = std::nullopt,
                                .retrieved_at = std::string(retrieved_at)});

    // Identity.
    if (bp.identity.manufacturer.empty()) bp.identity.manufacturer = "STMicroelectronics";
    if (bp.identity.family.empty()) bp.identity.family = mcu.family + " (" + mcu.line + ")";
    bp.identity.type = DeviceType::Mcu;
    if (!mcu.package.empty()) bp.identity.package = mcu.package;
    if (!bp.identity.temp_range && mcu.temp_code) bp.identity.temp_range = temp_range_from_code(*mcu.temp_code);

    // Flash: one file covers several sizes; the part-number code selects one.
    std::optional<double> flash;
    if (mcu.flash_kb.size() == 1) {
        flash = mcu.flash_kb.front();
    } else if (mcu.flash_code) {
        flash = flash_kb_from_code(*mcu.flash_code);
    }

    // Specs.
    if (!mcu.core.empty()) set_spec(bp, "Core", mcu.core, std::nullopt, source_id);
    if (mcu.frequency_mhz) set_spec(bp, "Max CPU frequency", format_number(*mcu.frequency_mhz), "MHz", source_id);
    if (flash) {
        set_spec(bp, "Flash", format_number(*flash), "KB", source_id);
        bp.identity.flash = format_number(*flash) + " KB";
    }
    if (mcu.ram_kb) set_spec(bp, "SRAM", format_number(*mcu.ram_kb), "KB", source_id);
    const auto io_count = std::count_if(mcu.pins.begin(), mcu.pins.end(),
                                        [](const StPin& p) { return p.type == "I/O"; });
    set_spec(bp, "GPIO count", std::to_string(io_count), std::nullopt, source_id);
    if (mcu.temp_min_c && mcu.temp_max_c) {
        set_spec(bp, "Temperature (family)",
                 format_number(*mcu.temp_min_c) + ".." + format_number(*mcu.temp_max_c), "°C", source_id);
    }

    // Supply range. Current consumption is not in this database.
    if (mcu.vdd_min_v || mcu.vdd_max_v) {
        PowerInfo power;
        if (mcu.vdd_min_v) power.vdd_min_mv = static_cast<std::int32_t>(std::lround(*mcu.vdd_min_v * 1000));
        if (mcu.vdd_max_v) power.vdd_max_mv = static_cast<std::int32_t>(std::lround(*mcu.vdd_max_v * 1000));
        power.notes = "Supply range from the ST pin database.";
        power.source_id = source_id;
        bp.power = std::move(power);
    }

    // Pinout.
    bp.pinout.clear();
    for (const StPin& st : mcu.pins) {
        if (!st.variant.empty()) continue;   // remapped alias of a pin already listed
        Pin pin;
        pin.name = st.name;
        if (st.position > 0) pin.number = st.position;
        pin.functions.push_back(st.name);
        pin.functions.insert(pin.functions.end(), st.signals.begin(), st.signals.end());
        pin.source_id = source_id;
        if (st.type == "I/O") pin.kind = PinKind::Io;
        else if (st.type == "Power") pin.kind = PinKind::Power;
        else if (st.type == "Reset" || st.type == "Boot") pin.kind = PinKind::Control;
        else pin.kind = PinKind::Other;
        bp.pinout.push_back(std::move(pin));
    }
    std::sort(bp.pinout.begin(), bp.pinout.end(),
              [](const Pin& a, const Pin& b) { return a.number.value_or(0) < b.number.value_or(0); });

    // Interfaces: hardware peripheral groups with instance counts.
    std::map<std::string, int> counts;
    for (const StIp& ip : mcu.ips) counts[strip_instance_number(ip.instance)]++;
    bp.interfaces.clear();
    for (const std::string_view group : kPeripheralOrder) {
        const auto it = counts.find(std::string(group));
        if (it == counts.end()) continue;
        bp.interfaces.push_back(it->second > 1 ? std::format("{}x {}", it->second, group) : std::string(group));
    }
    bool swd = false, jtag = false;
    for (const StPin& pin : mcu.pins) {
        for (const std::string& signal : pin.signals) {
            if (signal.find("SWDIO") != std::string::npos) swd = true;
            if (signal.find("JTMS") != std::string::npos) jtag = true;
        }
    }
    if (swd || jtag) bp.interfaces.push_back(swd && jtag ? "SWD / JTAG" : (swd ? "SWD" : "JTAG"));

    if (bp.confidence == Confidence::Low) bp.confidence = Confidence::Medium;
}

}  // namespace bp::sources
