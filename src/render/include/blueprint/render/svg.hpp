#pragma once

#include <string>
#include <vector>

#include "blueprint/model.hpp"

namespace bp::render {

// Renders a Blueprint as a single A3-landscape engineering sheet (SVG).
// Elements without source data are drawn dashed.
std::string to_svg(const Blueprint& blueprint);

struct Sheet {
    std::string name;   // file stem, ordered: "01-overview", "02-pin-table", ...
    std::string svg;
};

// The full drawing set: overview, pin table, peripheral pin map. Long tables
// continue on extra sheets; every sheet carries "SHEET n/N" in its title block.
std::vector<Sheet> to_svg_set(const Blueprint& blueprint);

}  // namespace bp::render
