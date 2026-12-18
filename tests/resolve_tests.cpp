#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "blueprint/resolve/resolve.hpp"
#include "test_support.hpp"

namespace {

using bp::test::check;
using bp::test::contains;
using namespace bp::resolve;

// A fragment with one source record "s1" and the given facts tagged with it.
bp::Blueprint fragment(std::string url) {
    bp::Blueprint data;
    data.sources.push_back(bp::Source{.id = "s1", .url = std::move(url), .page = std::nullopt, .retrieved_at = "2026-12-18"});
    return data;
}

void add_spec(bp::Blueprint& data, std::string name, std::string value) {
    data.specs.push_back(bp::Spec{.name = std::move(name), .value = std::move(value), .unit = std::nullopt, .source_id = "s1"});
}

void add_pins(bp::Blueprint& data, int count) {
    for (int n = 1; n <= count; ++n) {
        data.pinout.push_back(bp::Pin{.name = "P" + std::to_string(n), .number = n, .functions = {},
                                      .source_id = "s1", .kind = bp::PinKind::Io});
    }
}

MergeInput input(std::string source, SourceKind kind, bp::Blueprint data, std::string listed = {}) {
    return MergeInput{.source = std::move(source), .kind = kind,
                      .contribution = Contribution{.data = std::move(data), .listed_package = std::move(listed),
                                                   .detail = "detail"}};
}

const bp::Spec* spec(const bp::Blueprint& bp, std::string_view name) {
    for (const auto& s : bp.specs) {
        if (s.name == name) return &s;
    }
    return nullptr;
}

bool has_note(const bp::Blueprint& bp, std::string_view text) {
    for (const auto& g : bp.gotchas) {
        if (contains(g.text, text)) return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
void test_merge_order_and_ids() {
    bp::Blueprint library = fragment("https://gitlab.com/kicad/x");
    library.identity.manufacturer = "from library";
    library.identity.package = "QFN56";
    add_pins(library, 56);
    bp::Blueprint distributor = fragment("https://www.digikey.com/p");
    distributor.identity.manufacturer = "Raspberry Pi";
    distributor.identity.part_number = "sc0914(13)";
    distributor.identity.type = bp::DeviceType::Mcu;
    add_spec(distributor, "Speed", "133MHz");
    distributor.gotchas.push_back(bp::Gotcha{.text = "distributor note", .source_id = "s1"});

    const Selection selection{.part_number = "SC0914(13)", .identified_by = "DigiKey", .picked = false, .several_packages = false};
    // Library first on purpose: merge must reorder by trust.
    auto result = merge("RP2040", selection, {input("KiCad", SourceKind::Library, library),
                                               input("DigiKey", SourceKind::Distributor, distributor, "56-QFN (7x7)")});
    const bp::Blueprint& bp = result.blueprint;
    check(bp.query == "RP2040", "query kept");
    check(bp.sources.size() == 2 && bp.sources[0].url == "https://www.digikey.com/p" && bp.sources[0].id == "s1" &&
              bp.sources[1].id == "s2",
          "sources renumbered in trust order");
    check(bp.identity.manufacturer == "Raspberry Pi", "identity from the most trusted source");
    check(bp.identity.part_number == "sc0914(13)", "spelling taken from the source that has the part");
    check(bp.identity.package == "QFN56", "drawing package from the library when the distributor gives none");
    check(spec(bp, "Speed") && spec(bp, "Speed")->source_id == "s1", "facts re-tagged with new ids");
    check(bp.pinout.size() == 56 && bp.pinout[0].source_id == "s2", "library pins re-tagged");
    check(bp.gotchas.size() == 1 && bp.gotchas[0].source_id == "s1", "source notes kept and re-tagged");
    check(result.outcomes.size() == 2 && result.outcomes[0].source == "DigiKey" &&
              result.outcomes[0].status == Status::Used && result.outcomes[0].source_ids == std::vector<std::string>{"s1"},
          "outcomes report used ids");
}

void test_merge_conflicts() {
    bp::Blueprint digikey = fragment("https://www.digikey.com/p");
    add_spec(digikey, "Product Status", "Active");
    add_spec(digikey, "Description", "one wording");
    add_spec(digikey, "Voltage", "1.8V ~ 5.5V");
    bp::Blueprint mouser = fragment("https://www.mouser.com/p");
    add_spec(mouser, "Lifecycle", "Not Recommended for New Designs");
    add_spec(mouser, "Description", "another wording");
    add_spec(mouser, "Voltage", "1.8 V ~ 5.5 v");
    bp::Blueprint other = fragment("https://example.com/");
    add_spec(other, "Voltage", "2.7V ~ 5.5V");

    auto result = merge("ATMEGA328P-PU", Selection{},
                        {input("DigiKey", SourceKind::Distributor, digikey), input("Mouser", SourceKind::Distributor, mouser),
                         input("Other", SourceKind::Distributor, other)});
    const bp::Blueprint& bp = result.blueprint;
    check(spec(bp, "Product Status") && spec(bp, "Lifecycle"), "both lifecycle rows kept");
    check(has_note(bp, "Sources disagree on the lifecycle: Active [s1] vs Not Recommended for New Designs [s2]"),
          "lifecycle disagreement reported with both sources");
    check(!has_note(bp, "Description"), "descriptive text is not compared");
    check(spec(bp, "Voltage")->value == "1.8V ~ 5.5V", "first (most trusted) value kept");
    check(has_note(bp, "Sources disagree on Voltage: 1.8V ~ 5.5V [s1] vs 2.7V ~ 5.5V [s3]"),
          "different value reported; spacing and case differences are not");
}

void test_merge_package_check() {
    bp::Blueprint kicad = fragment("https://gitlab.com/kicad/x");
    kicad.identity.package = "AQFN73";
    add_pins(kicad, 73);
    kicad.documents.push_back(bp::Document{.kind = bp::DocumentKind::Datasheet, .title = "ds", .url = "https://k/ds",
                                           .verified = false, .revision = std::nullopt});
    bp::Blueprint digikey = fragment("https://www.digikey.com/ckaa");

    const Selection ckaa{.part_number = "NRF52840-CKAA-R", .identified_by = "DigiKey", .picked = true, .several_packages = true};
    auto refused = merge("nRF52840", ckaa, {input("DigiKey", SourceKind::Distributor, digikey, "94-WLCSP (3.54x3.61)"),
                                            input("KiCad", SourceKind::Library, kicad)});
    check(refused.blueprint.pinout.empty(), "library pins refused for another package");
    check(refused.blueprint.documents.empty() && refused.blueprint.sources.size() == 1,
          "nothing else from the refused source is merged");
    check(refused.outcomes[1].status == Status::Refused && contains(refused.outcomes[1].detail, "AQFN73") &&
              refused.outcomes[1].source_ids.empty(),
          "refusal reported");
    check(has_note(refused.blueprint, "No pinout:") && refused.blueprint.identity.package == "94-WLCSP (3.54x3.61)",
          "note explains it; package is the listed one");

    const Selection qiaa{.part_number = "NRF52840-QIAA-R7", .identified_by = "DigiKey", .picked = true, .several_packages = true};
    auto used = merge("nRF52840", qiaa, {input("DigiKey", SourceKind::Distributor, fragment("https://www.digikey.com/q"),
                                               "73-QFN (7x7)"),
                                         input("KiCad", SourceKind::Library, kicad)});
    check(used.blueprint.pinout.size() == 73 && has_note(used.blueprint, "pin counts match"),
          "matching package: pins used and confirmed");

    auto family = merge("nRF52840", Selection{.part_number = {}, .identified_by = {}, .picked = false, .several_packages = true},
                        {input("KiCad", SourceKind::Library, kicad)});
    check(family.blueprint.pinout.size() == 73 && has_note(family.blueprint, "different pin counts"),
          "family name with several packages: pins used with a warning");

    bp::Blueprint st = fragment("https://github.com/STMicroelectronics/x");
    st.identity.package = "LQFP48";
    add_pins(st, 48);
    auto vendor = merge("STM32", Selection{.part_number = "STM32F103C8T6", .identified_by = "DigiKey", .picked = false,
                                           .several_packages = false},
                        {input("ST", SourceKind::Vendor, st), input("DigiKey", SourceKind::Distributor,
                                                                    fragment("https://www.digikey.com/s"), "64-LQFP")});
    check(vendor.blueprint.pinout.size() == 48, "vendor pins are never refused by the library check");
}

// ---------------------------------------------------------------------------
// Fake sources for the resolver.
struct FakeSource : Source {
    std::string name_;
    SourceKind kind_ = SourceKind::Distributor;
    std::string unavailable;
    bool identifies_ = false;
    Identification identification;
    bool fail_lookup = false;
    std::optional<Contribution> contribution;
    std::vector<LookupRequest>* lookups = nullptr;

    std::string_view name() const override { return name_; }
    SourceKind kind() const override { return kind_; }
    std::string unavailable_reason() const override { return unavailable; }
    bool identifies() const override { return identifies_; }
    bp::Result<Identification> identify(std::string_view) override { return identification; }
    bp::Result<LookupResult> lookup(const LookupRequest& request) override {
        if (lookups != nullptr) lookups->push_back(request);
        if (fail_lookup) return bp::fail("connection refused");
        return LookupResult{.contribution = contribution, .detail = contribution ? "" : "nothing here"};
    }
};

struct ScriptedChooser : Chooser {
    std::optional<std::size_t> answer;
    int calls = 0;
    std::optional<std::size_t> choose(std::string_view, std::string_view, const std::vector<Candidate>&) override {
        ++calls;
        return answer;
    }
};

std::unique_ptr<FakeSource> fake(std::string name, SourceKind kind) {
    auto source = std::make_unique<FakeSource>();
    source->name_ = std::move(name);
    source->kind_ = kind;
    return source;
}

Contribution contribution_from(std::string url, int pins = 0) {
    bp::Blueprint data = fragment(std::move(url));
    add_pins(data, pins);
    return Contribution{.data = std::move(data), .listed_package = {}, .detail = "used"};
}

void test_resolver_identify() {
    std::vector<LookupRequest> lookups;
    auto first = fake("First", SourceKind::Distributor);
    first->identifies_ = true;
    first->identification.candidates = {Candidate{.part_number = "X-A", .label = "", .package = "48-QFN"},
                                        Candidate{.part_number = "X-B", .label = "", .package = "94-WLCSP"}};
    first->contribution = contribution_from("https://first/");
    first->lookups = &lookups;
    auto second = fake("Second", SourceKind::Distributor);
    second->identifies_ = true;
    second->identification.candidates = {Candidate{.part_number = "X-C", .label = "", .package = ""}};
    second->lookups = &lookups;

    Resolver resolver;
    resolver.add(std::move(first));
    resolver.add(std::move(second));
    ScriptedChooser chooser;
    chooser.answer = 1;
    const Resolution resolution = resolver.resolve("X", chooser);
    check(chooser.calls == 1, "the user is asked once");
    check(resolution.selection.part_number == "X-B" && resolution.selection.picked &&
              resolution.selection.identified_by == "First" && resolution.selection.several_packages,
          "picked candidate selected; differing packages noticed");
    check(lookups.size() == 2 && lookups[0].part_number == "X-B" && lookups[1].query == "X",
          "every source is asked for the selected part");
    check(resolution.blueprint.identity.part_number == "X-B", "blueprint names the selected part");

    auto exact = fake("Exact", SourceKind::Distributor);
    exact->identifies_ = true;
    exact->identification.exact = "X-EXACT";
    Resolver exact_resolver;
    exact_resolver.add(std::move(exact));
    ScriptedChooser unused;
    check(exact_resolver.resolve("x-exact", unused).selection.part_number == "X-EXACT" && unused.calls == 0,
          "exact match needs no question");

    auto declined = fake("Lister", SourceKind::Distributor);
    declined->identifies_ = true;
    declined->identification.candidates = {Candidate{.part_number = "Y-A", .label = "", .package = ""}};
    auto again = fake("Lister2", SourceKind::Distributor);
    again->identifies_ = true;
    again->identification.candidates = {Candidate{.part_number = "Y-B", .label = "", .package = ""}};
    Resolver declined_resolver;
    declined_resolver.add(std::move(declined));
    declined_resolver.add(std::move(again));
    ScriptedChooser none;
    const Resolution nothing = declined_resolver.resolve("Y", none);
    check(none.calls == 1 && nothing.selection.part_number.empty(), "declining is not asked again by another source");
}

void test_resolver_gather() {
    std::vector<LookupRequest> library_lookups;
    auto vendor = fake("Vendor", SourceKind::Vendor);
    vendor->contribution = contribution_from("https://vendor/", 48);
    auto broken = fake("Broken", SourceKind::Distributor);
    broken->fail_lookup = true;
    auto off = fake("Offline", SourceKind::Distributor);
    off->unavailable = "API key not set";
    auto empty = fake("Empty", SourceKind::Distributor);
    auto library = fake("Library", SourceKind::Library);
    library->contribution = contribution_from("https://library/", 48);
    library->lookups = &library_lookups;

    Resolver resolver;
    resolver.add(std::move(library));   // registered first, but asked last
    resolver.add(std::move(broken));
    resolver.add(std::move(off));
    resolver.add(std::move(empty));
    resolver.add(std::move(vendor));
    ScriptedChooser chooser;
    const Resolution resolution = resolver.resolve("PART", chooser);
    const auto& report = resolution.report;
    check(report.size() == 5 && report[0].source == "Library", "report in registration order");
    check(report[0].status == Status::Skipped && contains(report[0].detail, "Vendor") && library_lookups.empty(),
          "library not asked when the vendor gave pins");
    check(report[1].status == Status::Failed && report[1].detail == "connection refused", "failure reported, run continues");
    check(report[2].status == Status::Skipped && report[2].detail == "API key not set", "unavailable source skipped");
    check(report[3].status == Status::NoMatch && report[3].detail == "nothing here", "no match reported");
    check(report[4].status == Status::Used && report[4].source_ids == std::vector<std::string>{"s1"}, "vendor used");
    check(resolution.blueprint.pinout.size() == 48 && resolution.blueprint.identity.part_number == "PART",
          "blueprint built from what worked");
}

}  // namespace

int main() {
    test_merge_order_and_ids();
    test_merge_conflicts();
    test_merge_package_check();
    test_resolver_identify();
    test_resolver_gather();
    return bp::test::report();
}
