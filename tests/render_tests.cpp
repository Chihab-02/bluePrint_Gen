#include <algorithm>
#include <format>
#include <string>
#include <vector>

#include "blueprint/render/markdown.hpp"
#include "blueprint/render/peripheral_map.hpp"
#include "blueprint/render/svg.hpp"
#include "blueprint/sample.hpp"
#include "blueprint/xml/xml.hpp"
#include "test_support.hpp"

using bp::test::check;
using bp::test::contains;

namespace {

void test_markdown() {
    const std::string sample = bp::render::to_markdown(bp::make_sample_blueprint());
    check(!sample.empty() && sample.front() == '#', "markdown starts with a heading");
    check(contains(sample, "STM32F103C8T6"), "markdown names the part");

    bp::Blueprint empty;
    empty.query = "UNKNOWN-PART";
    const std::string minimal = bp::render::to_markdown(empty);
    check(contains(minimal, "UNKNOWN-PART"), "markdown of empty blueprint names the query");
}

// The SVG must be well-formed XML: our own parser doubles as the validator.
void check_svg(const bp::Blueprint& blueprint, std::string_view label) {
    const std::string svg = bp::render::to_svg(blueprint);
    const auto doc = bp::xml::parse(svg);
    check(doc.has_value(), std::string(label) + ": SVG is well-formed XML");
    if (!doc) {
        std::cerr << "  " << doc.error().message << '\n';
        return;
    }
    check(doc->name == "svg", std::string(label) + ": root is <svg>");
    check(doc->attribute_or("xmlns") == "http://www.w3.org/2000/svg", std::string(label) + ": SVG namespace");
}

void test_svg() {
    check_svg(bp::make_sample_blueprint(), "sample");

    bp::Blueprint empty;
    empty.query = "EMPTY";
    check_svg(empty, "empty");

    bp::Blueprint hostile = bp::make_sample_blueprint();
    hostile.identity.part_number = "<script>&\"'</script>";
    hostile.identity.manufacturer = "A & B <Corp>";
    hostile.gotchas.push_back({.text = "VDD < 3.6 V & \"quoted\" 'text' ]]>", .source_id = "s1"});
    check_svg(hostile, "markup in data is escaped");
    check(!contains(bp::render::to_svg(hostile), "<script>"), "no raw markup from data");
}

const bp::render::PeripheralRoutes* find(const std::vector<bp::render::PeripheralRoutes>& map,
                                        std::string_view instance) {
    for (const auto& p : map) {
        if (p.instance == instance) return &p;
    }
    return nullptr;
}

const bp::render::SignalRoute* find(const bp::render::PeripheralRoutes* p, std::string_view signal) {
    if (p == nullptr) return nullptr;
    for (const auto& s : p->signals) {
        if (s.signal == signal) return &s;
    }
    return nullptr;
}

void test_natural_order() {
    using bp::render::natural_less;
    check(natural_less("TIM2", "TIM10"), "TIM2 < TIM10");
    check(!natural_less("TIM10", "TIM2"), "not TIM10 < TIM2");
    check(natural_less("CH1", "CH1N"), "CH1 < CH1N");
    check(natural_less("IN9", "IN10"), "IN9 < IN10");
    check(natural_less("A", "B") && !natural_less("B", "A"), "plain text order");
    check(!natural_less("CH01", "CH1") && !natural_less("CH1", "CH01"), "leading zeros are equivalent");
    check(!natural_less("X", "X"), "irreflexive");
    check(natural_less("", "A"), "empty first");
    check(bp::render::peripheral_group("I2C1") == "I2C", "group strips instance number");
    check(bp::render::peripheral_group("USART10") == "USART", "group strips multi-digit number");
    check(bp::render::peripheral_group("USB_OTG_FS") == "USB", "compound instance group");
    check(bp::render::peripheral_group("CAN") == "CAN", "group without number");
}

void test_peripheral_map() {
    const std::vector<bp::Pin> pins = {
        {.name = "PA9",  .number = 30, .functions = {"PA9", "USART1_TX", "TIM1_CH2"}, .source_id = "s1", .kind = bp::PinKind::Io},
        {.name = "PB6",  .number = 42, .functions = {"PB6", "USART1_TX", "I2C1_SCL", "TIM4_CH1"}, .source_id = "s1", .kind = bp::PinKind::Io},
        {.name = "PA10", .number = 31, .functions = {"PA10", "USART1_RX", "TIM1_CH3"}, .source_id = "s1", .kind = bp::PinKind::Io},
        {.name = "PA8",  .number = 29, .functions = {"PA8", "TIM1_CH1", "TIM1_CH1", "RCC_MCO"}, .source_id = "s1", .kind = bp::PinKind::Io},
        {.name = "PC1",  .number = 9,  .functions = {"PC1", "TIM10_CH1", "TIM2_CH10", "TIM2_CH2"}, .source_id = "s1", .kind = bp::PinKind::Io},
        {.name = "PA11", .number = 32, .functions = {"PA11", "USB_OTG_FS_DM", "EVENTOUT", "_X", "Y_"}, .source_id = "s1", .kind = bp::PinKind::Io},
        {.name = "PB14", .number = 51, .functions = {"PB14", "USB_OTG_HS_DM"}, .source_id = "s1", .kind = bp::PinKind::Io},
        {.name = "VDD",  .number = 48, .functions = {"VDD"}, .source_id = "s1", .kind = bp::PinKind::Power},
    };
    const auto map = bp::render::build_peripheral_map(pins);

    const auto* usart1 = find(map, "USART1");
    const auto* tx = find(usart1, "TX");
    check(tx && tx->pins == std::vector<std::string>{"PA9", "PB6"}, "signal lists every pin, in pinout order");
    check(find(usart1, "RX") && find(usart1, "RX")->pins.size() == 1, "single-pin signal");
    check(usart1 && usart1->group == "USART", "instance group");

    const auto* ch1 = find(find(map, "TIM1"), "CH1");
    check(ch1 && ch1->pins.size() == 1, "duplicate function on one pin listed once");

    const auto* tim2 = find(map, "TIM2");
    check(tim2 && tim2->signals.size() == 2 && tim2->signals[0].signal == "CH2", "signals in natural order");

    check(find(find(map, "USB_OTG_FS"), "DM") != nullptr, "USB_OTG_FS kept as one instance");
    check(find(find(map, "USB_OTG_HS"), "DM") != nullptr, "USB_OTG_HS kept as one instance");
    check(find(map, "USB") == nullptr, "no bare USB instance from OTG signals");

    const auto* other = find(map, bp::render::kOtherInstance);
    check(find(other, "EVENTOUT") && find(other, "_X") && find(other, "Y_"), "unsplittable functions go to OTHER");
    check(!map.empty() && map.back().instance == bp::render::kOtherInstance, "OTHER sorted last");
    check(find(map, "VDD") == nullptr && find(other, "VDD") == nullptr, "pin's own name skipped");

    std::vector<std::string> order;
    for (const auto& p : map) order.push_back(p.instance);
    const auto pos = [&](std::string_view name) {
        return std::find(order.begin(), order.end(), name) - order.begin();
    };
    check(pos("RCC") < pos("USART1") && pos("USART1") < pos("I2C1") && pos("I2C1") < pos("USB_OTG_FS") &&
              pos("USB_OTG_FS") < pos("TIM1"),
          "groups ordered system, communication, timers");
    check(pos("TIM1") < pos("TIM2") && pos("TIM2") < pos("TIM4") && pos("TIM4") < pos("TIM10"),
          "instances in natural order");

    check(bp::render::build_peripheral_map({}).empty(), "empty pinout gives empty map");
}

void test_sheet_set() {
    const auto sample = bp::render::to_svg_set(bp::make_sample_blueprint());
    check(sample.size() == 3, "sample set: overview, pin table, peripheral map");
    if (sample.size() == 3) {
        check(sample[0].name == "01-overview" && sample[1].name == "02-pin-table" &&
                  sample[2].name == "03-peripheral-map",
              "sheet names numbered in order");
        check(contains(sample[2].svg, "3/3"), "sheet number in title block");
    }
    for (const auto& sheet : sample) {
        const auto doc = bp::xml::parse(sheet.svg);
        check(doc && doc->name == "svg", sheet.name + ": well-formed SVG");
    }

    // A large synthetic part must paginate and every page must stay well-formed.
    bp::Blueprint big = bp::make_sample_blueprint();
    big.pinout.clear();
    for (int n = 1; n <= 300; ++n) {
        bp::Pin pin{.name = "P" + std::to_string(n), .number = n, .functions = {}, .source_id = "s1",
                    .kind = bp::PinKind::Io};
        pin.functions.push_back(pin.name);
        for (int f = 0; f < 12; ++f) pin.functions.push_back(std::format("PER{}_SIG{}", f, n));
        pin.functions.push_back("EVENTOUT");
        big.pinout.push_back(std::move(pin));
    }
    const auto set = bp::render::to_svg_set(big);
    std::size_t pin_pages = 0, map_pages = 0;
    bool all_valid = true;
    for (const auto& sheet : set) {
        pin_pages += contains(sheet.name, "pin-table");
        map_pages += contains(sheet.name, "peripheral-map");
        all_valid = all_valid && bp::xml::parse(sheet.svg).has_value();
    }
    check(pin_pages > 1, "long pin table continues on more sheets");
    check(map_pages > 1, "large peripheral map continues on more sheets");
    check(all_valid, "every paginated sheet is well-formed");
    check(contains(set.back().svg, std::format("{}/{}", set.size(), set.size())), "last sheet is N/N");
    check(contains(set.back().svg, "(cont.)"), "oversized card continues with (cont.)");

    bp::Blueprint empty;
    empty.query = "EMPTY";
    const auto empty_set = bp::render::to_svg_set(empty);
    check(empty_set.size() == 3, "empty blueprint still gets one page per sheet");
    check(empty_set.size() == 3 && contains(empty_set[1].svg, "NO PIN DATA"), "empty pin table says so");
}

}  // namespace

