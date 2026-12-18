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

}  // namespace

int main() {
    test_ref_name_matching();
    test_apply_st_mcu();
    test_mouser_success();
    test_mouser_errors();
    return bp::test::report();
}
