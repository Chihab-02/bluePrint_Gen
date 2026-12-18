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
#include "blueprint/process/process.hpp"
#include "blueprint/render/markdown.hpp"
#include "blueprint/render/svg.hpp"
#include "blueprint/resolve/default_sources.hpp"
#include "blueprint/resolve/resolve.hpp"
#include "blueprint/sources/mouser.hpp"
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
              << "  blueprint --png <dir> <device>      drawing set as SVG + PNG (needs rsvg-convert)\n"
              << "  blueprint --mouser <part-number>    look up a part on Mouser\n";
}

std::string today() {
    return std::format("{:%F}", std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now()));
}

bool offline_mode() {
    const auto value = bp::read_setting("BLUEPRINT_OFFLINE");
    return value && *value != "0";
}

bool interactive_terminal() {
#ifdef _WIN32
    return _isatty(_fileno(stdin)) != 0 && _isatty(_fileno(stderr)) != 0;
#else
    return isatty(fileno(stdin)) != 0 && isatty(fileno(stderr)) != 0;
#endif
}

// Lists the candidates and, in an interactive terminal, asks which one is meant.
class TerminalChooser final : public bp::resolve::Chooser {
public:
    std::optional<std::size_t> choose(std::string_view source, std::string_view query,
                                      const std::vector<bp::resolve::Candidate>& candidates) override {
        std::cerr << source << ": no exact match for " << query << "; it lists " << candidates.size() << " part"
                  << (candidates.size() == 1 ? "" : "s") << ":\n";
        for (std::size_t k = 0; k < candidates.size(); ++k) {
            std::cerr << std::format("  {:>2}) {:<24} {}\n", k + 1, candidates[k].part_number, candidates[k].label);
        }
        if (!interactive_terminal()) {
            std::cerr << "  (not interactive: run again with one of these part numbers)\n";
            return std::nullopt;
        }
        std::cerr << "Which one? [1-" << candidates.size() << ", Enter = skip]: " << std::flush;
        std::string line;
        if (!std::getline(std::cin, line) || line.empty()) return std::nullopt;
        std::size_t choice = 0;
        const auto [end, ec] = std::from_chars(line.data(), line.data() + line.size(), choice);
        if (ec != std::errc{} || end != line.data() + line.size() || choice < 1 || choice > candidates.size()) {
            std::cerr << "'" << line << "' is not in the list; none chosen.\n";
            return std::nullopt;
        }
        return choice - 1;
    }
};

void print_report(const bp::resolve::Resolution& resolution) {
    std::size_t width = 0;
    for (const auto& entry : resolution.report) width = std::max(width, entry.source.size());
    std::cerr << "sources:\n";
    for (const auto& entry : resolution.report) {
        std::string ids;
        for (const auto& id : entry.source_ids) ids += (ids.empty() ? "  [" : ", ") + id;
        if (!ids.empty()) ids += "]";
        std::cerr << std::format("  {:<{}}  {:<8}  {}{}\n", entry.source, width, bp::resolve::to_string(entry.status),
                                 entry.detail, ids);
    }
}

// Every applicable source, merged into one blueprint.
bp::Blueprint build_blueprint(std::string_view query) {
    const bp::resolve::Settings settings{
        .offline = offline_mode(),
        .cache_dir = bp::read_setting("BLUEPRINT_CACHE_DIR").value_or("cache"),
        .mouser_api_key = bp::read_setting("MOUSER_API_KEY"),
        .digikey_client_id = bp::read_setting("DIGIKEY_CLIENT_ID"),
        .digikey_client_secret = bp::read_setting("DIGIKEY_CLIENT_SECRET"),
        .today = today(),
    };
    bp::resolve::Resolver resolver;
    for (auto& source : bp::resolve::make_default_sources(settings)) resolver.add(std::move(source));

    TerminalChooser chooser;
    bp::resolve::Resolution resolution = resolver.resolve(query, chooser);
    print_report(resolution);
    return std::move(resolution.blueprint);
}

int run_svg(std::string_view query) {
    std::cout << bp::render::to_svg(build_blueprint(query));
    return EXIT_SUCCESS;
}

// Writes one SVG per sheet into `dir`; returns their paths (empty on error).
std::vector<std::filesystem::path> write_sheets(const std::filesystem::path& dir, std::string_view query) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        std::cerr << "error: cannot create " << dir.string() << ": " << ec.message() << '\n';
        return {};
    }
    std::vector<std::filesystem::path> paths;
    for (const auto& sheet : bp::render::to_svg_set(build_blueprint(query))) {
        const std::filesystem::path path = dir / (sheet.name + ".svg");
        std::ofstream file(path, std::ios::binary);
        file << sheet.svg;
        if (!file.flush()) {
            std::cerr << "error: cannot write " << path.string() << '\n';
            return {};
        }
        paths.push_back(path);
    }
    return paths;
}

int run_sheets(const std::filesystem::path& dir, std::string_view query) {
    const auto paths = write_sheets(dir, query);
    for (const auto& path : paths) std::cout << path.string() << '\n';
    return paths.empty() ? EXIT_FAILURE : EXIT_SUCCESS;
}

// Sheets as SVG plus a PNG of each, rendered by rsvg-convert (librsvg).
int run_png(const std::filesystem::path& dir, std::string_view query) {
    constexpr std::string_view kWidthPx = "2400";   // A3-ish sheet at about 150 dpi
    const auto paths = write_sheets(dir, query);
    if (paths.empty()) return EXIT_FAILURE;
    for (const auto& svg : paths) {
        std::filesystem::path png = svg;
        png.replace_extension(".png");
        const auto status =
            bp::process::run({"rsvg-convert", "--width", std::string(kWidthPx), "--output", png.string(), svg.string()});
        if (!status) {
            std::cerr << "error: " << status.error().message
                      << " (install librsvg: pacman -S mingw-w64-ucrt-x86_64-librsvg)\n";
            return EXIT_FAILURE;
        }
        if (*status != 0) {
            std::cerr << "error: rsvg-convert failed (exit code " << *status << ") for " << svg.string() << '\n';
            return EXIT_FAILURE;
        }
        std::cout << png.string() << '\n';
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
    if (argc == 4 && std::string_view(argv[1]) == "--png") {
        return run_png(argv[2], argv[3]);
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
