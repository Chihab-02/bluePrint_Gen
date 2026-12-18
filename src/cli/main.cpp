#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <format>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "blueprint/config.hpp"
#include "blueprint/net/http.hpp"
#include "blueprint/render/markdown.hpp"
#include "blueprint/render/svg.hpp"
#include "blueprint/sample.hpp"
#include "blueprint/sources/digikey.hpp"
#include "blueprint/sources/kicad.hpp"
#include "blueprint/sources/mouser.hpp"
#include "blueprint/sources/st_pin_data.hpp"
#include "blueprint/version.hpp"

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace {

void print_usage() {
    std::cerr << "BluePrint-Gen v" << bp::version() << '\n'
              << "usage:\n"
              << "  blueprint <device-or-part-number>   print the built-in sample blueprint\n"
              << "  blueprint --svg <device>            blueprint overview sheet as SVG\n"
              << "  blueprint --sheets <dir> <device>   full drawing set, one SVG per sheet\n"
              << "  blueprint --mouser <part-number>    look up a part on Mouser\n";
}

std::string today() {
    return std::format("{:%F}", std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now()));
}

bool is_stm32(std::string_view part) {
    if (part.size() < 5) return false;
    std::string prefix(part.substr(0, 5));
    for (char& c : prefix) c = (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
    return prefix == "STM32";
}

bool offline_mode() {
    const auto value = bp::read_setting("BLUEPRINT_OFFLINE");
    return value && *value != "0";
}

std::filesystem::path cache_dir() {
    return bp::read_setting("BLUEPRINT_CACHE_DIR").value_or("cache");
}

// The orderable part the distributors agreed on.
struct Selection {
    std::string part_number;   // empty: no distributor identified the part
    bool picked = false;       // chosen by the user from a list (the query was a family or alias name)
    std::string package;       // as listed by DigiKey, e.g. "56-QFN (7x7)"
    std::string source_id;     // source that listed the package
    bool offered = false;      // a list was shown, so no other source asks again
    bool several_packages = false;   // the listed versions come in packages with different pin counts
};

void add_kicad_pins(bp::Blueprint& blueprint, std::string_view query, bool offline, const Selection& selection) {
    const bp::net::HttpClient http(bp::net::HttpOptions{.connect_timeout = std::chrono::seconds(10),
                                                        .total_timeout = std::chrono::seconds(180),
                                                        .max_redirects = 5});
    bp::sources::KicadLibrary library(http, cache_dir(), offline);
    if (auto ok = library.open(); !ok) {
        std::cerr << "warning: " << ok.error().message << '\n';
        return;
    }
    if (!library.warning().empty()) std::cerr << "warning: " << library.warning() << '\n';

    using Kind = bp::sources::SymbolMatch::Kind;
    const auto match = bp::sources::match_symbol(library.index(), query);
    if (match.kind == Kind::None || match.kind == Kind::Ambiguous) {
        std::cerr << "KiCad: " << (match.kind == Kind::None ? "no symbol for " : "ambiguous symbol for ") << query;
        if (!match.candidates.empty()) {
            std::cerr << "; candidates:";
            for (const auto& candidate : match.candidates) std::cerr << ' ' << candidate;
        }
        std::cerr << '\n';
        return;
    }
    const auto symbol = library.load(match.path);
    if (!symbol) {
        std::cerr << "warning: " << symbol.error().message << '\n';
        return;
    }
    const std::string symbol_name = bp::sources::library_of(match.path) + '/' + symbol->name;

    // A symbol is drawn for one package; refuse it when the selected part comes in another.
    std::optional<std::string> symbol_package;
    if (const auto footprint = symbol->properties.find("Footprint"); footprint != symbol->properties.end()) {
        symbol_package = bp::sources::package_from_footprint(footprint->second);
    }
    const auto symbol_pins = symbol_package ? bp::sources::package_pin_count(*symbol_package) : std::nullopt;
    const auto part_pins = bp::sources::package_pin_count(selection.package);
    if (symbol_pins && part_pins && *symbol_pins != *part_pins) {
        std::cerr << "KiCad: " << symbol_name << " is drawn for " << *symbol_package << ", but "
                  << selection.part_number << " is " << selection.package << "; pinout not used\n";
        blueprint.gotchas.push_back(bp::Gotcha{
            .text = std::format("No pinout: the KiCad symbol {} is drawn for {}, but {} comes in {}. Use the "
                                "datasheet pin table for this package.",
                                symbol->name, *symbol_package, selection.part_number, selection.package),
            .source_id = selection.source_id});
        return;
    }

    const bool exact = match.kind == Kind::Exact || match.kind == Kind::Wildcard;
    bp::sources::apply_kicad_symbol(blueprint, *symbol, bp::sources::library_of(match.path),
                                    library.source_url(match.path), today(), exact);
    std::cerr << "KiCad: " << symbol_name << " (" << symbol->pins.size() << " pins"
              << (exact ? "" : ", matched by prefix") << ")\n";

    if (selection.part_number.empty() && selection.several_packages) {
        blueprint.gotchas.push_back(bp::Gotcha{
            .text = std::format("{} is sold in packages with different pin counts; this pinout is for the KiCad "
                                "symbol's {}. Give a full part number to check it against the package.",
                                query, symbol_package.value_or("package")),
            .source_id = blueprint.sources.back().id});
    }
    if (selection.picked) {
        const std::string package = symbol_package ? " (" + *symbol_package + ")" : "";
        const std::string text =
            symbol_pins && part_pins
                ? std::format("Pinout is from the generic {} KiCad symbol{}; {} is listed as {}: pin counts match.",
                              symbol->name, package, selection.part_number, selection.package)
                : std::format("Pinout is from the generic {} KiCad symbol{}. Check in the datasheet that {} uses "
                              "this package.",
                              symbol->name, package, selection.part_number);
        blueprint.gotchas.push_back(bp::Gotcha{.text = text, .source_id = blueprint.sources.back().id});
    }
}

bool interactive_terminal() {
#ifdef _WIN32
    return _isatty(_fileno(stdin)) != 0 && _isatty(_fileno(stderr)) != 0;
#else
    return isatty(fileno(stdin)) != 0 && isatty(fileno(stderr)) != 0;
#endif
}

struct Choice {
    std::string part_number;
    std::string label;   // category, package
};

// Lists the choices and, in an interactive terminal, lets the user pick one.
std::optional<std::size_t> choose(std::string_view source, std::string_view query, const std::vector<Choice>& choices) {
    std::cerr << source << ": no exact match for " << query << "; it lists " << choices.size() << " part"
              << (choices.size() == 1 ? "" : "s") << ":\n";
    for (std::size_t k = 0; k < choices.size(); ++k) {
        std::cerr << std::format("  {:>2}) {:<24} {}\n", k + 1, choices[k].part_number, choices[k].label);
    }
    if (!interactive_terminal()) {
        std::cerr << source << ": not merged; run again with one of these part numbers.\n";
        return std::nullopt;
    }
    std::cerr << "Which one? [1-" << choices.size() << ", Enter = skip]: " << std::flush;
    std::string line;
    if (!std::getline(std::cin, line) || line.empty()) return std::nullopt;
    std::size_t choice = 0;
    const auto [end, ec] = std::from_chars(line.data(), line.data() + line.size(), choice);
    if (ec != std::errc{} || end != line.data() + line.size() || choice < 1 || choice > choices.size()) {
        std::cerr << source << ": '" << line << "' is not in the list; not merged.\n";
        return std::nullopt;
    }
    return choice - 1;
}

std::string join_label(std::string_view first, std::string_view second) {
    if (first.empty()) return std::string(second);
    if (second.empty()) return std::string(first);
    return std::string(first) + "  ·  " + std::string(second);
}

// DigiKey product data (when DIGIKEY_CLIENT_ID and DIGIKEY_CLIENT_SECRET are set).
Selection add_digikey_data(bp::Blueprint& blueprint, std::string_view query) {
    const auto client_id = bp::read_setting("DIGIKEY_CLIENT_ID");
    const auto client_secret = bp::read_setting("DIGIKEY_CLIENT_SECRET");
    if (!client_id || !client_secret) {
        std::cerr << "note: DIGIKEY_CLIENT_ID / DIGIKEY_CLIENT_SECRET not set; skipping DigiKey\n";
        return {};
    }
    const bp::net::HttpClient http(bp::net::HttpOptions{.max_redirects = 0});
    const bp::sources::DigikeyClient digikey(*client_id, *client_secret, http);
    const auto search = digikey.search(query);
    if (!search) {
        std::cerr << "warning: " << search.error().message << '\n';
        return {};
    }

    const bp::sources::DigikeyProduct* product = bp::sources::select_product(*search, query);
    bool picked = false;
    if (product == nullptr) {
        const auto candidates = bp::sources::product_choices(*search, query, 20);
        if (candidates.empty()) {
            std::cerr << "DigiKey: no results for " << query << '\n';
            return {};
        }
        std::vector<Choice> choices;
        std::vector<int> pin_counts;
        for (const auto* candidate : candidates) {
            choices.push_back({candidate->manufacturer_part_number, join_label(candidate->category, candidate->package)});
            if (const auto pins = bp::sources::package_pin_count(candidate->package)) pin_counts.push_back(*pins);
        }
        const bool several_packages =
            !pin_counts.empty() && std::any_of(pin_counts.begin(), pin_counts.end(),
                                               [&](int pins) { return pins != pin_counts.front(); });
        const auto index = choose("DigiKey", query, choices);
        if (!index) return Selection{.part_number = {}, .picked = false, .package = {}, .source_id = {},
                                     .offered = true, .several_packages = several_packages};
        product = candidates[*index];
        picked = true;
        blueprint.identity.part_number = product->manufacturer_part_number;
    }
    bp::sources::apply_digikey_product(blueprint, *product, today());
    std::cerr << "DigiKey: " << product->manufacturer_part_number << " (" << product->manufacturer << ")\n";
    return Selection{.part_number = product->manufacturer_part_number,
                     .picked = picked,
                     .package = product->package,
                     .source_id = blueprint.sources.back().id,
                     .offered = picked,
                     .several_packages = false};
}

// Mouser data (when MOUSER_API_KEY is set). With `allow_pick`, a family name
// lists Mouser's versions; returns the part number the user picked, if any.
std::string add_mouser_data(bp::Blueprint& blueprint, std::string_view part_number, bool allow_pick) {
    const auto api_key = bp::read_setting("MOUSER_API_KEY");
    if (!api_key) {
        std::cerr << "note: MOUSER_API_KEY not set; skipping Mouser\n";
        return {};
    }
    const bp::net::HttpClient http(bp::net::HttpOptions{.max_redirects = 0});
    const bp::sources::MouserClient mouser(*api_key, http);
    const auto parts = mouser.search(part_number);
    if (!parts) {
        std::cerr << "warning: " << parts.error().message << '\n';
        return {};
    }
    if (const auto* part = bp::sources::select_part(*parts, part_number)) {
        bp::sources::apply_mouser_part(blueprint, *part, today());
        std::cerr << "Mouser: " << part->manufacturer_part_number << " (" << part->manufacturer << ")\n";
        return {};
    }
    if (parts->empty()) {
        std::cerr << "Mouser: no results for " << part_number << '\n';
        return {};
    }
    const auto versions = bp::sources::family_versions(*parts, part_number);
    if (allow_pick && !versions.empty()) {
        std::vector<Choice> choices;
        for (std::size_t k = 0; k < versions.size() && k < 20; ++k) {
            choices.push_back({versions[k]->manufacturer_part_number,
                               versions[k]->category.empty() ? versions[k]->description : versions[k]->category});
        }
        const auto index = choose("Mouser", part_number, choices);
        if (!index) return {};
        const auto* picked = versions[*index];
        blueprint.identity.part_number = picked->manufacturer_part_number;
        bp::sources::apply_mouser_part(blueprint, *picked, today());
        std::cerr << "Mouser: " << picked->manufacturer_part_number << " (" << picked->manufacturer << ")\n";
        return picked->manufacturer_part_number;
    }
    std::cerr << "Mouser: no exact match for " << part_number << "; not merged\n";
    return {};
}

// Built-in sample data (if it matches) enriched with structured sources.
bp::Blueprint build_blueprint(std::string_view query) {
    const bool offline = offline_mode();
    bp::Blueprint blueprint = bp::make_sample_blueprint();
    if (query != blueprint.query) {
        blueprint = bp::Blueprint{};
        blueprint.query = std::string(query);
        blueprint.identity.part_number = std::string(query);
    }

    if (is_stm32(query) && !offline) {
        const bp::net::HttpClient http;
        const bp::sources::StPinDataClient st(http);
        const auto mcu = st.fetch(query);
        if (mcu) {
            bp::sources::apply_st_mcu(blueprint, *mcu, today());
            std::cerr << "ST pin data: " << mcu->ref_name << " (" << mcu->pins.size() << " pins)\n";
        } else {
            std::cerr << "warning: " << mcu.error().message << '\n';
        }
    }

    // Distributor data; each is skipped (not an error) without credentials.
    // DigiKey resolves family and alias names, then Mouser is asked for the same part.
    Selection selection;
    if (offline) {
        std::cerr << "note: offline mode; using cached data only\n";
    } else {
        selection = add_digikey_data(blueprint, query);
        if (selection.part_number.empty()) {
            if (std::string picked = add_mouser_data(blueprint, query, !selection.offered); !picked.empty()) {
                selection.part_number = std::move(picked);
                selection.picked = true;
            }
        } else {
            add_mouser_data(blueprint, selection.part_number, false);
        }
    }

    // Generic pin source for parts without a vendor pin database.
    if (blueprint.pinout.empty()) add_kicad_pins(blueprint, query, offline, selection);
    if (!blueprint.identity.package && !selection.package.empty()) blueprint.identity.package = selection.package;
    return blueprint;
}

int run_svg(std::string_view query) {
    std::cout << bp::render::to_svg(build_blueprint(query));
    return EXIT_SUCCESS;
}

int run_sheets(const std::filesystem::path& dir, std::string_view query) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        std::cerr << "error: cannot create " << dir.string() << ": " << ec.message() << '\n';
        return EXIT_FAILURE;
    }
    for (const auto& sheet : bp::render::to_svg_set(build_blueprint(query))) {
        const std::filesystem::path path = dir / (sheet.name + ".svg");
        std::ofstream file(path, std::ios::binary);
        file << sheet.svg;
        if (!file.flush()) {
            std::cerr << "error: cannot write " << path.string() << '\n';
            return EXIT_FAILURE;
        }
        std::cout << path.string() << '\n';
    }
    return EXIT_SUCCESS;
}

