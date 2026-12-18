#include "sheet.hpp"

#include "blueprint/version.hpp"

namespace bp::render::detail {

namespace {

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
  .row-alt { fill: #ffffff; fill-opacity: .045; }
  .card-head { fill: #8fd3ff; fill-opacity: .16; }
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
  .t-bold  { font-weight: bold; }
  .t-small { font-size: 10.5px; fill-opacity: .9; }
  .t-tiny  { font-size: 8.5px; fill-opacity: .6; }
  .t-zone  { font-size: 13px; fill-opacity: .75; }
  .t-chip  { font-size: 15px; font-weight: bold; letter-spacing: 2px; }
  .t-accent{ fill: #8fd3ff; }
  .t-warn  { fill: #ffcf70; }
  .t-stamp { fill: #ffcf70; font-size: 21px; letter-spacing: 5px; font-weight: bold; }
  .t-stamp-small { fill: #ffcf70; font-size: 11px; letter-spacing: 3px; }
)";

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

    svg.line(kInner, kHeaderBottom, kSheetW - kInner, kHeaderBottom, "line");
    svg.line(kInner, kHeaderBottom + 4, kSheetW - kInner, kHeaderBottom + 4, "thin");
}

// Attribution of every source, in the margin below the frame.
void draw_credits(Svg& svg, const Blueprint& bp) {
    if (bp.sources.empty()) return;
    std::string text = "DATA:";
    for (const Source& source : bp.sources) {
        text += "  [" + source.id + "] " + provider_of(source.url) + " (" + host_of(source.url) + ")";
    }
    text += "   ·   Values as published by each source. Not affiliated with or endorsed by any data provider.";
    svg.text(kOuter, kSheetH - 16, fit(text, chars_fitting(kSheetW - 2 * kOuter, 10.5)), "t-small");
}

void draw_header(Svg& svg, const Blueprint& bp, std::string_view kicker) {
    const Identity& id = bp.identity;
    svg.text(97, 98, "ENGINEERING BLUEPRINT  //  " + std::string(kicker), "t-kicker");
    svg.text(95, 145, upper(id.part_number), "t-hero");

    std::string subtitle;
    for (const std::string& part : {upper(id.manufacturer), upper(id.family), upper(std::string(to_string(id.type)))}) {
        if (part.empty()) continue;
        if (!subtitle.empty()) subtitle += "  ·  ";
        subtitle += part;
    }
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

}  // namespace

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

// Never splits a UTF-8 sequence.
std::string fit(std::string text, std::size_t max_chars) {
    if (text.size() <= max_chars || max_chars < 4) return text;
    std::size_t cut = max_chars - 3;
    while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) --cut;
    text.resize(cut);
    return text + "...";
}

// Greedy word wrap for monospace text; words longer than `width` are cut.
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
    for (std::string& line : lines) line = fit(std::move(line), width);
    return lines;
}

std::string host_of(std::string_view url) {
    const auto scheme = url.find("://");
    std::string_view rest = scheme == std::string_view::npos ? url : url.substr(scheme + 3);
    return std::string(rest.substr(0, rest.find('/')));
}

// Who published a source, as the provider writes its name (with the licence
// where one requires attribution).
std::string provider_of(std::string_view url) {
    const std::string host = host_of(url);
    if (host.ends_with("digikey.com")) return "DigiKey";
    if (host.ends_with("mouser.com")) return "Mouser Electronics";
    if (url.find("gitlab.com/kicad/") != std::string_view::npos) return "KiCad Libraries, CC-BY-SA 4.0";
    if (url.find("STMicroelectronics/") != std::string_view::npos) return "STMicroelectronics, BSD-3-Clause";
    return host;
}

std::string mv_text(std::int32_t mv) { return std::format("{:.2f}", mv / 1000.0); }

// ---------------------------------------------------------------------------
// Svg writer
// ---------------------------------------------------------------------------
Svg::Svg() {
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

void Svg::rect(double x, double y, double w, double h, std::string_view cls, double rx) {
    out_ << "<rect x=\"" << num(x) << "\" y=\"" << num(y) << "\" width=\"" << num(w)
         << "\" height=\"" << num(h) << '"';
    if (rx > 0.0) out_ << " rx=\"" << num(rx) << '"';
    out_ << " class=\"" << cls << "\"/>\n";
}

void Svg::line(double x1, double y1, double x2, double y2, std::string_view cls,
               std::string_view extra) {
    out_ << "<line x1=\"" << num(x1) << "\" y1=\"" << num(y1) << "\" x2=\"" << num(x2)
         << "\" y2=\"" << num(y2) << "\" class=\"" << cls << '"';
    if (!extra.empty()) out_ << ' ' << extra;
    out_ << "/>\n";
}

void Svg::circle(double cx, double cy, double r, std::string_view cls) {
    out_ << "<circle cx=\"" << num(cx) << "\" cy=\"" << num(cy) << "\" r=\"" << num(r)
         << "\" class=\"" << cls << "\"/>\n";
}

void Svg::text(double x, double y, std::string_view content, std::string_view cls,
               std::string_view anchor, double rotate_deg) {
    out_ << "<text x=\"" << num(x) << "\" y=\"" << num(y) << "\" class=\"" << cls << '"';
    if (anchor != "start") out_ << " text-anchor=\"" << anchor << '"';
    if (rotate_deg != 0.0) {
        out_ << " transform=\"rotate(" << num(rotate_deg) << ' ' << num(x) << ' ' << num(y) << ")\"";
    }
    out_ << '>' << xml_escape(content) << "</text>\n";
}

void Svg::raw(std::string_view markup) { out_ << markup << '\n'; }

std::string Svg::finish() {
    out_ << "</svg>\n";
    return out_.str();
}

// ---------------------------------------------------------------------------
// Sheet furniture
// ---------------------------------------------------------------------------
void draw_frame(Svg& svg, const Blueprint& bp, std::string_view kicker) {
    draw_paper(svg);
    draw_border(svg);
    draw_credits(svg, bp);
    draw_header(svg, bp, kicker);
    draw_stamp(svg, bp);
}

void section_title(Svg& svg, double x, double y, double width, std::string_view tag,
                   std::string_view title) {
    svg.text(x, y, std::string(tag), "t-h t-accent");
    constexpr double advance = 14 * kGlyph + 3;   // font advance + letter-spacing of .t-h
    svg.text(x + (static_cast<double>(tag.size()) + 1.5) * advance, y, std::string(title), "t-h");
    svg.line(x, y + 7, x + width, y + 7, "thin");
}

void draw_title_block(Svg& svg, const Blueprint& bp, SheetNumber sheet) {
    const double x = kTitleBlockX, y = kFooterTop + 14;
    const double w = kSheetW - kInner - 14 - x, h = kSheetH - kInner - 14 - y;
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
        {"SHEET", std::format("{}/{} · NTS", sheet.index, sheet.total)},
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

double draw_table_footer(Svg& svg, const Blueprint& bp, SheetNumber sheet, std::string_view title,
                         const std::vector<std::string>& notes) {
    svg.line(kInner, kFooterTop, kSheetW - kInner, kFooterTop, "line");
    const double x = kContentLeft, w = kTitleBlockX - 30 - x;
    double y = kFooterTop + 30;
    section_title(svg, x, y, w, "KEY", title);
    y += 22;
    const double after_title = y;
    for (const std::string& note : notes) {
        if (y > kSheetH - kInner - 12) break;
        svg.text(x, y, fit(note, chars_fitting(w, 10.5)), "t-small");
        y += 15;
    }
    draw_title_block(svg, bp, sheet);
    return after_title;
}

std::string source_label(const Blueprint& bp, std::string_view source_id) {
    if (source_id.empty()) return "[--]";
    for (const Source& source : bp.sources) {
        if (source.id == source_id) return "[" + source.id + "] " + host_of(source.url);
    }
    return "[" + std::string(source_id) + "]";
}

std::string_view pin_class(PinKind kind, bool sourced) {
    if (!sourced) return "pin-unknown";
    switch (kind) {
        case PinKind::Power:   return "pin-power";
        case PinKind::Control: return "pin-control";
        default:               return "pin";
    }
}

std::string_view pin_kind_label(PinKind kind) {
    switch (kind) {
        case PinKind::Io:      return "I/O";
        case PinKind::Power:   return "PWR";
        case PinKind::Control: return "CTRL";
        case PinKind::Other:   return "OTHER";
        default:               return "?";
    }
}

}  // namespace bp::render::detail