namespace {

bp::Blueprint with_package(std::string package, int pins) {
    bp::Blueprint blueprint;
    blueprint.identity.part_number = "TEST";
    blueprint.identity.package = std::move(package);
    for (int n = 1; n <= pins; ++n) {
        blueprint.pinout.push_back(bp::Pin{.name = "IO" + std::to_string(n), .number = n, .functions = {},
                                           .source_id = "s1", .kind = bp::PinKind::Io});
    }
    return blueprint;
}

bool draws_top_view(const bp::Blueprint& blueprint, int pins) {
    const std::string svg = bp::render::to_svg(blueprint);
    return !contains(svg, "PACKAGE DRAWING NOT AVAILABLE") &&
           contains(svg, std::format("{} OF {} PINS SOURCED", pins, pins)) && bp::xml::parse(svg).has_value();
}

void test_top_view_packages() {
    check(draws_top_view(with_package("DIP28", 28), 28), "DIP28 drawn (two sides)");
    check(draws_top_view(with_package("SOIC8", 8), 8), "SOIC8 drawn");
    check(draws_top_view(with_package("TSSOP20", 20), 20), "TSSOP20 drawn");
    check(draws_top_view(with_package("28-PDIP", 28), 28), "distributor style 28-PDIP drawn");
    check(draws_top_view(with_package("56-QFN (7x7)", 56), 56), "distributor style 56-QFN drawn (four sides)");
    check(draws_top_view(with_package("LQFP48", 48), 48), "LQFP48 still drawn");
    check(!draws_top_view(with_package("SOT-23-5", 5), 5), "SOT-23 has no template");
    check(!draws_top_view(with_package("DIP7", 7), 7), "odd pin count is not a dual package");
    check(!draws_top_view(with_package("94-WLCSP", 94), 94), "WLCSP (ball grid) not drawn");

    const std::string many = bp::render::to_svg(with_package("TSSOP64", 64));
    check(contains(many, "64 OF 64 PINS SOURCED") && bp::xml::parse(many).has_value(), "64-pin dual package fits");
}

}  // namespace

int main() {
    test_top_view_packages();
    test_markdown();
    test_svg();
    test_natural_order();
    test_peripheral_map();
    test_sheet_set();
    return bp::test::report();
}
