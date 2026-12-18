#include "blueprint/render/svg.hpp"

#include <algorithm>
#include <charconv>
#include <format>
#include <initializer_list>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "sheet.hpp"

namespace bp::render {

namespace {

using namespace detail;

// Overview sheet layout.
constexpr double kSplitX     = 850.0;   // left column | right column
constexpr double kLeftSplitY = 870.0;   // pinout view | documents
constexpr double kArchitectureTop = 495.0;

// ---------------------------------------------------------------------------
// Data helpers
// ---------------------------------------------------------------------------
struct PackageInfo {
    std::string family;   // "LQFP"
    int pin_count = 0;    // 48
    bool quad = false;    // pins on four sides (QFP, QFN)
    bool dual = false;    // pins on two long sides (DIP, SOIC, SSOP, TSSOP, ...)
};

PackageInfo parse_package(const std::optional<std::string>& package) {
    PackageInfo info;
    if (!package) return info;
    const std::string text = upper(*package);
    const auto digit = text.find_first_of("0123456789");
    if (digit == 0) {
        // Distributor style: "28-PDIP", "56-QFN (7x7)".
        const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), info.pin_count);
        std::size_t k = static_cast<std::size_t>(end - text.data());
        if (ec != std::errc{} || k >= text.size() || text[k] != '-') return PackageInfo{};
        for (++k; k < text.size() && text[k] >= 'A' && text[k] <= 'Z'; ++k) info.family += text[k];
    } else {
        // Library style: "DIP28", "LQFP48".
        info.family = text.substr(0, digit);
        if (digit != std::string::npos) {
            std::from_chars(text.data() + digit, text.data() + text.size(), info.pin_count);
        }
    }
    const auto has = [&](std::string_view part) { return info.family.find(part) != std::string::npos; };
    info.quad = (has("QFP") || has("QFN")) && info.pin_count >= 8 && info.pin_count % 4 == 0;
    info.dual = (has("DIP") || has("SOIC") || has("SOP") || info.family == "SO") && info.pin_count >= 4 &&
                info.pin_count % 2 == 0;
    return info;
}

// First spec whose name equals one of `names` (case-insensitive). Exact names,
// because sources reuse words: DigiKey's "Frequency" is the radio band, not the CPU clock.
const Spec* find_spec_named(const Blueprint& bp, std::initializer_list<std::string_view> names) {
    for (const std::string_view name : names) {
        for (const Spec& spec : bp.specs) {
            if (upper(spec.name) == upper(name)) return &spec;
        }
    }
    return nullptr;
}

// Identification rows (from distributors), not technical specifications.
bool is_descriptive_spec(const Spec& spec) {
    return spec.name == "Description" || spec.name == "Summary" || spec.name == "Category" ||
           spec.name == "Lifecycle" || spec.name == "Product Status";
}

std::string spec_text(const Spec& spec) {
    return spec.unit ? spec.value + ' ' + *spec.unit : spec.value;
}

// Pin name plus its first two functions; the remainder is counted ("+3").
std::string pin_label(const Pin& pin) {
    constexpr std::size_t max_functions = 2;
    std::string label = pin.name;
    std::size_t shown = 0, hidden = 0;
    for (const std::string& function : pin.functions) {
        if (function == pin.name) continue;
        if (shown < max_functions) {
            label += " / " + function;
            ++shown;
        } else {
            ++hidden;
        }
    }
    if (hidden > 0) label += " +" + std::to_string(hidden);
    return label;
}