int run_sample(std::string_view query) {
    std::cout << bp::render::to_markdown(build_blueprint(query));
    return EXIT_SUCCESS;
}

std::string_view or_placeholder(const std::string& value, std::string_view placeholder) {
    return value.empty() ? placeholder : std::string_view(value);
}

void print_part(const bp::sources::MouserPart& part) {
    std::cout << part.manufacturer_part_number << " (" << or_placeholder(part.manufacturer, "unknown manufacturer") << ")\n"
              << "  " << or_placeholder(part.description, "(no description)") << '\n'
              << "  Category    : " << or_placeholder(part.category, "(unknown)") << '\n'
              << "  Datasheet   : " << or_placeholder(part.datasheet_url, "(none)") << '\n'
              << "  Lifecycle   : " << or_placeholder(part.lifecycle_status, "(unknown)") << '\n'
              << "  Mouser P/N  : " << or_placeholder(part.mouser_part_number, "(none)") << '\n'
              << "  Product page: " << or_placeholder(part.product_url, "(none)") << '\n';
}

int run_mouser(std::string_view part_number) {
    const auto api_key = bp::read_setting("MOUSER_API_KEY");
    if (!api_key) {
        std::cerr << "error: MOUSER_API_KEY is not set (environment or .env)\n";
        return EXIT_FAILURE;
    }

    const bp::net::HttpClient http(bp::net::HttpOptions{.max_redirects = 0});
    const bp::sources::MouserClient mouser(*api_key, http);

    const auto parts = mouser.search(part_number);
    if (!parts) {
        std::cerr << "error: " << parts.error().message << '\n';
        return EXIT_FAILURE;
    }
    if (parts->empty()) {
        std::cerr << "no results for " << part_number << '\n';
        return EXIT_FAILURE;
    }

    for (const auto& part : *parts) {
        print_part(part);
    }
    return EXIT_SUCCESS;
}

}  // namespace

int main(int argc, char* argv[]) {
    const bp::net::CurlGlobal curl_global;

    if (argc == 3 && std::string_view(argv[1]) == "--svg") {
        return run_svg(argv[2]);
    }
    if (argc == 4 && std::string_view(argv[1]) == "--sheets") {
        return run_sheets(argv[2], argv[3]);
    }
    if (argc == 3 && std::string_view(argv[1]) == "--mouser") {
        return run_mouser(argv[2]);
    }
    if (argc == 2 && std::string_view(argv[1]).substr(0, 2) != "--") {
        return run_sample(argv[1]);
    }
    print_usage();
    return EXIT_FAILURE;
}
