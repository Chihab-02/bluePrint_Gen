#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>

#include "blueprint/config.hpp"
#include "blueprint/net/http.hpp"
#include "blueprint/render/markdown.hpp"
#include "blueprint/sample.hpp"
#include "blueprint/sources/mouser.hpp"
#include "blueprint/version.hpp"

namespace {

void print_usage() {
    std::cerr << "BluePrint-Gen v" << bp::version() << '\n'
              << "usage:\n"
              << "  blueprint <device-or-part-number>   print the built-in sample blueprint\n"
              << "  blueprint --mouser <part-number>    look up a part on Mouser\n";
}

int run_sample(std::string_view query) {
    bp::Blueprint blueprint = bp::make_sample_blueprint();
    if (query != blueprint.query) {
        std::cerr << "note: only the built-in sample (" << blueprint.query
                  << ") is available; showing it instead.\n";
    }
    std::cout << bp::render::to_markdown(blueprint);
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

    const bp::net::HttpClient http;
    const bp::sources::MouserClient mouser(*api_key, http);

    const auto json = mouser.search_part_number(part_number);
    if (!json) {
        std::cerr << "error: " << json.error().message << '\n';
        return EXIT_FAILURE;
    }
    const auto parts = bp::sources::parse_search_response(*json);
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

    if (argc == 3 && std::string_view(argv[1]) == "--mouser") {
        return run_mouser(argv[2]);
    }
    if (argc == 2 && std::string_view(argv[1]).substr(0, 2) != "--") {
        return run_sample(argv[1]);
    }
    print_usage();
    return EXIT_FAILURE;
}