// ---------------------------------------------------------------------------
// View A: package top view with pin callouts
// ---------------------------------------------------------------------------
void draw_pinout_view(Svg& svg, const Blueprint& bp) {
    const double left = kInner + 22, right = kSplitX - 22;
    const double top = kHeaderBottom + 38, bottom = kLeftSplitY - 18;
    const PackageInfo pkg = parse_package(bp.identity.package);

    std::string title = "TOP VIEW";
    if (bp.identity.package) title += "  ·  " + upper(*bp.identity.package);
    section_title(svg, left, top, right - left, "VIEW A", title);

    if (!pkg.quad && !pkg.dual) {
        svg.rect(left + 120, top + 80, right - left - 240, bottom - top - 160, "box-dash");
        svg.text((left + right) / 2, (top + bottom) / 2, "PACKAGE DRAWING NOT AVAILABLE",
                 "t-body", "middle");
        const bool has_pads = std::any_of(bp.pinout.begin(), bp.pinout.end(),
                                          [](const Pin& p) { return p.pad.has_value(); });
        std::string reason = "needs package type + pin count";
        if (bp.pinout.empty() && bp.identity.package) {
            reason = "no pin data for this package: see the datasheet";
        } else if (has_pads) {
            reason = "pins are ball / pad labels (grid package): see the pin table";
        } else if (pkg.pin_count > 0) {
            reason = std::format("no top-view template for {} packages yet", pkg.family);
            if (!bp.pinout.empty()) reason += ": see the pin table";
        }
        svg.text((left + right) / 2, (top + bottom) / 2 + 20, reason, "t-small", "middle");
        return;
    }

    std::map<int, const Pin*> known;
    for (const Pin& pin : bp.pinout) {
        if (pin.number && *pin.number >= 1 && *pin.number <= pkg.pin_count) known[*pin.number] = &pin;
    }

    // Quad packages are square with pins on four sides; dual packages are tall with
    // pins 1..N/2 down the left side and the rest up the right side.
    const int per_side = pkg.pin_count / (pkg.quad ? 4 : 2);
    const double margin = 18.0;
    const double pitch = pkg.quad ? std::min(22.0, 300.0 / per_side)
                                  : std::min(22.0, (bottom - top - 190 - 2 * margin) / per_side);
    const double body_h = per_side * pitch + 2 * margin;
    const double body_w = pkg.quad ? body_h : 150.0;
    const double pin_len = 24.0, pin_w = pitch * 0.42;
    const double cx = 400.0, cy = (top + bottom) / 2 + (pkg.quad ? 8 : -10);
    const double bx = cx - body_w / 2, by = cy - body_h / 2;
    const double label_font = 10.5;

    // Legend.
    const double legend_y = bottom - 48;
    // Pins numbered beyond the package count (e.g. an exposed pad) are not drawn.
    const auto extra = std::count_if(bp.pinout.begin(), bp.pinout.end(),
                                     [&](const Pin& p) { return p.number && *p.number > pkg.pin_count; });
    std::string sourced_text = std::format("{} OF {} PINS SOURCED", known.size(), pkg.pin_count);
    if (extra > 0) sourced_text += std::format("  (+{} EXTRA, E.G. EXPOSED PAD)", extra);
    svg.text(left, legend_y, sourced_text, "t-small t-accent");
    svg.rect(left, legend_y + 10, 16, 6, "pin");
    svg.text(left + 22, legend_y + 16, "I/O", "t-tiny");
    svg.rect(left + 50, legend_y + 10, 16, 6, "pin-power");
    svg.text(left + 72, legend_y + 16, "power", "t-tiny");
    svg.rect(left + 110, legend_y + 10, 16, 6, "pin-control");
    svg.text(left + 132, legend_y + 16, "reset/boot", "t-tiny");
    svg.rect(left + 192, legend_y + 10, 16, 6, "pin-unknown");
    svg.text(left + 214, legend_y + 16, "no data", "t-tiny");
    if (!bp.pinout.empty()) {
        svg.text(left, legend_y + 32, "pin data [" + bp.pinout.front().source_id + "]", "t-tiny");
    }

    // Body.
    svg.rect(bx, by, body_w, body_h, "body", 3);
    svg.circle(bx + 16, by + 16, 5, "dot");
    if (pkg.quad) {
        svg.text(cx, cy - 14, upper(bp.identity.part_number), "t-chip", "middle");
        svg.text(cx, cy + 6, pkg.family + std::to_string(pkg.pin_count), "t-small", "middle");
        svg.text(cx, cy + 22, upper(bp.identity.manufacturer), "t-tiny", "middle");
    } else {
        // Notch at the pin-1 end; marking runs along the body, as printed on the part.
        svg.raw(std::format(R"svg(<path d="M {} {} A 12 12 0 0 0 {} {}" class="line" fill="none"/>)svg", num(cx - 12),
                            num(by), num(cx + 12), num(by)));
        const auto max = chars_fitting(body_h - 2 * margin, 18.0);
        svg.text(cx - 6, cy, fit(upper(bp.identity.part_number), max), "t-chip", "middle", -90);
        svg.text(cx + 16, cy, pkg.family + std::to_string(pkg.pin_count), "t-small", "middle", -90);
        svg.text(cx + 32, cy, fit(upper(bp.identity.manufacturer), chars_fitting(body_h - 2 * margin, 8.5)),
                 "t-tiny", "middle", -90);
    }

    for (int number = 1; number <= pkg.pin_count; ++number) {
        // 0 left, 1 bottom, 2 right, 3 top
        const int side = pkg.quad ? (number - 1) / per_side : (number <= per_side ? 0 : 2);
        const double i = (number - 1) % per_side + 0.5;
        const auto it = known.find(number);
        const bool sourced = it != known.end();
        std::string_view pin_cls = "pin-unknown";
        if (sourced) {
            switch (it->second->kind) {
                case PinKind::Power:   pin_cls = "pin-power"; break;
                case PinKind::Control: pin_cls = "pin-control"; break;
                default:               pin_cls = "pin"; break;
            }
        }
        const std::string num_text = std::to_string(number);

        double px = 0, py = 0;   // pin tip
        switch (side) {
            case 0:  // left, top -> bottom
                py = by + margin + i * pitch;
                px = bx - pin_len;
                svg.rect(px, py - pin_w / 2, pin_len, pin_w, pin_cls);
                svg.text(bx + 6, py + 3, num_text, "t-tiny");
                break;
            case 1:  // bottom, left -> right
                px = bx + margin + i * pitch;
                py = by + body_h + pin_len;
                svg.rect(px - pin_w / 2, by + body_h, pin_w, pin_len, pin_cls);
                svg.text(px, by + body_h - 6, num_text, "t-tiny", "middle");
                break;
            case 2:  // right, bottom -> top
                py = by + body_h - margin - i * pitch;
                px = bx + body_w + pin_len;
                svg.rect(bx + body_w, py - pin_w / 2, pin_len, pin_w, pin_cls);
                svg.text(bx + body_w - 6, py + 3, num_text, "t-tiny", "end");
                break;
            default:  // top, right -> left
                px = bx + body_w - margin - i * pitch;
                py = by - pin_len;
                svg.rect(px - pin_w / 2, by - pin_len, pin_w, pin_len, pin_cls);
                svg.text(px, by + 13, num_text, "t-tiny", "middle");
                break;
        }

        if (!sourced) continue;
        const std::string label = pin_label(*it->second);
        constexpr double lead = 12.0, gap = 4.0;
        switch (side) {
            case 0: {
                svg.line(px, py, px - lead, py, "thin");
                const auto max = chars_fitting(px - lead - gap - left, label_font);
                svg.text(px - lead - gap, py + 4, fit(label, max), "t-small", "end");
                break;
            }
            case 1: {
                svg.line(px, py, px, py + lead, "thin");
                const auto max = chars_fitting(bottom - 40 - (py + lead + gap), label_font);
                svg.text(px + 4, py + lead + gap, fit(label, max), "t-small", "end", -90);
                break;
            }
            case 2: {
                svg.line(px, py, px + lead, py, "thin");
                const auto max = chars_fitting(right - (px + lead + gap), label_font);
                svg.text(px + lead + gap, py + 4, fit(label, max), "t-small");
                break;
            }
            default: {
                svg.line(px, py, px, py - lead, "thin");
                const auto max = chars_fitting(py - lead - gap - (top + 16), label_font);
                svg.text(px + 4, py - lead - gap, fit(label, max), "t-small", "start", -90);
                break;
            }
        }
    }

    // Body dimension: geometry is not in the data model yet, so the value is unknown.
    const double dim_y = bottom - 16;
    // The left extension line is broken around the legend so it does not cross its text.
    const double below_body = by + body_h + (pkg.quad ? pin_len : 0) + 4;
    svg.line(bx, below_body, bx, legend_y - 14, "dash");
    svg.line(bx, dim_y - 6, bx, dim_y + 6, "dash");
    svg.line(bx + body_w, below_body, bx + body_w, dim_y + 6, "dash");
    svg.line(bx, dim_y, bx + body_w, dim_y, "dim",
             R"svg(marker-start="url(#arrow)" marker-end="url(#arrow)")svg");
    if (pkg.quad) {
        svg.text(cx, dim_y - 5, "BODY ?.?? mm  ·  PITCH ?.?? mm", "t-small t-accent", "middle");
    } else {   // narrow body: text beside the dimension line
        svg.text(bx + body_w + 10, dim_y + 4, "BODY ?.?? mm  ·  PITCH ?.?? mm", "t-small t-accent");
    }
}

// ---------------------------------------------------------------------------
// Documents + tooling (lower left)
// ---------------------------------------------------------------------------
void draw_documents(Svg& svg, const Blueprint& bp) {
    const double x = kInner + 22, w = kSplitX - kInner - 44;
    double y = kLeftSplitY + 30;
    section_title(svg, x, y, w, "REF", "DOCUMENTS & TOOLING");
    y += 26;

    for (const Document& doc : bp.documents) {
        svg.text(x, y, upper(std::string(to_string(doc.kind))), "t-small t-accent");
        svg.text(x + 150, y, fit(doc.title, 50), "t-small");
        svg.text(x + w, y, doc.verified ? "VERIFIED" : "UNVERIFIED", doc.verified ? "t-small" : "t-small t-warn", "end");
        svg.text(x + 150, y + 11, host_of(doc.url), "t-tiny");
        y += 26;
    }
    if (bp.documents.empty()) {
        svg.text(x, y, "no documents found", "t-small t-warn");
        y += 26;
    }

    y += 4;
    auto tool_row = [&](std::string_view label, const std::vector<std::string>& items) {
        if (items.empty()) return;
        std::string joined;
        for (const std::string& item : items) {
            if (!joined.empty()) joined += "  ·  ";
            joined += item;
        }
        svg.text(x, y, std::string(label), "t-small t-accent");
        svg.text(x + 150, y, fit(joined, 82), "t-small");
        y += 16;
    };
    tool_row("IDE", bp.tooling.ide);
    tool_row("SDK", bp.tooling.sdk);
    tool_row("DEBUG", bp.tooling.debug);
    tool_row("PROGRAMMERS", bp.tooling.programmers);
}

// ---------------------------------------------------------------------------
// Key specifications (upper right)
// ---------------------------------------------------------------------------
void draw_specs(Svg& svg, const Blueprint& bp) {
    const double x = kSplitX + 30, w = kSheetW - kInner - 22 - x;
    double y = kHeaderBottom + 38;
    section_title(svg, x, y, w, "TABLE 1", "KEY SPECIFICATIONS");
    y += 28;

    struct Row { std::string name, value, source; };
    std::vector<Row> rows;
    std::vector<Row> trailing;   // descriptive rows go after the electrical ones
    for (const Spec& spec : bp.specs) {
        (is_descriptive_spec(spec) ? trailing : rows).push_back({spec.name, spec_text(spec), spec.source_id});
    }
    const PowerInfo& power = bp.power;
    if (power.vdd_min_mv || power.vdd_max_mv) {
        const std::string lo = power.vdd_min_mv ? mv_text(*power.vdd_min_mv) : "?";
        const std::string hi = power.vdd_max_mv ? mv_text(*power.vdd_max_mv) : "?";
        rows.push_back({"Supply VDD", lo + " - " + hi + " V", power.source_id});
    }
    if (power.idd_max_ua) {
        rows.push_back({"Supply current max", std::format("{:.1f} mA", *power.idd_max_ua / 1000.0), power.source_id});
    }
    if (bp.identity.temp_range) rows.push_back({"Temperature (part grade)", *bp.identity.temp_range, ""});
    rows.insert(rows.end(), trailing.begin(), trailing.end());

    constexpr double row_h = 22, font = 12.5;
    const double last_baseline = kArchitectureTop - 28;
    const auto capacity = static_cast<std::size_t>((last_baseline - y) / row_h) + 1;
    const std::size_t shown = rows.size() <= capacity ? rows.size() : capacity - 1;

    for (std::size_t k = 0; k < shown; ++k) {
        const Row& r = rows[k];
        const std::string name = upper(r.name);
        svg.text(x, y, name, "t-body");
        const double name_end = x + (static_cast<double>(name.size()) + 1) * font * kGlyph;
        const std::string value = fit(r.value, chars_fitting(x + w - 60 - name_end - 16, font));
        const double value_start = x + w - 60 - (static_cast<double>(value.size()) + 1) * font * kGlyph;
        if (value_start > name_end) svg.line(name_end, y - 3, value_start, y - 3, "dash");
        svg.text(x + w - 60, y, value, "t-body", "end");
        svg.text(x + w, y, r.source.empty() ? "[--]" : "[" + r.source + "]", "t-small t-accent", "end");
        y += row_h;
    }
    if (shown < rows.size()) {
        svg.text(x, y, std::format("+{} MORE ROWS IN THE MARKDOWN REPORT", rows.size() - shown), "t-small t-warn");
    }
}

// ---------------------------------------------------------------------------
// View B: simplified architecture derived from specs and interfaces
// ---------------------------------------------------------------------------
void draw_architecture(Svg& svg, const Blueprint& bp) {
    const double x = kSplitX + 30, w = kSheetW - kInner - 22 - x;
    const double top = kArchitectureTop;
    section_title(svg, x, top, w, "VIEW B", "ARCHITECTURE (SIMPLIFIED)");

    const double box_y = top + 26, box_h = 62, bus_y = top + 128;
    svg.line(x, bus_y, x + w, bus_y, "bus");
    svg.text(x + w, bus_y - 7, "SYSTEM BUS", "t-tiny", "end");

    auto block = [&](double bx, double bw, std::string_view title, std::string_view detail, bool sourced) {
        svg.rect(bx, box_y, bw, box_h, sourced ? "box" : "box-dash", 2);
        svg.text(bx + bw / 2, box_y + 26, std::string(title), "t-body", "middle");
        svg.text(bx + bw / 2, box_y + 44, std::string(detail), "t-small t-accent", "middle");
        svg.line(bx + bw / 2, box_y + box_h, bx + bw / 2, bus_y, "line");
    };

    const Spec* core = find_spec_named(bp, {"Core", "Core Processor"});
    const Spec* freq = find_spec_named(bp, {"Max CPU frequency", "Speed"});
    const Spec* flash = find_spec_named(bp, {"Flash", "Program Memory Size"});
    const Spec* sram = find_spec_named(bp, {"SRAM", "RAM Size"});
    block(x, 230, core ? upper(core->value) : "CPU ?", freq ? spec_text(*freq) : "clock ?", core != nullptr);
    block(x + 250, 150, "FLASH", flash ? spec_text(*flash) : "?", flash != nullptr);
    block(x + 420, 150, "SRAM", sram ? spec_text(*sram) : "?", sram != nullptr);

    // Peripherals hang below the bus (at most 8 boxes; the rest are summarised).
    constexpr std::size_t max_boxes = 8;
    std::vector<std::string> shown = bp.interfaces;
    if (shown.size() > max_boxes) {
        const std::size_t hidden = shown.size() - (max_boxes - 1);
        shown.resize(max_boxes - 1);
        shown.push_back(std::format("+{} more", hidden));
    }
    const auto count = shown.size();
    if (count == 0) return;
    const double gap = 10, py = bus_y + 26, ph = 52;
    const double pw = (w - gap * static_cast<double>(count - 1)) / static_cast<double>(count);
    for (std::size_t k = 0; k < count; ++k) {
        const double px = x + static_cast<double>(k) * (pw + gap);
        svg.line(px + pw / 2, bus_y, px + pw / 2, py, "line");
        svg.rect(px, py, pw, ph, "box", 2);
        const auto lines = wrap(upper(shown[k]), chars_fitting(pw - 8, 10.5));
        const double first = py + ph / 2 + 4 - 6.5 * static_cast<double>(std::min<std::size_t>(lines.size(), 2) - 1);
        for (std::size_t l = 0; l < lines.size() && l < 2; ++l) {
            svg.text(px + pw / 2, first + 13 * static_cast<double>(l), lines[l], "t-small", "middle");
        }
    }
    svg.text(x, py + ph + 18, "derived from specs + interfaces; not the datasheet block diagram", "t-tiny");
}

// ---------------------------------------------------------------------------
// Notes (gotchas)
// ---------------------------------------------------------------------------
void draw_notes(Svg& svg, const Blueprint& bp) {
    const double x = kSplitX + 30, w = kSheetW - kInner - 22 - x;
    double y = 760;
    section_title(svg, x, y, w, "NOTES", "READ BEFORE DESIGN-IN");
    y += 26;

    const auto width = chars_fitting(w - 30, 12.5);
    int index = 1;
    for (const Gotcha& gotcha : bp.gotchas) {
        const auto lines = wrap(upper(gotcha.text) + "  [" + gotcha.source_id + "]", width);
        if (y + 16.0 * static_cast<double>(lines.size()) > kFooterTop - 8) {
            svg.text(x, y, "... more notes in the report", "t-small t-warn");
            break;
        }
        svg.text(x, y, std::to_string(index++) + ".", "t-body t-accent");
        for (const std::string& text : lines) {
            svg.text(x + 30, y, text, "t-body");
            y += 16;
        }
        y += 6;
    }
    if (bp.gotchas.empty()) svg.text(x, y, "no notes", "t-small");
}

// ---------------------------------------------------------------------------
// Data coverage meter + title block (lower right)
// ---------------------------------------------------------------------------
void draw_coverage(Svg& svg, const Blueprint& bp) {
    const double x = kSplitX + 30, w = 300;
    double y = kFooterTop + 30;

    const Identity& id = bp.identity;
    const int id_fields = !id.manufacturer.empty() + !id.family.empty() + !id.part_number.empty() +
                          (id.type != DeviceType::Unknown) + id.flash.has_value() +
                          id.package.has_value() + id.temp_range.has_value();
    const PackageInfo pkg = parse_package(id.package);
    std::size_t verified = 0;
    for (const Document& doc : bp.documents) verified += doc.verified ? 1 : 0;

    const auto spec_count = static_cast<std::size_t>(
        std::count_if(bp.specs.begin(), bp.specs.end(), [](const Spec& s) { return !is_descriptive_spec(s); }));

    struct Row { std::string_view name; double ratio; std::string value; };
    const double pins = pkg.pin_count > 0 ? std::min(1.0, static_cast<double>(bp.pinout.size()) / pkg.pin_count) : 0.0;
    // Pins beyond the package count (exposed pad) are shown as "+N", not as "57/56".
    std::string pinout_value = std::format("{}/{}", bp.pinout.size(), pkg.pin_count);
    if (pkg.pin_count > 0 && bp.pinout.size() > static_cast<std::size_t>(pkg.pin_count)) {
        pinout_value = std::format("{}/{} +{}", pkg.pin_count, pkg.pin_count,
                                   bp.pinout.size() - static_cast<std::size_t>(pkg.pin_count));
    }
    const double docs = bp.documents.empty() ? 0.0 : static_cast<double>(verified) / static_cast<double>(bp.documents.size());
    const std::vector<Row> rows = {
        {"IDENTITY",          id_fields / 7.0, std::format("{}/7", id_fields)},
        {"KEY SPECS",         std::min(1.0, static_cast<double>(spec_count) / 8.0),
                              spec_count > 8 ? std::format("8/8 +{}", spec_count - 8) : std::format("{}/8", spec_count)},
        {"PINOUT",            pins, pinout_value},
        {"PACKAGE GEOMETRY",  0.0, "none"},
        {"DOCS VERIFIED",     docs, std::format("{}/{}", verified, bp.documents.size())},
        {"REFERENCE CIRCUIT", 0.0, "none"},
    };

    double total = 0;
    for (const Row& row : rows) total += row.ratio;
    section_title(svg, x, y, w, "DATA", std::format("COVERAGE  {:.0f}%", 100.0 * total / static_cast<double>(rows.size())));
    y += 22;

    for (const Row& row : rows) {
        svg.text(x, y, std::string(row.name), "t-small");
        svg.rect(x + 128, y - 8, 120, 8, "bar-bg");
        if (row.ratio > 0) svg.rect(x + 128, y - 8, 120 * row.ratio, 8, row.ratio < 0.5 ? "bar-low" : "bar");
        svg.text(x + w, y, row.value, row.ratio < 0.5 ? "t-small t-warn" : "t-small", "end");
        y += 15;
    }
}

void draw_overview_regions(Svg& svg) {
    svg.line(kSplitX, kHeaderBottom + 4, kSplitX, kSheetH - kInner, "line");
    svg.line(kInner, kLeftSplitY, kSplitX, kLeftSplitY, "line");
    svg.line(kSplitX, kFooterTop, kSheetW - kInner, kFooterTop, "line");
}

}  // namespace

namespace detail {

std::string overview_sheet(const Blueprint& blueprint, SheetNumber sheet) {
    Svg svg;
    draw_frame(svg, blueprint, "DEVICE SHEET");
    draw_overview_regions(svg);
    draw_pinout_view(svg, blueprint);
    draw_documents(svg, blueprint);
    draw_specs(svg, blueprint);
    draw_architecture(svg, blueprint);
    draw_notes(svg, blueprint);
    draw_coverage(svg, blueprint);
    draw_title_block(svg, blueprint, sheet);
    return svg.finish();
}

}  // namespace detail

std::string to_svg(const Blueprint& blueprint) {
    return detail::overview_sheet(blueprint, {});
}

std::vector<Sheet> to_svg_set(const Blueprint& blueprint) {
    struct Planned {
        std::string_view kind;
        detail::PageRenderer render;
    };
    std::vector<Planned> plan;
    plan.push_back({"overview", [&blueprint](detail::SheetNumber n) { return detail::overview_sheet(blueprint, n); }});
    for (auto& page : detail::pin_table_pages(blueprint)) plan.push_back({"pin-table", std::move(page)});
    for (auto& page : detail::peripheral_map_pages(blueprint)) plan.push_back({"peripheral-map", std::move(page)});

    std::vector<Sheet> sheets;
    const int total = static_cast<int>(plan.size());
    for (int k = 0; k < total; ++k) {
        const auto& item = plan[static_cast<std::size_t>(k)];
        sheets.push_back(Sheet{.name = std::format("{:02}-{}", k + 1, item.kind),
                               .svg = item.render({.index = k + 1, .total = total})});
    }
    return sheets;
}

}  // namespace bp::render
