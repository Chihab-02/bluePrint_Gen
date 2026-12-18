#include <optional>
#include <string>

#include "blueprint/sources/digikey.hpp"
#include "blueprint/sources/kicad.hpp"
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

void test_mouser_family_versions() {
    const std::vector<bp::sources::MouserPart> parts = {
        mouser_part("nRF52840-PDK", "Bluetooth Development Tools"),
        mouser_part("NRF52840-QIAA-R7", "RF System on a Chip - SoC"),
        mouser_part("NRF52840-QIAA-R7", "RF System on a Chip - SoC"),  // other packaging
        mouser_part("nRF52840-CKAA-R", "RF System on a Chip - SoC"),
        mouser_part("nRF52833-QIAA-R", "RF System on a Chip - SoC"),
        mouser_part("nRF52840", "RF System on a Chip - SoC"),
    };
    const auto versions = bp::sources::family_versions(parts, "nrf52840");
    check(versions.size() == 3, "versions start with the family name, duplicates merged");
    check(versions.size() == 3 && versions[0]->manufacturer_part_number == "nRF52840-PDK" &&
              versions[1]->manufacturer_part_number == "NRF52840-QIAA-R7" &&
              versions[2]->manufacturer_part_number == "nRF52840-CKAA-R",
          "Mouser order kept; other families and the bare name excluded");
    check(bp::sources::family_versions(parts, "").empty(), "empty family gives no versions");
    check(bp::sources::family_versions(parts, "STM32").empty(), "unrelated family gives no versions");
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

constexpr std::string_view kParentSymbol = R"kc((kicad_symbol_lib
	(version 20251024)
	(symbol "ATmega48PV-10P"
		(property "Reference" "U" (at 0 0 0))
		(property "Footprint" "Package_DIP:DIP-28_W7.62mm" (at 0 0 0))
		(property "Datasheet" "http://example.invalid/atmega48.pdf" (at 0 0 0))
		(property "Description" "parent description" (at 0 0 0))
		(symbol "ATmega48PV-10P_0_1" (rectangle (start -12.7 -35.56) (end 12.7 35.56)))
		(symbol "ATmega48PV-10P_1_1"
			(pin bidirectional line (at 15.24 30.48 180) (length 2.54)
				(name "~{RESET}/PC6" (effects (font (size 1.27 1.27))))
				(number "1" (effects (font (size 1.27 1.27)))))
			(pin bidirectional line (name "XTAL1/PB6") (number "9")
				(alternate "PCINT6" bidirectional line))
			(pin power_in line (name "VCC") (number "7"))
			(pin power_in line (name "GND") (number "8"))
			(pin power_in line (name "GND") (number "8"))
			(pin passive line (name "AREF") (number "21")))
		(symbol "ATmega48PV-10P_1_2"
			(pin bidirectional line (name "DEMORGAN") (number "99")))))
)kc";

constexpr std::string_view kChildSymbol = R"kc((kicad_symbol_lib
	(symbol "ATmega328P-P"
		(extends "ATmega48PV-10P")
		(property "Value" "ATmega328P-P" (at 0 0 0))
		(property "Description" "20MHz, 32kB Flash, 2kB SRAM, DIP-28" (at 0 0 0))))
)kc";

void test_kicad_parse_and_resolve() {
    const auto parent = bp::sources::parse_kicad_symbol(kParentSymbol);
    const auto child = bp::sources::parse_kicad_symbol(kChildSymbol);
    check(parent && child, "symbol files parse");
    if (!parent || !child) return;
    check(parent->name == "ATmega48PV-10P" && parent->extends.empty(), "parent name");
    check(parent->pins.size() == 6, "pins of unit 1 collected, De Morgan body style skipped");
    check(parent->pins[1].alternates.size() == 1 && parent->pins[1].alternates[0] == "PCINT6", "alternates");
    check(parent->properties.at("Footprint") == "Package_DIP:DIP-28_W7.62mm", "properties");
    check(child->extends == "ATmega48PV-10P" && child->pins.empty(), "child extends parent");

    const auto lookup = [&](std::string_view name) -> const bp::sources::KicadSymbol* {
        return name == parent->name ? &*parent : nullptr;
    };
    const auto resolved = bp::sources::resolve_symbol(*child, lookup);
    check(resolved && resolved->name == "ATmega328P-P", "resolved keeps child name");
    check(resolved && resolved->pins.size() == 6, "resolved takes parent pins");
    check(resolved && resolved->properties.at("Description") == "20MHz, 32kB Flash, 2kB SRAM, DIP-28",
          "child property overrides parent");
    check(resolved && resolved->properties.at("Datasheet") == "http://example.invalid/atmega48.pdf",
          "parent property inherited");

    const auto missing = bp::sources::resolve_symbol(*child, [](std::string_view) { return nullptr; });
    check(!missing && contains(missing.error().message, "ATmega48PV-10P"), "missing parent reported");
    bp::sources::KicadSymbol loop{.name = "A", .extends = "A", .properties = {}, .pins = {}};
    check(!bp::sources::resolve_symbol(loop, [&](std::string_view) { return &loop; }), "cyclic extends rejected");

    check(!bp::sources::parse_kicad_symbol("(not_a_library)"), "wrong root rejected");
    check(!bp::sources::parse_kicad_symbol("(kicad_symbol_lib (version 1))"), "file without symbol rejected");
    check(!bp::sources::parse_kicad_symbol("(kicad_symbol_lib (symbol"), "malformed file rejected");
}

