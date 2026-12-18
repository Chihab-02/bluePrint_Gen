#include <optional>
#include <string>

#include "blueprint/sources/mouser.hpp"
#include "blueprint/sources/st_pin_data.hpp"
#include "test_support.hpp"

using bp::test::check;
using bp::test::contains;

namespace {

struct Match {
    bool matched = false;
    std::optional<char> group;
    std::optional<char> wildcard;
};

Match match(std::string_view ref, std::string_view part) {
    Match m;
    m.matched = bp::sources::matches_ref_name(ref, part, &m.group, &m.wildcard);
    return m;
}

void test_ref_name_matching() {
    constexpr std::string_view f103 = "STM32F103C(8-B)Tx";

    auto m = match(f103, "STM32F103C8T6");
    check(m.matched && m.group == '8' && m.wildcard == '6', "group and wildcard captured");
    m = match(f103, "STM32F103CBT7");
    check(m.matched && m.group == 'B' && m.wildcard == '7', "second group option");
    check(match(f103, "stm32f103cbt7").matched, "case-insensitive part number");
    check(match(f103, "STM32F103C8T6TR").matched, "extra suffix (tape and reel) allowed");

    check(!match(f103, "STM32F103C6T6").matched, "flash code outside group rejected");
    check(!match(f103, "STM32F103C-T6").matched, "'-' separator is not an option");
    check(!match(f103, "STM32F101C8T6").matched, "different line rejected");
    check(!match(f103, "STM32F103R8T6").matched, "different pin count rejected");
    check(!match(f103, "STM32F103C8U6").matched, "different package rejected");
    check(!match(f103, "STM32F103C8T").matched, "missing temperature code rejected");
    check(!match(f103, "").matched, "empty part number rejected");

    m = match("STM32F030F4Px", "STM32F030F4P6");
    check(m.matched && !m.group && m.wildcard == '6', "pattern without group");
    m = match("STM32L432K(B-C)Ux", "STM32L432KCU3");
    check(m.matched && m.group == 'C' && m.wildcard == '3', "other family, temp grade 3");
    m = match("STM32G071R(6-8-B)Tx", "STM32G071R8T6");
    check(m.matched && m.group == '8', "three-option group");
    check(!match("STM32F103C(8-BTx", "STM32F103C8T6").matched, "unclosed group rejected");
    check(bp::sources::matches_ref_name(f103, "STM32F103C8T6"), "output pointers are optional");

    std::optional<char> untouched = 'z';
    bp::sources::matches_ref_name(f103, "STM32F103C6T6", &untouched);
    check(untouched == 'z', "outputs untouched on mismatch");
}

void test_apply_st_mcu() {
    bp::sources::StMcu mcu;
    mcu.ref_name = "STM32F103C(8-B)Tx";
    mcu.family = "STM32F1";
    mcu.line = "STM32F103";
    mcu.package = "LQFP48";
    mcu.core = "Arm Cortex-M3";
    mcu.vdd_min_v = 2.0;
    mcu.vdd_max_v = 3.6;
    mcu.flash_code = '8';
    mcu.temp_code = '6';
    mcu.pins = {
        {.name = "VDD_1", .position = 1, .type = "Power", .signals = {}, .variant = ""},
        {.name = "PA9", .position = 30, .type = "I/O", .signals = {"USART1_TX"}, .variant = ""},
        {.name = "PA9", .position = 30, .type = "I/O", .signals = {"USART1_TX"}, .variant = "PINREMAP"},
        {.name = "NRST", .position = 7, .type = "Reset", .signals = {}, .variant = ""},
    };
    mcu.source_url = "https://example.invalid/STM32F103C(8-B)Tx.xml";

    bp::Blueprint blueprint;
    bp::sources::apply_st_mcu(blueprint, mcu, "2026-12-18");

    check(blueprint.pinout.size() == 3, "remap variants skipped");
    check(blueprint.identity.package == "LQFP48", "package applied");
    check(blueprint.power.vdd_min_mv == 2000 && blueprint.power.vdd_max_mv == 3600, "supply range in mV");
    check(!blueprint.sources.empty() && blueprint.sources.back().url == mcu.source_url, "source recorded");
    bool kinds_ok = false;
    for (const auto& pin : blueprint.pinout) {
        if (pin.name == "NRST") kinds_ok = pin.kind == bp::PinKind::Control;
    }
    check(kinds_ok, "reset pin classified as control");
}

void test_mouser_success() {
    const auto parts = bp::sources::parse_search_response(R"({
        "Errors": [],
        "SearchResults": {
            "NumberOfResult": 2,
            "Parts": [
                {
                    "ManufacturerPartNumber": "STM32F103C8T6",
                    "Manufacturer": "STMicroelectronics",
                    "Description": "ARM Microcontrollers - MCU 32BIT Cortex M3 64K",
                    "Category": "ARM Microcontrollers - MCU",
                    "DataSheetUrl": "",
                    "ProductDetailUrl": "https://www.mouser.com/ProductDetail/511-STM32F103C8T6",
                    "LifecycleStatus": null,
                    "MouserPartNumber": "511-STM32F103C8T6",
                    "UnknownField": [1, 2, 3]
                },
                "not an object",
                { "ManufacturerPartNumber": "STM32F103C8T6TR" }
            ]
        }
    })");
    check(parts.has_value(), "success response parses");
    if (!parts) return;
    check(parts->size() == 2, "non-object entries skipped");
    if (parts->size() != 2) return;
    const auto& p = (*parts)[0];
    check(p.manufacturer == "STMicroelectronics" && p.mouser_part_number == "511-STM32F103C8T6", "fields mapped");
    check(p.datasheet_url.empty() && p.lifecycle_status.empty(), "empty and null fields become empty");
    check((*parts)[1].manufacturer.empty(), "missing fields become empty");
}

