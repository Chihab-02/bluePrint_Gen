// Minimal self-contained test runner for the XML parser.
#include <cstdlib>
#include <iostream>
#include <string_view>

#include "blueprint/xml/xml.hpp"

namespace {

int g_failed = 0;
int g_passed = 0;

void check(bool condition, std::string_view name) {
    if (condition) {
        ++g_passed;
    } else {
        ++g_failed;
        std::cerr << "FAIL: " << name << '\n';
    }
}

bool parses(std::string_view text) { return bp::xml::parse(text).has_value(); }

}  // namespace

int main() {
    const auto doc = bp::xml::parse(R"(<?xml version="1.0" encoding="UTF-8"?>
<!-- comment -->
<Mcu Family="STM32F1" Package='LQFP48'>
    <Core>Arm Cortex-M3</Core>
    <Flash>64</Flash>
    <Flash>128</Flash>
    <Voltage Max="3.6" Min="2"/>
    <Pin Name="PA9" Position="30" Type="I/O">
        <Signal Name="USART1_TX"/>
    </Pin>
    <Note>a &amp; b &lt;c&gt; &#176;C &#x41;</Note>
    <Raw><![CDATA[x < y]]></Raw>
</Mcu>)");
    check(doc.has_value(), "document parses");
    if (doc) {
        check(doc->name == "Mcu", "root name");
        check(doc->attribute_or("Family") == "STM32F1", "double-quoted attribute");
        check(doc->attribute_or("Package") == "LQFP48", "single-quoted attribute");
        check(doc->attribute("Missing") == nullptr, "missing attribute");
        check(doc->child("Core") && doc->child("Core")->trimmed_text() == "Arm Cortex-M3", "element text");
        int flash_count = 0;
        for (const auto& c : doc->children) flash_count += c.name == "Flash";
        check(flash_count == 2, "repeated elements");
        const auto* voltage = doc->child("Voltage");
        check(voltage && voltage->attribute_or("Max") == "3.6" && voltage->children.empty(), "self-closing element");
        const auto* pin = doc->child("Pin");
        check(pin && pin->children.size() == 1 && pin->children[0].attribute_or("Name") == "USART1_TX", "nested element");
        const auto* note = doc->child("Note");
        check(note && note->trimmed_text() == "a & b <c> \xC2\xB0" "C A", "entities and character references");
        const auto* raw = doc->child("Raw");
        check(raw && raw->text == "x < y", "CDATA");
    }

    check(!parses("<a><b></a></b>"), "mismatched tags rejected");
    check(!parses("<a>"), "unterminated element rejected");
    check(!parses("<a x=1/>"), "unquoted attribute rejected");
    check(!parses("<a>&bogus;</a>"), "unknown entity rejected");
    check(!parses("<a/><b/>"), "two roots rejected");
    check(!parses(std::string(200, '<') + "a"), "garbage rejected");

    std::cout << g_passed << " passed, " << g_failed << " failed\n";
    return g_failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
