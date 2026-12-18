#include <string>
#include <string_view>

#include "blueprint/xml/xml.hpp"
#include "test_support.hpp"

using bp::test::check;

namespace {

bool parses(std::string_view text) { return bp::xml::parse(text).has_value(); }

// Text content of <a>...</a>, or "<error>" if it does not parse.
std::string text_of(std::string_view body) {
    const auto doc = bp::xml::parse("<a>" + std::string(body) + "</a>");
    return doc ? doc->text : std::string("<error>");
}

void test_document() {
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
    if (!doc) return;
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

void test_malformed() {
    check(!parses("<a><b></a></b>"), "mismatched tags rejected");
    check(!parses("<a>"), "unterminated element rejected");
    check(!parses("<a x=1/>"), "unquoted attribute rejected");
    check(!parses("<a>&bogus;</a>"), "unknown entity rejected");
    check(!parses("<a/><b/>"), "two roots rejected");
    check(!parses(std::string(200, '<') + "a"), "garbage rejected");
}

void test_character_references() {
    // Accepted: boundaries of each XML 1.0 Char range, one per UTF-8 length.
    check(text_of("&#9;&#10;&#13;") == "\t\n\r", "allowed control characters");
    check(text_of("&#x20;") == " ", "U+0020");
    check(text_of("&#x7F;") == "\x7F", "U+007F (1-byte max)");
    check(text_of("&#x80;") == "\xC2\x80", "U+0080 (2-byte min)");
    check(text_of("&#x7FF;") == "\xDF\xBF", "U+07FF (2-byte max)");
    check(text_of("&#xD7FF;") == "\xED\x9F\xBF", "U+D7FF (below surrogates)");
    check(text_of("&#xE000;") == "\xEE\x80\x80", "U+E000 (above surrogates)");
    check(text_of("&#xFFFD;") == "\xEF\xBF\xBD", "U+FFFD");
    check(text_of("&#x10000;") == "\xF0\x90\x80\x80", "U+10000 (4-byte min)");
    check(text_of("&#x10FFFD;") == "\xF4\x8F\xBF\xBD", "U+10FFFD");
    check(text_of("&#X41;") == "A", "uppercase X hex prefix");

    // Rejected: not XML 1.0 characters.
    check(!parses("<a>&#0;</a>"), "NUL rejected");
    check(!parses("<a>&#x0;</a>"), "hex NUL rejected");
    check(!parses("<a>&#x1F;</a>"), "U+001F rejected");
    check(!parses("<a>&#8;</a>"), "backspace rejected");
    check(!parses("<a>&#xD800;</a>"), "high surrogate rejected");
    check(!parses("<a>&#xDFFF;</a>"), "low surrogate rejected");
    check(!parses("<a>&#55296;</a>"), "decimal surrogate rejected");
    check(!parses("<a>&#xFFFE;</a>"), "U+FFFE rejected");
    check(!parses("<a>&#xFFFF;</a>"), "U+FFFF rejected");
    check(!parses("<a>&#xFDD0;</a>"), "U+FDD0 noncharacter rejected");
    check(!parses("<a>&#x1FFFF;</a>"), "plane-1 noncharacter rejected");
    check(!parses("<a>&#x10FFFF;</a>"), "U+10FFFF noncharacter rejected");
    check(!parses("<a>&#x110000;</a>"), "above U+10FFFF rejected");
    check(!parses("<a>&#x100000000;</a>"), "32-bit overflow rejected");
    check(!parses("<a>&#99999999999999999999;</a>"), "decimal overflow rejected");

    // Rejected: malformed references.
    check(!parses("<a>&#;</a>"), "empty decimal reference rejected");
    check(!parses("<a>&#x;</a>"), "empty hex reference rejected");
    check(!parses("<a>&#-65;</a>"), "negative reference rejected");
    check(!parses("<a>&#+65;</a>"), "signed reference rejected");
    check(!parses("<a>&#x4G;</a>"), "bad hex digit rejected");
    check(!parses("<a>&#65</a>"), "unterminated reference rejected");

    // Attribute values use the same decoder.
    check(!parses(R"(<a v="&#xD800;"/>)"), "surrogate in attribute rejected");
    const auto doc = bp::xml::parse(R"(<a v="&#x41;&#x42;"/>)");
    check(doc && doc->attribute_or("v") == "AB", "reference in attribute");
}

void test_doctype() {
    check(parses("<!DOCTYPE a><a/>"), "minimal DOCTYPE");
    check(parses(R"(<!DOCTYPE a SYSTEM "a.dtd"><a/>)"), "external DOCTYPE (SYSTEM)");
    check(parses(R"(<!DOCTYPE a PUBLIC "-//X//DTD A//EN" "http://x/a>b.dtd"><a/>)"),
          "external DOCTYPE with '>' in literal");
    check(parses(R"(<!DOCTYPE a SYSTEM 'it"s.dtd'><a/>)"), "single-quoted literal");

    check(parses(R"(<!DOCTYPE a [
  <!ELEMENT a (#PCDATA)>
  <!ATTLIST a v CDATA "x>y">
  <!ENTITY e "]>">
  <!-- comment with > and ] and "quote -->
  <?pi with > inside?>
]>
<a v="1">text</a>)"),
          "internal subset with '>' and ']' in literals, comments and PIs");
    check(parses(R"(<!DOCTYPE a SYSTEM "a.dtd" [ <!ELEMENT a EMPTY> ]><a/>)"),
          "external ID plus internal subset");

    const auto doc = bp::xml::parse(R"(<!DOCTYPE a [ <!ELEMENT a ANY> ]>  <a>ok</a>)");
    check(doc && doc->name == "a" && doc->text == "ok", "root after internal subset");

    check(!parses("<!DOCTYPE a"), "unterminated DOCTYPE rejected");
    check(!parses("<!DOCTYPE a [ <!ELEMENT a ANY> <a/>"), "unterminated internal subset rejected");
    check(!parses(R"(<!DOCTYPE a SYSTEM "a.dtd><a/>)"), "unterminated literal rejected");
    check(!parses("<!DOCTYPE a [ <!-- never closed ]><a/>"), "unterminated comment in DOCTYPE rejected");
    check(!parses("<!DOCTYPE a ]><a/>"), "unbalanced ']' rejected");
    check(!parses(R"(<!DOCTYPE a [ <!ENTITY e "x"> ]><a>&e;</a>)"),
          "internal entities are not expanded");
}

}  // namespace

int main() {
    test_document();
    test_malformed();
    test_character_references();
    test_doctype();
    return bp::test::report();
}