void test_mouser_errors() {
    const auto bad_key = bp::sources::parse_search_response(
        R"({"Errors":[{"Id":0,"Code":"Invalid","Message":"Invalid unique identifier.","PropertyName":"API Key"}],
            "SearchResults":null})");
    check(!bad_key && contains(bad_key.error().message, "Invalid unique identifier."), "API error reported");

    const auto no_message = bp::sources::parse_search_response(R"({"Errors":[{}]})");
    check(!no_message && contains(no_message.error().message, "unknown error"), "API error without message");

    const auto empty = bp::sources::parse_search_response(R"({"Errors":[],"SearchResults":null})");
    check(empty && empty->empty(), "null results give empty list");

    const auto no_parts = bp::sources::parse_search_response(R"({"SearchResults":{"Parts":null}})");
    check(no_parts && no_parts->empty(), "null parts give empty list");

    check(!bp::sources::parse_search_response("<html>502 Bad Gateway</html>"), "non-JSON body rejected");
    check(!bp::sources::parse_search_response(""), "empty body rejected");
}

bp::sources::MouserPart mouser_part(std::string mpn, std::string category, std::string lifecycle = "",
                                    std::string datasheet = "") {
    return {.manufacturer_part_number = std::move(mpn), .manufacturer = "Nordic Semiconductor",
            .description = "RF System on a Chip - SoC Bluetooth 5", .category = std::move(category),
            .datasheet_url = std::move(datasheet), .product_url = "https://www.mouser.com/ProductDetail/949-X",
            .lifecycle_status = std::move(lifecycle), .mouser_part_number = "949-X"};
}

void test_mouser_select() {
    const std::vector<bp::sources::MouserPart> parts = {
        mouser_part("nRF52840-PDK", "Bluetooth Development Tools", "Obsolete"),
        mouser_part("nRF52840-QIAA-R", "RF System on a Chip - SoC"),
    };
    check(bp::sources::select_part(parts, "nRF52840") == nullptr, "chip name does not match its dev kit");
    const auto* exact = bp::sources::select_part(parts, "NRF52840-qiaa-r");
    check(exact && exact->manufacturer_part_number == "nRF52840-QIAA-R", "exact match is case-insensitive");
    check(bp::sources::select_part({}, "X") == nullptr, "no results gives nullptr");
    check(bp::sources::select_part(parts, "") == nullptr, "empty query gives nullptr");
}

