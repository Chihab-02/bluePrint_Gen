#include <string>

#include "blueprint/render/markdown.hpp"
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

}  // namespace

int main() {
    test_markdown();
    test_svg();
    return bp::test::report();
}