void test_kicad_match() {
    const std::vector<std::string> index = {
        "MCU_Microchip_ATmega.kicad_symdir/ATmega328P-A.kicad_sym",
        "MCU_Microchip_ATmega.kicad_symdir/ATmega328P-M.kicad_sym",
        "MCU_Microchip_ATmega.kicad_symdir/ATmega328P-MM.kicad_sym",
        "MCU_Microchip_ATmega.kicad_symdir/ATmega328P-P.kicad_sym",
        "MCU_Nordic.kicad_symdir/nRF52840.kicad_sym",
        "MCU_ST_STM32F1.kicad_symdir/STM32F103C8Tx.kicad_sym",
        "RF_Module.kicad_symdir/ESP32-S3-WROOM-1.kicad_sym",
        "RF_Module.kicad_symdir/ESP32-S3-WROOM-1U.kicad_sym",
        "Interface_USB.kicad_symdir/CH340G.kicad_sym",
        "Lib_A.kicad_symdir/DUP1.kicad_sym",
        "Lib_B.kicad_symdir/DUP1.kicad_sym",
    };
    using Kind = bp::sources::SymbolMatch::Kind;
    auto m = bp::sources::match_symbol(index, "nrf52840");
    check(m.kind == Kind::Exact && m.path == "MCU_Nordic.kicad_symdir/nRF52840.kicad_sym", "exact, case-insensitive");
    m = bp::sources::match_symbol(index, "STM32F103C8T6");
    check(m.kind == Kind::Wildcard && bp::sources::symbol_of(m.path) == "STM32F103C8Tx", "lowercase x wildcard");
    m = bp::sources::match_symbol(index, "ATMEGA328P-PU");
    check(m.kind == Kind::Prefix && bp::sources::symbol_of(m.path) == "ATmega328P-P", "ordering suffix via prefix");
    m = bp::sources::match_symbol(index, "ATMEGA328P-MMH");
    check(m.kind == Kind::Prefix && bp::sources::symbol_of(m.path) == "ATmega328P-MM", "longest prefix wins");
    m = bp::sources::match_symbol(index, "ESP32-S3-WROOM-1-N8");
    check(m.kind == Kind::Prefix && bp::sources::symbol_of(m.path) == "ESP32-S3-WROOM-1", "module flash variant");
    m = bp::sources::match_symbol(index, "ESP32-S3-WROOM-1U");
    check(m.kind == Kind::Exact && bp::sources::symbol_of(m.path) == "ESP32-S3-WROOM-1U", "exact beats prefix");

    m = bp::sources::match_symbol(index, "nRF52840-QIAA-R");
    check(m.kind == Kind::None && m.candidates.size() == 1 && m.candidates[0] == "MCU_Nordic/nRF52840",
          "long remainder not guessed; family suggested");
    m = bp::sources::match_symbol(index, "ATMEGA328P");
    check(m.kind == Kind::None && m.candidates.size() == 4, "package variants listed, none chosen");
    m = bp::sources::match_symbol(index, "DUP1");
    check(m.kind == Kind::Ambiguous && m.candidates.size() == 2, "same name in two libraries is ambiguous");
    check(bp::sources::match_symbol(index, "").kind == Kind::None, "empty query");
    check(bp::sources::match_symbol({}, "X").kind == Kind::None, "empty index");
    check(bp::sources::match_symbol(index, "CH340").kind == Kind::None, "shorter query is not a match");

    check(bp::sources::library_of("MCU_Nordic.kicad_symdir/nRF52840.kicad_sym") == "MCU_Nordic", "library_of");
    check(bp::sources::symbol_of("MCU_Nordic.kicad_symdir/nRF52840.kicad_sym") == "nRF52840", "symbol_of");
}

