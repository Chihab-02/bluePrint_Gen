// Sheet: peripheral pin map. One card per peripheral instance listing, for
// each signal, the pins that can carry it. Cards flow down columns; a card
// that does not fit is continued in the next column or page.
#include <memory>

#include "blueprint/render/peripheral_map.hpp"
#include "sheet.hpp"

namespace bp::render::detail {

namespace {

constexpr int    kColumns  = 5;
constexpr double kColGap   = 16.0;
constexpr double kColW     = (kContentRight - kContentLeft - kColGap * (kColumns - 1)) / kColumns;
constexpr double kTop      = kContentTop + 22;
constexpr double kFont     = 10.5;
constexpr double kLineH    = 13.0;
constexpr double kHeadH    = 20.0;
constexpr double kCardPad  = 6.0;
constexpr double kCardGap  = 10.0;
constexpr double kSignalW  = 112.0;   // signal-name column inside a card

struct SignalLines {
    std::string signal;
    std::vector<std::string> pins;   // wrapped
};

struct Card {
    const PeripheralRoutes* routes = nullptr;
    bool continued = false;
    std::vector<SignalLines> rows;
    double x = 0, y = 0, height = 0;
};

using Page = std::vector<Card>;

double rows_height(std::size_t lines) { return static_cast<double>(lines) * kLineH; }

std::string join(const std::vector<std::string>& items) {
    std::string text;
    for (const std::string& item : items) {
        if (!text.empty()) text += ' ';
        text += item;
    }
    return text;
}

class Layout {
public:
    explicit Layout(const std::vector<PeripheralRoutes>& map) {
        pages_.emplace_back();
        const std::size_t width = chars_fitting(kColW - kSignalW - 12, kFont);
        const double max_rows = kContentBottom - kTop - kHeadH - 2 * kCardPad;

        for (const PeripheralRoutes& routes : map) {
            std::vector<SignalLines> rows;
            double rows_total = 0;
            for (const SignalRoute& route : routes.signals) {
                SignalLines row{.signal = route.signal, .pins = wrap(join(route.pins), width)};
                const auto max_lines = static_cast<std::size_t>(max_rows / kLineH);
                if (row.pins.size() > max_lines) {
                    row.pins.resize(max_lines);
                    row.pins.back() = fit(row.pins.back() + " ...", width);
                }
                rows_total += rows_height(row.pins.size());
                rows.push_back(std::move(row));
            }

            // Keep a card whole when it fits in an empty column; split only taller ones.
            const double whole = kHeadH + 2 * kCardPad + rows_total;
            if (y_ + whole > kContentBottom && whole <= kContentBottom - kTop) next_column();

            open_card(routes, false);
            for (SignalLines& row : rows) {
                const double h = rows_height(row.pins.size());
                if (card_bottom() + h > kContentBottom) {
                    // An empty card (header only) is dropped and restarted whole.
                    const bool continued = card().continued || !card().rows.empty();
                    close_card();
                    if (card().rows.empty()) pages_.back().pop_back();
                    next_column();
                    open_card(routes, continued);
                }
                card().rows.push_back(std::move(row));
                card().height += h;
            }
            close_card();
        }
    }

    std::vector<Page> take() { return std::move(pages_); }

private:
    Card& card() { return pages_.back().back(); }
    double card_bottom() const { return pages_.back().back().y + pages_.back().back().height + kCardPad; }

    void open_card(const PeripheralRoutes& routes, bool continued) {
        // Start in the next column if not even the header and one row fit.
        if (y_ + kHeadH + kLineH + 2 * kCardPad > kContentBottom) next_column();
        pages_.back().push_back(Card{.routes = &routes, .continued = continued, .rows = {},
                                     .x = kContentLeft + column_ * (kColW + kColGap), .y = y_,
                                     .height = kHeadH + kCardPad});
    }

    void close_card() {
        card().height += kCardPad;
        y_ = card().y + card().height + kCardGap;
    }

    void next_column() {
        y_ = kTop;
        if (++column_ == kColumns) {
            column_ = 0;
            pages_.emplace_back();
        }
    }

