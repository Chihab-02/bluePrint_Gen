#pragma once

#include <string>

#include "blueprint/model.hpp"

namespace bp::render {

// Renders a Blueprint as a single A3-landscape engineering sheet (SVG).
// Elements without source data are drawn dashed.
std::string to_svg(const Blueprint& blueprint);

}  // namespace bp::render