void test_kicad_footprint() {
    using bp::sources::package_from_footprint;
    check(package_from_footprint("Package_DIP:DIP-28_W7.62mm") == "DIP28", "DIP");
    check(package_from_footprint("Package_QFP:LQFP-48_7x7mm_P0.5mm") == "LQFP48", "LQFP");
    check(package_from_footprint("Package_DFN_QFN:QFN-56-1EP_7x7mm_P0.4mm_EP3.2x3.2mm") == "QFN56", "QFN with EP");
    check(package_from_footprint("Package_DFN_QFN:Nordic_AQFN-73-1EP_7x7mm_P0.5mm") == "AQFN73", "vendor prefix");
    check(package_from_footprint("Package_SO:SOIC-16_3.9x9.9mm_P1.27mm") == "SOIC16", "SOIC");
    check(!package_from_footprint("RF_Module:ESP32-S3-WROOM-1"), "module footprint has no package code");
    check(!package_from_footprint(""), "empty footprint");
}

void test_kicad_apply() {
    const auto parent = bp::sources::parse_kicad_symbol(kParentSymbol);
    if (!parent) return;
    bp::sources::KicadSymbol symbol = *parent;
    symbol.pins.push_back({.number = "A8", .name = "AIN7/P0.31", .type = "bidirectional", .alternates = {}});
    symbol.pins.push_back({.number = "B1", .name = "DEC1", .type = "passive", .alternates = {}});
    symbol.pins.push_back({.number = "C3", .name = "AIN0/{slash}CS", .type = "input", .alternates = {}});

    bp::Blueprint bp;
    bp::sources::apply_kicad_symbol(bp, symbol, "MCU_Microchip_ATmega", "https://example.invalid/sym", "2026-12-18",
                                    true);
    check(bp.sources.size() == 1 && bp.sources[0].url == "https://example.invalid/sym", "source recorded");
    check(bp.pinout.size() == 8, "duplicate pin numbers merged");
    const auto find_pin = [&](std::string_view name) -> const bp::Pin* {
        for (const auto& p : bp.pinout) {
            if (p.name == name) return &p;
        }
        return nullptr;
    };
    const auto* reset = find_pin("PC6");
    check(reset && reset->number == 1 && reset->kind == bp::PinKind::Control, "GPIO name chosen, reset is control");
    check(reset && reset->functions.size() == 2 && reset->functions[1] == "nRESET", "overbar becomes n-prefix");
    const auto* xtal = find_pin("PB6");
    check(xtal && xtal->functions == std::vector<std::string>{"PB6", "XTAL1", "PCINT6"}, "functions and alternates");
    check(find_pin("VCC") && find_pin("VCC")->kind == bp::PinKind::Power, "power_in is power");
    check(find_pin("AREF") && find_pin("AREF")->kind == bp::PinKind::Other, "passive non-power is other");
    const auto* ain = find_pin("P0.31");
    check(ain && !ain->number && ain->pad == "A8" && ain->kind == bp::PinKind::Io, "pad label kept for ball numbers");
    check(find_pin("DEC1") && find_pin("DEC1")->kind == bp::PinKind::Power, "power by name for passive pins");
    check(find_pin("AIN0") && find_pin("AIN0")->functions.back() == "/CS", "{slash} unescaped");
    check(bp.identity.package == "DIP28" && bp.identity.type == bp::DeviceType::Mcu, "package and type");
    check(bp.documents.size() == 1 && !bp.documents[0].verified, "datasheet added, unverified");
    check(bp.confidence == bp::Confidence::Medium, "exact match raises confidence");

    bp::Blueprint st;
    st.pinout.push_back({.name = "PA0", .number = 1, .functions = {"PA0"}, .source_id = "s1",
                         .kind = bp::PinKind::Io});
    st.identity.package = "LQFP48";
    bp::sources::apply_kicad_symbol(st, symbol, "MCU_Microchip_ATmega", "u", "d", false);
    check(st.pinout.size() == 1 && st.identity.package == "LQFP48", "existing pinout and package kept");
    check(st.confidence == bp::Confidence::Low, "prefix match does not raise confidence");
}