    std::vector<Page> pages_;
    int column_ = 0;
    double y_ = kTop;
};

void draw_card(Svg& svg, const Card& card) {
    const PeripheralRoutes& routes = *card.routes;
    svg.rect(card.x, card.y, kColW, card.height, "box", 2);
    svg.rect(card.x, card.y, kColW, kHeadH, "card-head", 2);
    svg.text(card.x + 8, card.y + 14, routes.instance + (card.continued ? "  (cont.)" : ""), "t-body t-bold");
    svg.text(card.x + kColW - 8, card.y + 14,
             std::format("{} SIGNALS", routes.signals.size()), "t-tiny", "end");

    const std::size_t signal_chars = chars_fitting(kSignalW - 12, kFont);
    double y = card.y + kHeadH + kCardPad + 9;
    for (std::size_t r = 0; r < card.rows.size(); ++r) {
        const SignalLines& row = card.rows[r];
        svg.text(card.x + 8, y, fit(row.signal, signal_chars), "t-small t-accent");
        for (std::size_t l = 0; l < row.pins.size(); ++l) {
            svg.text(card.x + kSignalW, y + kLineH * static_cast<double>(l), row.pins[l], "t-small");
        }
        y += rows_height(row.pins.size());
    }
}

struct Totals {
    std::size_t instances = 0, signals = 0, routes = 0;
};

Totals count(const std::vector<PeripheralRoutes>& map) {
    Totals t;
    t.instances = map.size();
    for (const PeripheralRoutes& p : map) {
        t.signals += p.signals.size();
        for (const SignalRoute& s : p.signals) t.routes += s.pins.size();
    }
    return t;
}

std::string draw_page(const Blueprint& bp, const std::vector<PeripheralRoutes>& map, const Page& page,
                      std::size_t part, std::size_t parts, SheetNumber sheet) {
    Svg svg;
    draw_frame(svg, bp, "PERIPHERAL PIN MAP");

    std::string title = "PERIPHERAL PIN MAP  ·  WHICH PINS CAN CARRY EACH SIGNAL";
    if (parts > 1) title += std::format("  ·  PART {}/{}", part, parts);
    section_title(svg, kContentLeft, kContentTop, kContentRight - kContentLeft, "TABLE 3", title);

    if (map.empty()) {
        const double cx = (kContentLeft + kContentRight) / 2, cy = (kContentTop + kContentBottom) / 2;
        svg.rect(kContentLeft + 200, kContentTop + 80, kContentRight - kContentLeft - 400,
                 kContentBottom - kContentTop - 160, "box-dash");
        svg.text(cx, cy, "NO ALTERNATE-FUNCTION DATA", "t-body", "middle");
        svg.text(cx, cy + 20, "needs pin functions from a structured pin source", "t-small", "middle");
    }
    for (const Card& card : page) draw_card(svg, card);

    const Totals totals = count(map);
    const std::string source = bp.pinout.empty() ? "[--]" : source_label(bp, bp.pinout.front().source_id);
    std::vector<std::string> notes = {
        std::format("{} peripheral instances  ·  {} signals  ·  {} pin options  ·  derived from pin data {}",
                    totals.instances, totals.signals, totals.routes, source),
        "Each card is one peripheral instance; each row lists every pin that can carry that signal.",
        "A pin carries one function at a time: pick one pin per signal without collisions (see table 2).",
        "Pin choice may be constrained by remap groups (STM32F1 AFIO) or AF numbers: check the datasheet.",
        "OTHER collects functions without an INSTANCE_SIGNAL name.",
    };
    // Sparse function data means the source lists few alternates, not that the part has few.
    if (!bp.pinout.empty() && totals.routes < bp.pinout.size()) {
        notes.insert(notes.begin() + 1,
                     "INCOMPLETE: the pin source lists few alternate functions for this part; use the "
                     "datasheet pin-multiplexing table.");
    }
    draw_table_footer(svg, bp, sheet, "HOW TO READ", notes);
    return svg.finish();
}

}  // namespace

std::vector<PageRenderer> peripheral_map_pages(const Blueprint& bp) {
    auto map = std::make_shared<const std::vector<PeripheralRoutes>>(build_peripheral_map(bp.pinout));
    auto pages = std::make_shared<const std::vector<Page>>(Layout(*map).take());
    std::vector<PageRenderer> renderers;
    for (std::size_t k = 0; k < pages->size(); ++k) {
        renderers.emplace_back([&bp, map, pages, k](SheetNumber sheet) {
            return draw_page(bp, *map, (*pages)[k], k + 1, pages->size(), sheet);
        });
    }
    return renderers;
}

}  // namespace bp::render::detail
