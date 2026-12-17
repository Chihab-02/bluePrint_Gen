#include "blueprint/render/svg.hpp"

#include <algorithm>
#include <charconv>
#include <format>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "blueprint/version.hpp"

namespace bp::render {

namespace {

// ---------------------------------------------------------------------------
// Sheet geometry: A3 landscape at 4 px/mm.
// ---------------------------------------------------------------------------
constexpr double kSheetW = 1680.0;
constexpr double kSheetH = 1188.0;
constexpr double kOuter  = 40.0;   // outer border inset
constexpr double kInner  = 70.0;   // inner border inset (zone band in between)

constexpr double kHeaderBottom = 172.0;
constexpr double kSplitX       = 850.0;   // left column | right column
constexpr double kLeftSplitY   = 870.0;   // pinout view | documents
constexpr double kRightSplitY  = 975.0;   // notes | coverage + title block

// Approximate glyph advance of the monospace font, as a fraction of font size.
constexpr double kGlyph = 0.6;

constexpr std::string_view kStyle = R"(
  text { font-family: Consolas, 'DejaVu Sans Mono', 'Courier New', monospace; fill: #eaf3ff; }
  .grid-minor { stroke: #ffffff; stroke-opacity: .055; stroke-width: 1; }
  .grid-major { stroke: #ffffff; stroke-opacity: .12;  stroke-width: 1; }
  .frame-outer { fill: none; stroke: #eaf3ff; stroke-width: 3; }
  .frame-inner { fill: none; stroke: #eaf3ff; stroke-width: 1.2; }
  .line  { fill: none; stroke: #eaf3ff; stroke-width: 1.4; }
  .thin  { fill: none; stroke: #eaf3ff; stroke-width: .8; stroke-opacity: .7; }
  .bus   { fill: none; stroke: #eaf3ff; stroke-width: 3.2; }
  .dash  { fill: none; stroke: #eaf3ff; stroke-width: 1; stroke-dasharray: 6 4; stroke-opacity: .5; }
  .dim   { fill: none; stroke: #8fd3ff; stroke-width: 1; stroke-dasharray: 6 4; }
  .body  { fill: #0f3468; fill-opacity: .7; stroke: #eaf3ff; stroke-width: 2; }
  .pin   { fill: #eaf3ff; fill-opacity: .92; stroke: #eaf3ff; stroke-width: .8; }
  .pin-power { fill: #8fd3ff; fill-opacity: .55; stroke: #8fd3ff; stroke-width: .8; }
  .pin-control { fill: #ffcf70; fill-opacity: .9; stroke: #ffcf70; stroke-width: .8; }
  .pin-unknown { fill: none; stroke: #eaf3ff; stroke-width: .8; stroke-dasharray: 3 2; stroke-opacity: .45; }
  .box   { fill: #ffffff; fill-opacity: .035; stroke: #eaf3ff; stroke-width: 1.2; }
  .box-dash { fill: none; stroke: #eaf3ff; stroke-width: 1; stroke-dasharray: 6 4; stroke-opacity: .45; }
  .dot   { fill: #eaf3ff; }
  .bar-bg  { fill: #ffffff; fill-opacity: .08; }
  .bar     { fill: #8fd3ff; fill-opacity: .9; }
  .bar-low { fill: #ffcf70; fill-opacity: .9; }
  .stamp   { fill: none; stroke: #ffcf70; stroke-width: 3; }
  .t-hero  { font-size: 46px; letter-spacing: 6px; font-weight: bold; }
  .t-kicker{ font-size: 12px; letter-spacing: 6px; fill: #8fd3ff; }
  .t-sub   { font-size: 14px; letter-spacing: 3px; fill-opacity: .85; }
  .t-h     { font-size: 14px; letter-spacing: 3px; font-weight: bold; }
  .t-body  { font-size: 12.5px; }
  .t-small { font-size: 10.5px; fill-opacity: .9; }
  .t-tiny  { font-size: 8.5px; fill-opacity: .6; }
  .t-zone  { font-size: 13px; fill-opacity: .75; }
  .t-chip  { font-size: 15px; font-weight: bold; letter-spacing: 2px; }
  .t-accent{ fill: #8fd3ff; }
  .t-warn  { fill: #ffcf70; }
  .t-stamp { fill: #ffcf70; font-size: 21px; letter-spacing: 5px; font-weight: bold; }
  .t-stamp-small { fill: #ffcf70; font-size: 11px; letter-spacing: 3px; }
)";

// ---------------------------------------------------------------------------
// Text helpers
// ---------------------------------------------------------------------------
std::string num(double v) { return std::format("{:.1f}", v); }

std::string xml_escape(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        switch (c) {
            case '&':  out += "&amp;";  break;
            case '<':  out += "&lt;";   break;
            case '>':  out += "&gt;";   break;
            case '"':  out += "&quot;"; break;
            default:   out += c;
        }
    }
    return out;
}

std::string upper(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }
    return out;
}

std::size_t chars_fitting(double width_px, double font_px) {
    if (width_px <= 0.0) return 0;
    return static_cast<std::size_t>(width_px / (font_px * kGlyph));
}

// Shortens to max_chars bytes, never splitting a UTF-8 sequence.
std::string fit(std::string text, std::size_t max_chars) {
    if (text.size() <= max_chars || max_chars < 4) return text;
    std::size_t cut = max_chars - 3;
    while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) --cut;
    text.resize(cut);
    return text + "...";
}

// Greedy word wrap for monospace text.
std::vector<std::string> wrap(std::string_view text, std::size_t width) {
    std::vector<std::string> lines;
    std::string current;
    std::size_t start = 0;
    while (start <= text.size()) {
        std::size_t end = text.find(' ', start);
        if (end == std::string_view::npos) end = text.size();
        const std::string_view word = text.substr(start, end - start);
        if (!word.empty()) {
            if (!current.empty() && current.size() + 1 + word.size() > width) {
                lines.push_back(current);
                current.clear();
            }
            if (!current.empty()) current += ' ';
            current += word;
        }
        start = end + 1;
    }
    if (!current.empty()) lines.push_back(current);
    return lines;
}

std::string host_of(std::string_view url) {
    const auto scheme = url.find("://");
    std::string_view rest = scheme == std::string_view::npos ? url : url.substr(scheme + 3);
    return std::string(rest.substr(0, rest.find('/')));
}

// ---------------------------------------------------------------------------
// Minimal SVG writer
// ---------------------------------------------------------------------------
class Svg {
public:
    Svg() {
        out_ << R"(<?xml version="1.0" encoding="UTF-8"?>)" << '\n'
             << R"(<svg xmlns="http://www.w3.org/2000/svg" width=")" << num(kSheetW)
             << R"(" height=")" << num(kSheetH) << R"(" viewBox="0 0 )" << num(kSheetW) << ' '
             << num(kSheetH) << "\">\n"
             << "<defs>\n"
             << R"(<radialGradient id="paper" cx="50%" cy="45%" r="75%">)"
             << R"(<stop offset="0%" stop-color="#2a63a8"/><stop offset="65%" stop-color="#1b4a87"/>)"
             << R"(<stop offset="100%" stop-color="#0f2f5c"/></radialGradient>)" << '\n'
             << R"(<marker id="arrow" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="7" markerHeight="7" orient="auto-start-reverse">)"
             << R"(<path d="M0,0 L10,5 L0,10 z" fill="#8fd3ff"/></marker>)" << '\n'
             << "<style>" << kStyle << "</style>\n"
             << "</defs>\n";
    }

    void rect(double x, double y, double w, double h, std::string_view cls, double rx = 0.0) {
        out_ << "<rect x=\"" << num(x) << "\" y=\"" << num(y) << "\" width=\"" << num(w)
             << "\" height=\"" << num(h) << '"';
        if (rx > 0.0) out_ << " rx=\"" << num(rx) << '"';
        out_ << " class=\"" << cls << "\"/>\n";
    }

    void line(double x1, double y1, double x2, double y2, std::string_view cls,
              std::string_view extra = {}) {
        out_ << "<line x1=\"" << num(x1) << "\" y1=\"" << num(y1) << "\" x2=\"" << num(x2)
             << "\" y2=\"" << num(y2) << "\" class=\"" << cls << '"';
        if (!extra.empty()) out_ << ' ' << extra;
        out_ << "/>\n";
    }

    void circle(double cx, double cy, double r, std::string_view cls) {
        out_ << "<circle cx=\"" << num(cx) << "\" cy=\"" << num(cy) << "\" r=\"" << num(r)
             << "\" class=\"" << cls << "\"/>\n";
    }

    void text(double x, double y, std::string_view content, std::string_view cls,
              std::string_view anchor = "start", double rotate_deg = 0.0) {
        out_ << "<text x=\"" << num(x) << "\" y=\"" << num(y) << "\" class=\"" << cls << '"';
        if (anchor != "start") out_ << " text-anchor=\"" << anchor << '"';
        if (rotate_deg != 0.0) {
            out_ << " transform=\"rotate(" << num(rotate_deg) << ' ' << num(x) << ' ' << num(y) << ")\"";
        }
        out_ << '>' << xml_escape(content) << "</text>\n";
    }

    void raw(std::string_view markup) { out_ << markup << '\n'; }

    std::string finish() {
        out_ << "</svg>\n";
        return out_.str();
    }

private:
    std::ostringstream out_;
};

// ---------------------------------------------------------------------------
// Data helpers
// ---------------------------------------------------------------------------
struct PackageInfo {
    std::string family;   // "LQFP"
    int pin_count = 0;    // 48
    bool quad = false;    // pins on four sides
};

PackageInfo parse_package(const std::optional<std::string>& package) {
    PackageInfo info;
    if (!package) return info;
    const std::string text = upper(*package);
    const auto digit = text.find_first_of("0123456789");
    info.family = text.substr(0, digit);
    if (digit != std::string::npos) {
        std::from_chars(text.data() + digit, text.data() + text.size(), info.pin_count);
    }
    const bool quad_family = info.family.find("QFP") != std::string::npos ||
                             info.family.find("QFN") != std::string::npos;
    info.quad = quad_family && info.pin_count >= 8 && info.pin_count % 4 == 0;
    return info;
}

const Spec* find_spec(const Blueprint& bp, std::string_view name) {
    for (const Spec& spec : bp.specs) {
        if (upper(spec.name).find(upper(name)) != std::string::npos) return &spec;
    }
    return nullptr;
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

std::string mv_text(std::int32_t mv) { return std::format("{:.2f}", mv / 1000.0); }

// ---------------------------------------------------------------------------
// Sheet furniture: paper, grid, border with zones, header, stamp
// ---------------------------------------------------------------------------
void draw_paper(Svg& svg) {
    svg.raw(R"svg(<rect x="0" y="0" width="100%" height="100%" fill="url(#paper)"/>)svg");
    for (double x = 0; x <= kSheetW; x += 20) {
        svg.line(x, 0, x, kSheetH, static_cast<int>(x) % 100 == 0 ? "grid-major" : "grid-minor");
    }
    for (double y = 0; y <= kSheetH; y += 20) {
        svg.line(0, y, kSheetW, y, static_cast<int>(y) % 100 == 0 ? "grid-major" : "grid-minor");
    }
}

void draw_border(Svg& svg) {
    svg.rect(kOuter, kOuter, kSheetW - 2 * kOuter, kSheetH - 2 * kOuter, "frame-outer");
    svg.rect(kInner, kInner, kSheetW - 2 * kInner, kSheetH - 2 * kInner, "frame-inner");

    const double inner_w = kSheetW - 2 * kInner;
    const double inner_h = kSheetH - 2 * kInner;
    const double band_mid = (kOuter + kInner) / 2;

    constexpr int columns = 8;
    for (int i = 0; i < columns; ++i) {
        const double x0 = kInner + inner_w * i / columns;
        const double xm = x0 + inner_w / columns / 2;
        const std::string label = std::to_string(i + 1);
        svg.text(xm, band_mid + 5, label, "t-zone", "middle");
        svg.text(xm, kSheetH - band_mid + 5, label, "t-zone", "middle");
        if (i > 0) {
            svg.line(x0, kOuter, x0, kInner, "thin");
            svg.line(x0, kSheetH - kInner, x0, kSheetH - kOuter, "thin");
        }
    }

    constexpr std::string_view rows = "ABCDEF";
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const double y0 = kInner + inner_h * static_cast<double>(i) / static_cast<double>(rows.size());
        const double ym = y0 + inner_h / static_cast<double>(rows.size()) / 2;
        const std::string label(1, rows[i]);
        svg.text(band_mid, ym + 5, label, "t-zone", "middle");
        svg.text(kSheetW - band_mid, ym + 5, label, "t-zone", "middle");
        if (i > 0) {
            svg.line(kOuter, y0, kInner, y0, "thin");
            svg.line(kSheetW - kInner, y0, kSheetW - kOuter, y0, "thin");
        }
    }

    // Region separators.
    svg.line(kInner, kHeaderBottom, kSheetW - kInner, kHeaderBottom, "line");
    svg.line(kInner, kHeaderBottom + 4, kSheetW - kInner, kHeaderBottom + 4, "thin");
    svg.line(kSplitX, kHeaderBottom + 4, kSplitX, kSheetH - kInner, "line");
    svg.line(kInner, kLeftSplitY, kSplitX, kLeftSplitY, "line");
    svg.line(kSplitX, kRightSplitY, kSheetW - kInner, kRightSplitY, "line");
}

void draw_header(Svg& svg, const Blueprint& bp) {
    const Identity& id = bp.identity;
    svg.text(97, 98, "ENGINEERING BLUEPRINT  //  DEVICE SHEET", "t-kicker");
    svg.text(95, 145, upper(id.part_number), "t-hero");

    std::string subtitle = upper(id.manufacturer);
    if (!id.family.empty()) subtitle += "  ·  " + upper(id.family);
    subtitle += "  ·  " + upper(std::string(to_string(id.type)));
    svg.text(97, 163, subtitle, "t-sub");
}

void draw_stamp(Svg& svg, const Blueprint& bp) {
    if (bp.confidence == Confidence::High) return;
    svg.raw(R"svg(<g transform="rotate(-6 1450 118)">)svg");
    svg.rect(1320, 86, 260, 64, "stamp", 6);
    svg.rect(1326, 92, 248, 52, "stamp", 4);
    svg.text(1450, 118, "PRELIMINARY", "t-stamp", "middle");
    svg.text(1450, 136, "CONFIDENCE: " + upper(std::string(to_string(bp.confidence))),
             "t-stamp-small", "middle");
    svg.raw("</g>");
}

void section_title(Svg& svg, double x, double y, double width, std::string_view tag,
                   std::string_view title) {
    svg.text(x, y, std::string(tag), "t-h t-accent");
    constexpr double advance = 14 * kGlyph + 3;   // font advance + letter-spacing of .t-h
    svg.text(x + (static_cast<double>(tag.size()) + 1.5) * advance, y, std::string(title), "t-h");
    svg.line(x, y + 7, x + width, y + 7, "thin");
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

    if (!pkg.quad) {
        svg.rect(left + 120, top + 80, right - left - 240, bottom - top - 160, "box-dash");
        svg.text((left + right) / 2, (top + bottom) / 2, "PACKAGE DRAWING NOT AVAILABLE",
                 "t-body", "middle");
        svg.text((left + right) / 2, (top + bottom) / 2 + 20,
                 "needs package type + pin count", "t-small", "middle");
        return;
    }

    std::map<int, const Pin*> known;
    for (const Pin& pin : bp.pinout) {
        if (pin.number) known[*pin.number] = &pin;
    }

    const int per_side = pkg.pin_count / 4;
    const double pitch = std::min(22.0, 300.0 / per_side);
    const double margin = 18.0;
    const double body = per_side * pitch + 2 * margin;
    const double pin_len = 24.0, pin_w = pitch * 0.42;
    const double cx = 400.0, cy = (top + bottom) / 2 + 8;
    const double bx = cx - body / 2, by = cy - body / 2;
    const double label_font = 10.5;

    // Legend.
    const double legend_y = bottom - 48;
    svg.text(left, legend_y, std::format("{} OF {} PINS SOURCED", known.size(), pkg.pin_count),
             "t-small t-accent");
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
    svg.rect(bx, by, body, body, "body", 3);
    svg.circle(bx + 16, by + 16, 5, "dot");
    svg.text(cx, cy - 14, upper(bp.identity.part_number), "t-chip", "middle");
    svg.text(cx, cy + 6, pkg.family + std::to_string(pkg.pin_count), "t-small", "middle");
    svg.text(cx, cy + 22, upper(bp.identity.manufacturer), "t-tiny", "middle");

    for (int number = 1; number <= pkg.pin_count; ++number) {
        const int side = (number - 1) / per_side;   // 0 left, 1 bottom, 2 right, 3 top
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
                py = by + body + pin_len;
                svg.rect(px - pin_w / 2, by + body, pin_w, pin_len, pin_cls);
                svg.text(px, by + body - 6, num_text, "t-tiny", "middle");
                break;
            case 2:  // right, bottom -> top
                py = by + body - margin - i * pitch;
                px = bx + body + pin_len;
                svg.rect(bx + body, py - pin_w / 2, pin_len, pin_w, pin_cls);
                svg.text(bx + body - 6, py + 3, num_text, "t-tiny", "end");
                break;
            default:  // top, right -> left
                px = bx + body - margin - i * pitch;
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
    svg.line(bx, by + body + pin_len + 4, bx, dim_y + 6, "dash");
    svg.line(bx + body, by + body + pin_len + 4, bx + body, dim_y + 6, "dash");
    svg.line(bx, dim_y, bx + body, dim_y, "dim",
             R"svg(marker-start="url(#arrow)" marker-end="url(#arrow)")svg");
    svg.text(cx, dim_y - 5, "BODY ?.?? mm  ·  PITCH ?.?? mm", "t-small t-accent", "middle");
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

    auto row = [&](std::string_view name, const std::string& value, std::string_view source) {
        svg.text(x, y, upper(name), "t-body");
        const double name_end = x + (static_cast<double>(name.size()) + 1) * 12.5 * kGlyph;
        const double value_start = x + w - 60 - (static_cast<double>(value.size()) + 1) * 12.5 * kGlyph;
        if (value_start > name_end) svg.line(name_end, y - 3, value_start, y - 3, "dash");
        svg.text(x + w - 60, y, value, "t-body", "end");
        svg.text(x + w, y, source.empty() ? "[--]" : "[" + std::string(source) + "]", "t-small t-accent", "end");
        y += 22;
    };

    for (const Spec& spec : bp.specs) row(spec.name, spec_text(spec), spec.source_id);

    const PowerInfo& power = bp.power;
    if (power.vdd_min_mv || power.vdd_max_mv) {
        const std::string lo = power.vdd_min_mv ? mv_text(*power.vdd_min_mv) : "?";
        const std::string hi = power.vdd_max_mv ? mv_text(*power.vdd_max_mv) : "?";
        row("Supply VDD", lo + " - " + hi + " V", power.source_id);
    }
    if (power.idd_max_ua) {
        row("Supply current max", std::format("{:.1f} mA", *power.idd_max_ua / 1000.0), power.source_id);
    }
    if (bp.identity.temp_range) row("Temperature (part grade)", *bp.identity.temp_range, "");
}

// ---------------------------------------------------------------------------
// View B: simplified architecture derived from specs and interfaces
// ---------------------------------------------------------------------------
void draw_architecture(Svg& svg, const Blueprint& bp) {
    const double x = kSplitX + 30, w = kSheetW - kInner - 22 - x;
    const double top = 495;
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

    const Spec* core = find_spec(bp, "Core");
    const Spec* freq = find_spec(bp, "frequency");
    const Spec* flash = find_spec(bp, "Flash");
    const Spec* sram = find_spec(bp, "SRAM");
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
        if (y + 16.0 * static_cast<double>(lines.size()) > kRightSplitY - 8) {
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
    double y = kRightSplitY + 30;

    const Identity& id = bp.identity;
    const int id_fields = !id.manufacturer.empty() + !id.family.empty() + !id.part_number.empty() +
                          (id.type != DeviceType::Unknown) + id.flash.has_value() +
                          id.package.has_value() + id.temp_range.has_value();
    const PackageInfo pkg = parse_package(id.package);
    std::size_t verified = 0;
    for (const Document& doc : bp.documents) verified += doc.verified ? 1 : 0;

    struct Row { std::string_view name; double ratio; std::string value; };
    const double pins = pkg.pin_count > 0 ? static_cast<double>(bp.pinout.size()) / pkg.pin_count : 0.0;
    const double docs = bp.documents.empty() ? 0.0 : static_cast<double>(verified) / static_cast<double>(bp.documents.size());
    const std::vector<Row> rows = {
        {"IDENTITY",          id_fields / 7.0, std::format("{}/7", id_fields)},
        {"KEY SPECS",         std::min(1.0, static_cast<double>(bp.specs.size()) / 8.0), std::format("{}/8", bp.specs.size())},
        {"PINOUT",            pins, std::format("{}/{}", bp.pinout.size(), pkg.pin_count)},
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

void draw_title_block(Svg& svg, const Blueprint& bp) {
    const double x = 1190, y = kRightSplitY + 14, w = kSheetW - kInner - 14 - x, h = kSheetH - kInner - 14 - y;
    svg.rect(x, y, w, h, "line");

    const double title_h = 40;
    svg.text(x + 8, y + 12, "TITLE", "t-tiny");
    svg.text(x + 8, y + 32, upper(bp.identity.part_number), "t-chip");
    svg.line(x, y + title_h, x + w, y + title_h, "line");

    const std::string date = bp.sources.empty() ? "-" : bp.sources.front().retrieved_at;
    const std::vector<std::pair<std::string_view, std::string>> cells = {
        {"MANUFACTURER", upper(bp.identity.manufacturer)},
        {"TYPE", upper(std::string(to_string(bp.identity.type)))},
        {"PACKAGE", bp.identity.package ? upper(*bp.identity.package) : "-"},
        {"CONFIDENCE", upper(std::string(to_string(bp.confidence)))},
        {"DATE", date},
        {"SHEET", "1/1 · NTS"},
    };

    constexpr std::size_t columns = 3;
    const double cell_w = w / columns, cell_h = (h - title_h - 14) / 2;
    for (std::size_t k = 0; k < cells.size(); ++k) {
        const double cx = x + cell_w * static_cast<double>(k % columns);
        const double cy = y + title_h + cell_h * static_cast<double>(k / columns);
        svg.rect(cx, cy, cell_w, cell_h, "thin");
        svg.text(cx + 6, cy + 11, std::string(cells[k].first), "t-tiny");
        svg.text(cx + 6, cy + 27, fit(cells[k].second, chars_fitting(cell_w - 12, 10.5)),
                 cells[k].first == "CONFIDENCE" && bp.confidence != Confidence::High ? "t-small t-warn" : "t-small");
    }
    svg.text(x + w / 2, y + h - 5,
             "DRAWN BY BLUEPRINT-GEN v" + std::string(bp::version()) + "  ·  SOURCES: " +
                 std::to_string(bp.sources.size()),
             "t-tiny", "middle");
}

}  // namespace

std::string to_svg(const Blueprint& blueprint) {
    Svg svg;
    draw_paper(svg);
    draw_border(svg);
    draw_header(svg, blueprint);
    draw_stamp(svg, blueprint);
    draw_pinout_view(svg, blueprint);
    draw_documents(svg, blueprint);
    draw_specs(svg, blueprint);
    draw_architecture(svg, blueprint);
    draw_notes(svg, blueprint);
    draw_coverage(svg, blueprint);
    draw_title_block(svg, blueprint);
    return svg.finish();
}

}  // namespace bp::render