constexpr std::string_view kDigikeyResponse = R"dk({
  "ProductsCount": 3,
  "ExactMatches": [],
  "Products": [
    {
      "ManufacturerProductNumber": "SC0914(13)",
      "Manufacturer": {"Id": 2648, "Name": "Raspberry Pi"},
      "Description": {"ProductDescription": "IC MCU 32BIT EXT MEM 56QFN",
                      "DetailedDescription": "ARM\u00ae Cortex\u00ae-M0+ Microcontroller IC 32-Bit Dual-Core 133MHz 56-QFN (7x7)"},
      "Category": {"Name": "Integrated Circuits (ICs)",
                   "ChildCategories": [{"Name": "Embedded",
                                        "ChildCategories": [{"Name": "Microcontrollers", "ChildCategories": []}]}]},
      "ProductStatus": {"Id": 0, "Status": "Active"},
      "DatasheetUrl": "https://datasheets.raspberrypi.com/rp2040/rp2040-datasheet.pdf",
      "ProductUrl": "https://www.digikey.com/en/products/detail/raspberry-pi/SC0914-13/14306010",
      "Parameters": [
        {"ParameterId": 1, "ParameterText": "Core Processor", "ValueText": "ARM\u00ae Cortex\u00ae-M0+"},
        {"ParameterText": "Speed", "ValueText": "133MHz"},
        {"ParameterText": "Program Memory Size", "ValueText": "-"},
        {"ParameterText": "RAM Size", "ValueText": "264K x 8"},
        {"ParameterText": "DigiKey Programmable", "ValueText": "Not Verified"},
        {"ParameterText": "Supplier Device Package", "ValueText": "56-QFN (7x7)"},
        {"ParameterText": "Package / Case", "ValueText": "56-VFQFN Exposed Pad"}
      ]
    },
    {
      "ManufacturerProductNumber": "SC0915",
      "Manufacturer": {"Name": "Raspberry Pi"},
      "Category": {"Name": "Development Boards, Kits, Programmers"},
      "ProductStatus": {"Status": "Obsolete"},
      "DatasheetUrl": "//mm.digikey.com/Volume0/pico.pdf",
      "Parameters": [{"ParameterText": "Package / Case", "ValueText": "Module"}]
    },
    {"ManufacturerProductNumber": "SC0915", "Manufacturer": {"Name": "Raspberry Pi"}}
  ]
})dk";

void test_digikey_parse() {
    const auto token = bp::sources::parse_token_response(R"({"access_token":"abc","expires_in":599})");
    check(token && *token == "abc", "token parsed");
    check(!bp::sources::parse_token_response(R"({"expires_in":599})"), "missing token rejected");
    check(!bp::sources::parse_token_response("not json"), "invalid token JSON rejected");

    const auto search = bp::sources::parse_keyword_response(kDigikeyResponse);
    check(search && search->exact.empty() && search->products.size() == 3, "products parsed");
    if (!search || search->products.size() != 3) return;
    const auto& chip = search->products[0];
    check(chip.manufacturer == "Raspberry Pi" && chip.category == "Microcontrollers", "nested names, deepest category");
    check(chip.description.starts_with("ARM\xC2\xAE Cortex"), "detailed description, UTF-8 kept");
    check(chip.status == "Active" && chip.package == "56-QFN (7x7)", "status and supplier package");
    check(chip.parameters.size() == 7, "all parameters kept verbatim");
    const auto& board = search->products[1];
    check(board.datasheet_url == "https://mm.digikey.com/Volume0/pico.pdf", "protocol-relative link made absolute");
    check(board.package == "Module" && board.product_url.empty(), "package falls back to Package / Case");

    check(!bp::sources::parse_keyword_response("[]"), "non-object response rejected");
    const auto empty = bp::sources::parse_keyword_response("{}");
    check(empty && empty->products.empty(), "response without products is empty");
}

