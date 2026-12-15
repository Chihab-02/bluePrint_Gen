#include <cstdlib>
#include <iostream>
#include <string_view>

#include "blueprint/render/markdown.hpp"
#include "blueprint/sample.hpp"
#include "blueprint/version.hpp"

int main(int argc, char* argv[]) {
    if (argc < 2) {
        std::cerr << "BluePrint-Gen v" << bp::version() << '\n'
                  << "usage: blueprint <device-or-part-number>\n";
        return EXIT_FAILURE;
    }

    const std::string_view query = argv[1];

    bp::Blueprint blueprint = bp::make_sample_blueprint();
    if (query != blueprint.query) {
        // Diagnostics on stderr so stdout stays a clean report.
        std::cerr << "note: only the built-in sample (" << blueprint.query
                  << ") is available; showing it instead.\n";
    }

    std::cout << bp::render::to_markdown(blueprint);
    return EXIT_SUCCESS;
}
