#include <string>

#include "blueprint/sexpr/sexpr.hpp"
#include "test_support.hpp"

using bp::test::check;

namespace {

bool parses(std::string_view text) { return bp::sexpr::parse(text).has_value(); }

void test_kicad_shape() {
    const auto doc = bp::sexpr::parse(R"((kicad_symbol_lib
	(version 20251024)
	(symbol "ATmega48PV-10P"
		(property "Footprint" "Package_DIP:DIP-28_W7.62mm" (at 0 0 0))
		(symbol "ATmega48PV-10P_1_1"
			(pin bidirectional line (at 12.7 30.48 180) (length 2.54)
				(name "~{RESET}/PC6" (effects (font (size 1.27 1.27))))
				(number "1" (effects (font (size 1.27 1.27))))
				(alternate "PCINT14" bidirectional line))
			(pin power_in line (name "VCC") (number "7")))))
)");
    check(doc.has_value(), "KiCad-shaped document parses");
    if (!doc) return;
    check(doc->is_list && doc->head() == "kicad_symbol_lib", "root head");
    const auto* version = doc->find("version");
    check(version && version->atom_at(1) && *version->atom_at(1) == "20251024", "bare number atom");
    const auto* symbol = doc->find("symbol");
    check(symbol && symbol->atom_at(1) && *symbol->atom_at(1) == "ATmega48PV-10P", "quoted name");
    check(symbol && symbol->items[1].quoted, "quoted flag set");
    check(version && !version->items[1].quoted, "bare atom not quoted");
    const auto* property = symbol ? symbol->find("property") : nullptr;
    check(property && *property->atom_at(2) == "Package_DIP:DIP-28_W7.62mm", "string with ':' and '.'");
    const auto* unit = symbol ? symbol->find("symbol") : nullptr;
    const auto pins = unit ? unit->find_all("pin") : std::vector<const bp::sexpr::Node*>{};
    check(pins.size() == 2, "find_all");
    if (pins.size() == 2) {
        check(*pins[0]->atom_at(1) == "bidirectional", "pin type atom");
        check(*pins[0]->find("name")->atom_at(1) == "~{RESET}/PC6", "braces inside string");
        check(*pins[0]->find("alternate")->atom_at(1) == "PCINT14", "alternate");
        check(pins[1]->find("alternate") == nullptr, "missing child is nullptr");
    }
    check(doc->find("nope") == nullptr, "find on missing head");
    check(doc->atom_at(99) == nullptr, "atom_at out of range");
    check(doc->atom_at(1) == nullptr, "atom_at on a list element");
}

void test_strings() {
    const auto doc = bp::sexpr::parse(R"sx((s "a \"quoted\" word" "back\\slash" "line\nbreak" "" "(not a list)"))sx");
    check(doc.has_value(), "escapes parse");
    if (!doc) return;
    check(*doc->atom_at(1) == "a \"quoted\" word", "escaped quote");
    check(*doc->atom_at(2) == "back\\slash", "escaped backslash");
    check(*doc->atom_at(3) == "line\nbreak", "escaped newline");
    check(doc->atom_at(4) && doc->atom_at(4)->empty() && doc->items[4].quoted, "empty string");
    check(*doc->atom_at(5) == "(not a list)", "parentheses inside string");
}

void test_edge_cases() {
    check(parses("()"), "empty list");
    check(parses("  atom  "), "single atom");
    check(parses("(a(b)c)"), "no whitespace around parentheses");
    const auto empty = bp::sexpr::parse("()");
    check(empty && empty->head().empty(), "head of empty list is empty");
    const auto nested_head = bp::sexpr::parse("((a) b)");
    check(nested_head && nested_head->head().empty(), "head of list starting with a list is empty");

    check(!parses(""), "empty input rejected");
    check(!parses("(a"), "unterminated list rejected");
    check(!parses("a)"), "trailing ')' rejected");
    check(!parses(")"), "lone ')' rejected");
    check(!parses("(a \"b)"), "unterminated string rejected");
    check(!parses("(a \"b\\"), "dangling escape rejected");
    check(!parses("(a) (b)"), "two top-level expressions rejected");
    check(parses(std::string(128, '(') + std::string(128, ')')), "128 levels accepted");
    check(!parses(std::string(129, '(') + std::string(129, ')')), "129 levels rejected");
    check(!parses(std::string(100000, '(')), "deep garbage rejected without stack overflow");
}

}  // namespace

int main() {
    test_kicad_shape();
    test_strings();
    test_edge_cases();
    return bp::test::report();
}