void test_digikey_choices() {
    const auto search = bp::sources::parse_keyword_response(kDigikeyResponse);
    if (!search) return;
    check(bp::sources::select_product(*search, "sc0914(13)") == &search->products[0], "exact match, case-insensitive");
    check(bp::sources::select_product(*search, "RP2040") == nullptr, "alias name is not an exact match");

    const auto alias = bp::sources::product_choices(*search, "RP2040", 10);
    check(alias.size() == 2 && alias[0]->manufacturer_part_number == "SC0914(13)",
          "alias name offers all products in relevance order, duplicates merged");
    const auto family = bp::sources::product_choices(*search, "SC09", 10);
    check(family.size() == 2, "family prefix offers its versions");
    check(bp::sources::product_choices(*search, "RP2040", 1).size() == 1, "choices capped at max");

    bp::sources::DigikeySearch nrf;
    for (const char* mpn : {"NRF52840-CKAA-R", "NRF52840-QIAA-R7", "NRF52832-QFAA-R"}) {
        nrf.products.push_back({.manufacturer_part_number = mpn, .manufacturer = "Nordic", .description = {},
                                .category = {}, .status = {}, .datasheet_url = {}, .product_url = {},
                                .package = {}, .parameters = {}});
    }
    const auto versions = bp::sources::product_choices(nrf, "nRF52840", 10);
    check(versions.size() == 2 && versions[1]->manufacturer_part_number == "NRF52840-QIAA-R7",
          "family name offers only its own versions");
}

void test_package_pin_count() {
    using bp::sources::package_pin_count;
    check(package_pin_count("56-QFN (7x7)") == 56, "DigiKey supplier package");
    check(package_pin_count("94-UFBGA, WLCSP") == 94, "ball count");
    check(package_pin_count("28-DIP (0.300\", 7.62mm)") == 28, "dimensions ignored");
    check(package_pin_count("QFN56") == 56 && package_pin_count("AQFN73") == 73, "KiCad style");
    check(package_pin_count("LQFP48") == 48, "LQFP");
    check(!package_pin_count("TO-220-3"), "no pin-count field in TO-220-3");
    check(!package_pin_count("Module") && !package_pin_count(""), "no number");
}

void test_digikey_apply() {
    const auto search = bp::sources::parse_keyword_response(kDigikeyResponse);
    if (!search) return;
    bp::Blueprint bp;
    bp.identity.part_number = "sc0914(13)";
    bp::sources::apply_digikey_product(bp, search->products[0], "2026-12-18");
    check(bp.sources.size() == 1 &&
              bp.sources[0].url == "https://www.digikey.com/en/products/detail/raspberry-pi/SC0914-13/14306010",
          "product page is the source, unmodified");
    check(bp.identity.manufacturer == "Raspberry Pi" && bp.identity.type == bp::DeviceType::Mcu,
          "manufacturer and type filled");
    check(bp.identity.part_number == "SC0914(13)", "manufacturer spelling adopted");
    const auto value_of = [&](std::string_view name) -> std::string {
        for (const auto& spec : bp.specs) {
            if (spec.name == name) return spec.value;
        }
        return "<missing>";
    };
    check(value_of("Core Processor") == "ARM\xC2\xAE Cortex\xC2\xAE-M0+", "parameter value verbatim");
    check(value_of("RAM Size") == "264K x 8" && value_of("Speed") == "133MHz", "parameters become spec rows");
    check(value_of("Program Memory Size") == "<missing>", "'-' values skipped");
    check(value_of("DigiKey Programmable") == "<missing>", "catalogue fields skipped");
    check(value_of("Product Status") == "Active" && bp.gotchas.empty(), "active part has no lifecycle note");
    bool tagged = true;
    for (const auto& spec : bp.specs) tagged = tagged && spec.source_id == "s1";
    check(tagged, "every DigiKey value is tagged with its source");
    check(bp.documents.size() == 1 && !bp.documents[0].verified, "datasheet linked, unverified");

    bp::Blueprint other;
    other.identity.manufacturer = "Raspberry Pi Ltd";
    bp::sources::apply_digikey_product(other, search->products[1], "2026-12-18");
    check(other.identity.manufacturer == "Raspberry Pi Ltd", "existing identity kept");
    check(other.sources[0].url == "https://www.digikey.com/", "missing product link falls back to DigiKey");
    check(other.gotchas.size() == 1 && contains(other.gotchas[0].text, "Obsolete"), "obsolete part gets a note");
}

}  // namespace

int main() {
    test_ref_name_matching();
    test_apply_st_mcu();
    test_mouser_success();
    test_mouser_errors();
    test_mouser_select();
    test_mouser_family_versions();
    test_mouser_apply();
    test_kicad_parse_and_resolve();
    test_kicad_match();
    test_kicad_footprint();
    test_kicad_apply();
    test_digikey_parse();
    test_digikey_choices();
    test_package_pin_count();
    test_digikey_apply();
    return bp::test::report();
}
