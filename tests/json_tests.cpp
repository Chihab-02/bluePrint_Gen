// Minimal self-contained test runner for the JSON parser.
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string_view>

#include "blueprint/json/json.hpp"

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

bool parses(std::string_view text) { return bp::json::parse(text).has_value(); }

double number_of(std::string_view text) {
    auto v = bp::json::parse(text);
    return (v && v->as_number()) ? *v->as_number() : std::nan("");
}

std::string string_of(std::string_view text) {
    auto v = bp::json::parse(text);
    return (v && v->as_string()) ? *v->as_string() : std::string("<not a string>");
}

}  // namespace

int main() {
    // literals
    check(parses("true") && *bp::json::parse("true")->as_bool(), "true");
    check(parses("  null  "), "null with whitespace");
    check(!parses("nul"), "truncated literal rejected");

    // numbers
    check(number_of("0") == 0.0, "zero");
    check(number_of("-12") == -12.0, "negative int");
    check(number_of("3.25") == 3.25, "fraction");
    check(number_of("1e3") == 1000.0, "exponent");
    check(number_of("-2.5E-1") == -0.25, "negative fraction with exponent");
    check(!parses("01"), "leading zero rejected");
    check(!parses("-"), "lone minus rejected");
    check(!parses("1."), "trailing dot rejected");
    check(!parses(".5"), "leading dot rejected");

    // strings
    check(string_of(R"("hello")") == "hello", "simple string");
    check(string_of(R"("a\"b\\c\/d")") == "a\"b\\c/d", "escapes");
    check(string_of(R"("line\nbreak")") == "line\nbreak", "newline escape");
    check(string_of(R"("\u00b0C")") == "\xC2\xB0" "C", "unicode escape -> UTF-8 (degree sign)");
    check(string_of(R"("\ud83d\ude00")") == "\xF0\x9F\x98\x80", "surrogate pair -> 4-byte UTF-8");
    check(!parses(R"("unterminated)"), "unterminated string rejected");

    // arrays and objects
    check(parses("[]") && parses("{}"), "empty containers");
    check(parses("[1, \"two\", [3], {\"four\": 4}]"), "mixed array");
    check(!parses("[1,2,]"), "trailing comma in array rejected");
    check(!parses(R"({"a":1,})"), "trailing comma in object rejected");
    check(!parses(R"({"a" 1})"), "missing colon rejected");
    check(!parses("[1] x"), "trailing garbage rejected");

    // Mouser-shaped document
    const auto doc = bp::json::parse(R"({
        "Errors": [],
        "SearchResults": {
            "NumberOfResult": 1,
            "Parts": [{"Manufacturer": "STMicroelectronics", "DataSheetUrl": ""}]
        }
    })");
    check(doc.has_value(), "mouser document parses");
    if (doc) {
        const auto* results = doc->find("SearchResults");
        const auto* parts = results ? results->find("Parts") : nullptr;
        const auto* list = parts ? parts->as_array() : nullptr;
        check(list && list->size() == 1, "mouser parts array");
        check(list && (*list)[0].string_or("Manufacturer") == "STMicroelectronics",
              "mouser manufacturer field");
    }

    // nesting limit
    check(!parses(std::string(100, '[') + std::string(100, ']')), "nesting depth limit");

    // escape: the result must parse back to the original text
    {
        const std::string raw = "a\"b\\c\nd\te\x01" "f/\xc3\xa9";
        const auto back = bp::json::parse("\"" + bp::json::escape(raw) + "\"");
        check(back && back->as_string() && *back->as_string() == raw, "escape round-trips");
        check(bp::json::escape("\"}],\"x\":\"") == "\\\"}],\\\"x\\\":\\\"", "escape blocks structure injection");
    }

    std::cout << g_passed << " passed, " << g_failed << " failed\n";
    return g_failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