void test_mouser_apply() {
    bp::Blueprint bp;
    bp.identity.part_number = "nrf52840-qiaa-r";
    bp::sources::apply_mouser_part(bp, mouser_part("nRF52840-QIAA-R", "RF System on a Chip - SoC", "",
                                                   "https://example.invalid/ds.pdf"),
                                   "2026-12-18");
    check(bp.sources.size() == 1 && bp.sources[0].id == "s1" &&
              bp.sources[0].url == "https://www.mouser.com/ProductDetail/949-X",
          "source is the public product page");
    check(bp.identity.manufacturer == "Nordic Semiconductor", "manufacturer filled");
    check(bp.identity.type == bp::DeviceType::SoC, "type from category");
    check(bp.identity.part_number == "nRF52840-QIAA-R", "manufacturer spelling adopted");
    bool description = false, lifecycle = false;
    for (const auto& spec : bp.specs) {
        description = description || (spec.name == "Description" && spec.source_id == "s1");
        lifecycle = lifecycle || spec.name == "Lifecycle";
    }
    check(description, "description spec tagged with source");
    check(!lifecycle, "empty lifecycle not added");
    check(bp.gotchas.empty(), "no lifecycle note for active part");
    check(bp.documents.size() == 1 && !bp.documents[0].verified &&
              bp.documents[0].kind == bp::DocumentKind::Datasheet,
          "datasheet added, unverified");

    bp::sources::apply_mouser_part(bp, mouser_part("nRF52840-QIAA-R", "x", "", "https://example.invalid/ds.pdf"),
                                   "2026-12-18");
    check(bp.documents.size() == 1, "same datasheet not added twice");
    check(bp.sources.size() == 2 && bp.sources[1].id == "s2", "next source id");

    // Existing data (e.g. from ST) wins; Mouser only fills gaps.
    bp::Blueprint st;
    st.identity.manufacturer = "STMicroelectronics";
    st.identity.type = bp::DeviceType::Mcu;
    st.identity.part_number = "STM32F103C8T6";
    st.specs.push_back({.name = "Description", .value = "from ST", .unit = std::nullopt, .source_id = "s1"});
    bp::sources::apply_mouser_part(st, mouser_part("STM32F103C8T6TR", "Sensors"), "2026-12-18");
    check(st.identity.manufacturer == "STMicroelectronics", "manufacturer not overwritten");
    check(st.identity.type == bp::DeviceType::Mcu, "type not overwritten");
    check(st.identity.part_number == "STM32F103C8T6", "different part number not adopted");
    check(st.specs[0].value == "from ST", "existing spec not overwritten");

    for (const std::string_view status : {"Not Recommended for New Designs", "Obsolete", "End of Life"}) {
        bp::Blueprint old;
        bp::sources::apply_mouser_part(old, mouser_part("X1", "8-bit Microcontrollers - MCU", std::string(status)),
                                       "2026-12-18");
        check(old.gotchas.size() == 1 && contains(old.gotchas[0].text, status) && old.gotchas[0].source_id == "s1",
              "lifecycle note: " + std::string(status));
        check(old.identity.type == bp::DeviceType::Mcu, "8-bit MCU category is MCU");
    }

    const std::pair<std::string_view, bp::DeviceType> categories[] = {
        {"ARM Microcontrollers - MCU", bp::DeviceType::Mcu},
        {"Multiprotocol Modules", bp::DeviceType::Module},
        {"Development Boards & Kits - ARM", bp::DeviceType::DevBoard},
        {"Accelerometers Sensors", bp::DeviceType::Sensor},
        {"Microprocessors - MPU", bp::DeviceType::SoC},
        {"Thick Film Resistors - SMD", bp::DeviceType::Unknown},
    };
    for (const auto& [category, type] : categories) {
        bp::Blueprint b;
        bp::sources::apply_mouser_part(b, mouser_part("X", std::string(category)), "2026-12-18");
        check(b.identity.type == type, "category: " + std::string(category));
    }
}

}  // namespace

int main() {
    test_ref_name_matching();
    test_apply_st_mcu();
    test_mouser_success();
    test_mouser_errors();
    test_mouser_select();
    test_mouser_apply();
    return bp::test::report();
}
