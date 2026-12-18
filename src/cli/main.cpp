#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <format>
#include <iostream>
#include <string>
#include <string_view>

#include "blueprint/config.hpp"
#include "blueprint/net/http.hpp"
#include "blueprint/render/markdown.hpp"
#include "blueprint/render/svg.hpp"
#include "blueprint/sample.hpp"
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

void add_kicad_pins(bp::Blueprint& blueprint, std::string_view query, bool offline) {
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
    const bool exact = match.kind == Kind::Exact || match.kind == Kind::Wildcard;
    bp::sources::apply_kicad_symbol(blueprint, *symbol, bp::sources::library_of(match.path),
                                    library.source_url(match.path), today(), exact);
    std::cerr << "KiCad: " << bp::sources::library_of(match.path) << '/' << symbol->name << " ("
              << symbol->pins.size() << " pins" << (exact ? "" : ", matched by prefix") << ")\n";
}

bool interactive_terminal() {
#ifdef _WIN32
    return _isatty(_fileno(stdin)) != 0 && _isatty(_fileno(stderr)) != 0;
#else
    return isatty(fileno(stdin)) != 0 && isatty(fileno(stderr)) != 0;
#endif
}

// Lists the versions and, in an interactive terminal, lets the user pick one.
// Returns nullptr when nothing was picked.
const bp::sources::MouserPart* choose_version(std::string_view family,
                                              const std::vector<const bp::sources::MouserPart*>& versions) {
    constexpr std::size_t kMaxListed = 20;
    const std::size_t listed = std::min(versions.size(), kMaxListed);
    std::cerr << "Mouser: " << family << " is a family name; Mouser lists " << versions.size()
              << " orderable version" << (versions.size() == 1 ? "" : "s") << ":\n";
    for (std::size_t k = 0; k < listed; ++k) {
        const auto& part = *versions[k];
        std::cerr << std::format("  {:>2}) {:<24} {}\n", k + 1, part.manufacturer_part_number,
                                 part.category.empty() ? part.description : part.category);
    }
    if (versions.size() > listed) std::cerr << "      ... " << versions.size() - listed << " more\n";

    if (!interactive_terminal()) {
        std::cerr << "Mouser: not merged; run again with one of these part numbers.\n";
        return nullptr;
    }
    std::cerr << "Which one? [1-" << listed << ", Enter = skip]: " << std::flush;
    std::string line;
    if (!std::getline(std::cin, line) || line.empty()) return nullptr;
    std::size_t choice = 0;
    const auto [end, ec] = std::from_chars(line.data(), line.data() + line.size(), choice);
    if (ec != std::errc{} || end != line.data() + line.size() || choice < 1 || choice > listed) {
        std::cerr << "Mouser: '" << line << "' is not in the list; not merged.\n";
        return nullptr;
    }
    return versions[choice - 1];
}

// Merges Mouser data. Returns the part number of a version the user picked
// from a family name, or an empty string.
std::string add_mouser_data(bp::Blueprint& blueprint, std::string_view query, bool offline) {
    if (offline) {
        std::cerr << "note: offline mode; using cached data only\n";
        return {};
    }
    const auto api_key = bp::read_setting("MOUSER_API_KEY");
    if (!api_key) {
        std::cerr << "note: MOUSER_API_KEY not set; skipping distributor lookup\n";
        return {};
    }
    const bp::net::HttpClient http(bp::net::HttpOptions{.max_redirects = 0});
    const bp::sources::MouserClient mouser(*api_key, http);
    const auto parts = mouser.search(query);
    if (!parts) {
        std::cerr << "warning: " << parts.error().message << '\n';
        return {};
    }
    if (const auto* part = bp::sources::select_part(*parts, query)) {
        bp::sources::apply_mouser_part(blueprint, *part, today());
        std::cerr << "Mouser: " << part->manufacturer_part_number << " (" << part->manufacturer << ")\n";
        return {};
    }
    if (parts->empty()) {
        std::cerr << "Mouser: no results for " << query << '\n';
        return {};
    }
    if (const auto versions = bp::sources::family_versions(*parts, query); !versions.empty()) {
        const auto* picked = choose_version(query, versions);
        if (picked == nullptr) return {};
        blueprint.identity.part_number = picked->manufacturer_part_number;
        bp::sources::apply_mouser_part(blueprint, *picked, today());
        std::cerr << "Mouser: " << picked->manufacturer_part_number << " (" << picked->manufacturer << ")\n";
        return picked->manufacturer_part_number;
    }
    std::cerr << "Mouser: no exact match for " << query << "; not merged. Related:";
    for (std::size_t k = 0; k < parts->size() && k < 5; ++k) {
        std::cerr << ' ' << (*parts)[k].manufacturer_part_number;
    }
    std::cerr << (parts->size() > 5 ? " ...\n" : "\n");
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

    // Distributor data for any part; skipped (not an error) without an API key.
    const std::string chosen = add_mouser_data(blueprint, query, offline);

    // Generic pin source for parts without a vendor pin database.
    if (blueprint.pinout.empty()) {
        add_kicad_pins(blueprint, query, offline);
        // The symbol is drawn for the family name; the chosen version may come in another package.
        if (!chosen.empty() && !blueprint.pinout.empty() && blueprint.sources.size() >= 2) {
            blueprint.gotchas.push_back(bp::Gotcha{
                .text = std::format("Pinout is from the generic {} symbol{}. Check in the datasheet that {} "
                                    "uses this package.",
                                    query,
                                    blueprint.identity.package ? " (" + *blueprint.identity.package + ")" : "",
                                    chosen),
                .source_id = blueprint.sources.back().id});
        }
    }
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
