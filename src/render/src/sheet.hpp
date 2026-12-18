// Shared drawing primitives and sheet furniture for all blueprint sheets.
#pragma once

#include <cstdint>
#include <format>
#include <functional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "blueprint/model.hpp"

namespace bp::render::detail {

// ---------------------------------------------------------------------------
// Sheet geometry: A3 landscape at 4 px/mm.
// ---------------------------------------------------------------------------
constexpr double kSheetW = 1680.0;
constexpr double kSheetH = 1188.0;
constexpr double kOuter  = 40.0;   // outer border inset
constexpr double kInner  = 70.0;   // inner border inset (zone band in between)

constexpr double kHeaderBottom = 172.0;
constexpr double kFooterTop    = 975.0;   // content | legend + title block

// Content area shared by the table sheets.
constexpr double kContentLeft  = kInner + 22;
constexpr double kContentRight = kSheetW - kInner - 22;
constexpr double kContentTop   = kHeaderBottom + 38;
constexpr double kContentBottom = kFooterTop - 14;

// Title block (lower right on every sheet).
constexpr double kTitleBlockX = 1190.0;

// Approximate glyph advance of the monospace font, as a fraction of font size.
constexpr double kGlyph = 0.6;

// ---------------------------------------------------------------------------
// Text helpers
// ---------------------------------------------------------------------------
std::string num(double v);
std::string xml_escape(std::string_view text);
std::string upper(std::string_view text);
std::size_t chars_fitting(double width_px, double font_px);
std::string fit(std::string text, std::size_t max_chars);          // adds "..." when cut
std::vector<std::string> wrap(std::string_view text, std::size_t width);
std::string host_of(std::string_view url);
std::string provider_of(std::string_view url);   // "DigiKey", "KiCad Libraries, CC-BY-SA 4.0", ...
std::string mv_text(std::int32_t mv);

// ---------------------------------------------------------------------------
// Minimal SVG writer
// ---------------------------------------------------------------------------
class Svg {
public:
    Svg();

    void rect(double x, double y, double w, double h, std::string_view cls, double rx = 0.0);
    void line(double x1, double y1, double x2, double y2, std::string_view cls,
              std::string_view extra = {});
    void circle(double cx, double cy, double r, std::string_view cls);
    void text(double x, double y, std::string_view content, std::string_view cls,
              std::string_view anchor = "start", double rotate_deg = 0.0);
    void raw(std::string_view markup);
    std::string finish();

private:
    std::ostringstream out_;
};

// ---------------------------------------------------------------------------
// Sheet furniture
// ---------------------------------------------------------------------------
struct SheetNumber {
    int index = 1;
    int total = 1;
};

// Paper, grid, zone border, header and stamp: everything above the content.
void draw_frame(Svg& svg, const Blueprint& bp, std::string_view kicker);

void section_title(Svg& svg, double x, double y, double width, std::string_view tag,
                   std::string_view title);

// Title block in the lower-right corner.
void draw_title_block(Svg& svg, const Blueprint& bp, SheetNumber sheet);

// CSS class for a pin marker of the given kind.
std::string_view pin_class(PinKind kind, bool sourced = true);

// Short label for a pin kind ("I/O", "PWR", ...).
std::string_view pin_kind_label(PinKind kind);

// ---------------------------------------------------------------------------
// Sheets
// ---------------------------------------------------------------------------
// Renders one page once the final sheet number is known. Paged sheets compute
// their layout up front so the total page count is available to every page.
using PageRenderer = std::function<std::string(SheetNumber)>;

std::string overview_sheet(const Blueprint& bp, SheetNumber sheet);
std::vector<PageRenderer> pin_table_pages(const Blueprint& bp);
std::vector<PageRenderer> peripheral_map_pages(const Blueprint& bp);

// Footer shared by the table sheets: separator, section title, notes and the
// title block. Returns the y coordinate below the section title.
double draw_table_footer(Svg& svg, const Blueprint& bp, SheetNumber sheet, std::string_view title,
                         const std::vector<std::string>& notes);

// "[s4] host.example" for the source of the given id, or "[--]".
std::string source_label(const Blueprint& bp, std::string_view source_id);

}  // namespace bp::render::detail
