#include "blueprint/render/markdown.hpp"

#include <format>
#include <sstream>
#include <string_view>

#include "sheet.hpp"

namespace bp::render {

namespace {

// Escapes '|' so values cannot break Markdown table columns.
std::string cell(std::string_view text) {
    std::string escaped;
    escaped.reserve(text.size());
    for (char c : text) {
        if (c == '|') escaped += '\\';
        escaped += c;
    }
    return escaped;
}

// 3600 -> "3.60 V"
std::string millivolts_to_text(std::int32_t mv) {
    return std::format("{:.2f} V", mv / 1000.0);
}

// Emits a table row only when the value is present.
void write_optional_row(std::ostringstream& out, std::string_view label,
                        const std::optional<std::string>& value) {
    if (value) {
        out << "| " << label << " | " << cell(*value) << " |\n";
    }
}

// "a, b, c" from a list of strings.
std::string join(const std::vector<std::string>& items, std::string_view sep = ", ") {
    std::string result;
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (i > 0) result += sep;
        result += items[i];
    }
    return result;
}

void write_identity(std::ostringstream& out, const Identity& id) {
    out << "## Identity\n\n"
        << "| Field | Value |\n"
        << "|-------|-------|\n"
        << "| Manufacturer | " << cell(id.manufacturer) << " |\n"
        << "| Family | " << cell(id.family) << " |\n"
        << "| Part number | " << cell(id.part_number) << " |\n"
        << "| Type | " << to_string(id.type) << " |\n";
    write_optional_row(out, "Flash", id.flash);
    write_optional_row(out, "Package", id.package);
    write_optional_row(out, "Temperature range", id.temp_range);
    out << '\n';
}

void write_specs(std::ostringstream& out, const std::vector<Spec>& specs) {
    if (specs.empty()) return;
    out << "## Key specifications\n\n"
        << "| Spec | Value | Source |\n"
        << "|------|-------|--------|\n";
    for (const Spec& spec : specs) {
        out << "| " << cell(spec.name) << " | " << cell(spec.value);
        if (spec.unit) {
            out << ' ' << *spec.unit;
        }
        out << " | [" << spec.source_id << "] |\n";
    }
    out << '\n';
}

void write_power(std::ostringstream& out, const PowerInfo& power) {
    if (!power.vdd_min_mv && !power.vdd_max_mv && !power.idd_max_ua) return;

    out << "## Power\n\n"
        << "| Parameter | Value |\n"
        << "|-----------|-------|\n";
    if (power.vdd_min_mv || power.vdd_max_mv) {
        out << "| VDD | "
            << (power.vdd_min_mv ? millivolts_to_text(*power.vdd_min_mv) : "?")
            << " to "
            << (power.vdd_max_mv ? millivolts_to_text(*power.vdd_max_mv) : "?")
            << " |\n";
    }
    if (power.idd_max_ua) {
        out << "| IDD max | " << std::format("{:.1f} mA", *power.idd_max_ua / 1000.0)
            << " |\n";
    }
    out << '\n';
    if (!power.notes.empty()) {
        out << "_" << power.notes << "_ [" << power.source_id << "]\n\n";
    }
}

void write_pinout(std::ostringstream& out, const std::vector<Pin>& pinout) {
    if (pinout.empty()) return;
    out << "## Pinout (selected pins)\n\n"
        << "| Pin # | Name | Functions | Source |\n"
        << "|-------|------|-----------|--------|\n";
    for (const Pin& pin : pinout) {
        out << "| " << (pin.number ? std::to_string(*pin.number) : pin.pad.value_or("-"))
            << " | " << cell(pin.name)
            << " | " << cell(join(pin.functions))
            << " | [" << pin.source_id << "] |\n";
    }
    out << '\n';
}

void write_interfaces(std::ostringstream& out, const std::vector<std::string>& interfaces) {
    if (interfaces.empty()) return;
    out << "## Interfaces\n\n";
    for (const std::string& itf : interfaces) {
        out << "- " << itf << '\n';
    }
    out << '\n';
}

void write_documents(std::ostringstream& out, const std::vector<Document>& documents) {
    if (documents.empty()) return;
    out << "## Documents\n\n";
    for (const Document& doc : documents) {
        out << "- **" << to_string(doc.kind) << "**: [" << doc.title << "](" << doc.url << ")";
        if (doc.revision) out << " (" << *doc.revision << ")";
        if (!doc.verified) out << " ⚠️ *link not verified*";
        out << '\n';
    }
    out << '\n';
}

void write_tooling(std::ostringstream& out, const Tooling& tooling) {
    out << "## Tooling\n\n"
        << "| Category | Options |\n"
        << "|----------|---------|\n";
    auto row = [&out](std::string_view label, const std::vector<std::string>& items) {
        if (!items.empty()) out << "| " << label << " | " << cell(join(items)) << " |\n";
    };
    row("IDE", tooling.ide);
    row("SDK / libraries", tooling.sdk);
    row("Debug interface", tooling.debug);
    row("Programmers", tooling.programmers);
    out << '\n';
}

void write_gotchas(std::ostringstream& out, const std::vector<Gotcha>& gotchas) {
    if (gotchas.empty()) return;
    out << "## Gotchas\n\n";
    for (const Gotcha& g : gotchas) {
        out << "- " << g.text << " [" << g.source_id << "]\n";
    }
    out << '\n';
}

void write_sources(std::ostringstream& out, const std::vector<Source>& sources) {
    if (sources.empty()) return;
    out << "## Sources\n\n";
    for (const Source& src : sources) {
        out << "- [" << src.id << "] " << detail::provider_of(src.url) << ": <" << src.url << ">";
        if (src.page) out << " (p. " << *src.page << ")";
        out << ", retrieved " << src.retrieved_at << '\n';
    }
    out << "\nValues are as published by each source. Not affiliated with or endorsed by any data provider.\n\n";
}

}  // namespace

std::string to_markdown(const Blueprint& blueprint) {
    std::ostringstream out;

    out << "# Blueprint: " << blueprint.identity.part_number << "\n\n"
        << "> Query: `" << blueprint.query << "`  |  Confidence: **"
        << to_string(blueprint.confidence) << "**\n\n";

    write_identity(out, blueprint.identity);
    write_specs(out, blueprint.specs);
    write_power(out, blueprint.power);
    write_pinout(out, blueprint.pinout);
    write_interfaces(out, blueprint.interfaces);
    write_documents(out, blueprint.documents);
    write_tooling(out, blueprint.tooling);
    write_gotchas(out, blueprint.gotchas);
    write_sources(out, blueprint.sources);

    return out.str();
}

}  // namespace bp::render
