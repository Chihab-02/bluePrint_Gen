// Sheet: pin table. Every pin with its number, type and all alternate
// functions, in two panels per page, paginated as needed.
#include <algorithm>
#include <memory>

#include "blueprint/render/peripheral_map.hpp"
#include "sheet.hpp"

namespace bp::render::detail {

namespace {

constexpr double kFont      = 10.5;
constexpr double kLineH     = 14.0;
constexpr double kRowPad    = 5.0;
constexpr double kPanelGap  = 40.0;
constexpr double kPanelW    = (kContentRight - kContentLeft - kPanelGap) / 2;
constexpr double kTableTop  = kContentTop + 40;   // first row, below the column headers

// Column offsets inside a panel.
constexpr double kColNumber = 30;    // right-aligned
constexpr double kColMarker = 40;
constexpr double kColType   = 60;
constexpr double kColName   = 104;
constexpr double kColFuncs  = 232;

struct Row {
    const Pin* pin = nullptr;
    std::size_t index = 0;               // position in the whole table, for striping
    std::vector<std::string> functions;  // wrapped lines
    double height = 0;
};

struct Page {
    std::vector<Row> panels[2];
};

std::string alternate_functions(const Pin& pin) {
    std::string text;
    for (const std::string& function : pin.functions) {
        if (function == pin.name) continue;
        if (!text.empty()) text += ", ";
        text += function;
    }
    return text.empty() ? "-" : text;
}

// Ball / pad labels in grid order: row letters by length then alphabet
// (A..Y, then AA, AB, ...), then the column number ("A8" < "A10" < "B1" < "AA2").
bool pad_less(std::string_view a, std::string_view b) {
    const auto letters = [](std::string_view s) { return s.substr(0, s.find_first_of("0123456789")); };
    const std::string_view la = letters(a), lb = letters(b);
    if (la.size() != lb.size()) return la.size() < lb.size();
    if (la != lb) return la < lb;
    return natural_less(a, b);
}

std::vector<const Pin*> ordered_pins(const Blueprint& bp) {
    std::vector<const Pin*> pins;
    for (const Pin& pin : bp.pinout) pins.push_back(&pin);
    std::stable_sort(pins.begin(), pins.end(), [](const Pin* a, const Pin* b) {
        if (a->number.has_value() != b->number.has_value()) return a->number.has_value();
        if (a->number && b->number) return *a->number < *b->number;
        if (a->pad.has_value() != b->pad.has_value()) return a->pad.has_value();
        if (a->pad && b->pad) return pad_less(*a->pad, *b->pad);
        return natural_less(a->name, b->name);
    });
    return pins;
}

std::vector<Page> paginate(const Blueprint& bp) {
    const std::size_t width = chars_fitting(kPanelW - kColFuncs, kFont);
    const double max_height = kContentBottom - kTableTop;
    const auto max_lines = static_cast<std::size_t>((max_height - kRowPad) / kLineH);

    std::vector<Row> rows;
    std::size_t index = 0;
    for (const Pin* pin : ordered_pins(bp)) {
        Row row{.pin = pin, .index = index++, .functions = wrap(alternate_functions(*pin), width), .height = 0};
        if (row.functions.size() > max_lines) {
            row.functions.resize(max_lines);
            row.functions.back() = fit(row.functions.back() + " ...", width);
        }
        row.height = static_cast<double>(row.functions.size()) * kLineH + kRowPad;
        rows.push_back(std::move(row));
    }

    // Fill panels in order. Once the remaining rows fit on one page, split
    // them evenly between its two panels instead of filling the left first.
    std::vector<Page> pages;
    std::size_t next = 0;
    while (next < rows.size() || pages.empty()) {
        Page& page = pages.emplace_back();
        double remaining = 0;
        for (std::size_t k = next; k < rows.size(); ++k) remaining += rows[k].height;
        for (int panel = 0; panel < 2 && next < rows.size(); ++panel) {
            const double limit = panel == 0 && remaining <= 2 * max_height
                                     ? std::max(remaining / 2, rows[next].height)
                                     : max_height;
            double used = 0;
            while (next < rows.size() && used + rows[next].height <= limit + 0.01) {
                used += rows[next].height;
                page.panels[panel].push_back(rows[next++]);
            }
        }
        if (pages.size() > rows.size() + 1) break;   // safety net; every page takes at least one row
    }
    return pages;
}

void draw_panel(Svg& svg, double x, const std::vector<Row>& rows) {
    const double header_y = kContentTop + 28;
    svg.text(x + kColNumber, header_y, "PIN", "t-small t-accent", "end");
    svg.text(x + kColMarker, header_y, "TYPE", "t-small t-accent");
    svg.text(x + kColName, header_y, "NAME", "t-small t-accent");
    svg.text(x + kColFuncs, header_y, "ALTERNATE FUNCTIONS", "t-small t-accent");
    svg.line(x, header_y + 6, x + kPanelW, header_y + 6, "thin");

    const std::size_t name_chars = chars_fitting(kColFuncs - kColName - 8, kFont);
    double y = kTableTop;
    for (const Row& row : rows) {
        if (row.index % 2 == 1) svg.rect(x, y, kPanelW, row.height, "row-alt");
        const double base = y + 11;
        const Pin& pin = *row.pin;
        svg.text(x + kColNumber, base, pin.number ? std::to_string(*pin.number) : pin.pad.value_or("-"), "t-small", "end");
        svg.rect(x + kColMarker, base - 7, 14, 6, pin_class(pin.kind));
        svg.text(x + kColType, base, std::string(pin_kind_label(pin.kind)), "t-tiny");
        svg.text(x + kColName, base, fit(pin.name, name_chars), "t-small t-bold");
        for (std::size_t l = 0; l < row.functions.size(); ++l) {
            svg.text(x + kColFuncs, base + kLineH * static_cast<double>(l), row.functions[l], "t-small");
        }
        y += row.height;
    }
}

std::string draw_page(const Blueprint& bp, const Page& page, std::size_t part, std::size_t parts,
                      SheetNumber sheet) {
    Svg svg;
    draw_frame(svg, bp, "PIN TABLE");

    std::string title = "PIN TABLE  ·  ALL FUNCTIONS";
    if (parts > 1) title += std::format("  ·  PART {}/{}", part, parts);
    section_title(svg, kContentLeft, kContentTop, kContentRight - kContentLeft, "TABLE 2", title);

    if (bp.pinout.empty()) {
        const double cx = (kContentLeft + kContentRight) / 2, cy = (kContentTop + kContentBottom) / 2;
        svg.rect(kContentLeft + 200, kContentTop + 80, kContentRight - kContentLeft - 400,
                 kContentBottom - kContentTop - 160, "box-dash");
        svg.text(cx, cy, "NO PIN DATA", "t-body", "middle");
        svg.text(cx, cy + 20, "needs a structured pin source for this part", "t-small", "middle");
    } else {
        draw_panel(svg, kContentLeft, page.panels[0]);
        if (!page.panels[1].empty()) {
            const double divider = kContentLeft + kPanelW + kPanelGap / 2;
            svg.line(divider, kContentTop + 16, divider, kContentBottom, "thin");
            draw_panel(svg, kContentLeft + kPanelW + kPanelGap, page.panels[1]);
        }
    }

    // Footer: notes on the left, pin-type counts to their right.
    const std::string source = bp.pinout.empty() ? "[--]" : source_label(bp, bp.pinout.front().source_id);
    const double y = draw_table_footer(svg, bp, sheet, "LEGEND & NOTES", {
        std::format("{} pins  ·  pin data {}", bp.pinout.size(), source),
        "Pin numbers match the package top view on sheet 1 (view A).",
        "NAME is the pin's reset function; alternate functions follow.",
        "Remapped duplicates of the same pad are listed once.",
        "AF numbers and remap rules: see the datasheet AF table and the reference manual.",
    });

    struct Kind { PinKind kind; std::string_view label; };
    constexpr Kind kinds[] = {{PinKind::Io, "I/O"}, {PinKind::Power, "power"},
                              {PinKind::Control, "reset / boot"}, {PinKind::Other, "other"}};
    const double kx = kContentLeft + 720;
    double ky = y;
    for (const Kind& k : kinds) {
        const auto count = std::count_if(bp.pinout.begin(), bp.pinout.end(),
                                         [&](const Pin& p) { return p.kind == k.kind; });
        svg.rect(kx, ky - 7, 14, 6, pin_class(k.kind));
        svg.text(kx + 22, ky, std::string(k.label), "t-small");
        svg.text(kx + 200, ky, std::to_string(count), "t-small t-accent", "end");
        ky += 15;
    }
    return svg.finish();
}

}  // namespace

std::vector<PageRenderer> pin_table_pages(const Blueprint& bp) {
    auto pages = std::make_shared<const std::vector<Page>>(paginate(bp));
    std::vector<PageRenderer> renderers;
    for (std::size_t k = 0; k < pages->size(); ++k) {
        renderers.emplace_back([&bp, pages, k](SheetNumber sheet) {
            return draw_page(bp, (*pages)[k], k + 1, pages->size(), sheet);
        });
    }
    return renderers;
}

}  // namespace bp::render::detail
