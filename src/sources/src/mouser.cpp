#include "blueprint/sources/mouser.hpp"

#include <algorithm>
#include <cstdio>
#include <string>

#include "blueprint/json/json.hpp"

namespace bp::sources {

namespace {

constexpr std::string_view kPartNumberEndpoint =
    "https://api.mouser.com/api/v1/search/partnumber";

// Escapes a value for embedding inside a JSON string literal, so user input
// cannot change the structure of the request body.
std::string json_escape(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 2);
    for (const char c : text) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof buf, "\\u%04x", static_cast<unsigned>(c));
                    out += buf;
                } else {
                    out += c;
                }
        }
    }
    return out;
}

std::string lower(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

bool contains(std::string_view haystack, std::string_view needle) {
    return haystack.find(needle) != std::string_view::npos;
}

DeviceType type_from_category(std::string_view category) {
    const std::string c = lower(category);
    if (contains(c, "microcontroller")) return DeviceType::Mcu;
    if (contains(c, "microprocessor") || contains(c, "system on a chip") || contains(c, "soc")) return DeviceType::SoC;
    if (contains(c, "development board") || contains(c, "development kit") || contains(c, "evaluation"))
        return DeviceType::DevBoard;
    if (contains(c, "module")) return DeviceType::Module;
    if (contains(c, "sensor")) return DeviceType::Sensor;
    return DeviceType::Unknown;
}

bool lifecycle_is_risky(std::string_view status) {
    const std::string s = lower(status);
    return contains(s, "not recommended") || contains(s, "obsolete") || contains(s, "end of life") ||
           contains(s, "eol") || contains(s, "discontinued") || contains(s, "last time buy");
}

void add_spec_if_missing(Blueprint& bp, std::string_view name, const std::string& value,
                         const std::string& source_id) {
    if (value.empty()) return;
    for (const Spec& spec : bp.specs) {
        if (spec.name == name) return;
    }
    bp.specs.push_back(Spec{.name = std::string(name), .value = value, .unit = std::nullopt,
                            .source_id = source_id});
}

}  // namespace

const MouserPart* select_part(const std::vector<MouserPart>& parts, std::string_view part_number) {
    const std::string wanted = lower(part_number);
    if (wanted.empty()) return nullptr;
    for (const MouserPart& part : parts) {
        if (lower(part.manufacturer_part_number) == wanted) return &part;
    }
    return nullptr;
}

std::vector<const MouserPart*> family_versions(const std::vector<MouserPart>& parts, std::string_view part_number) {
    std::vector<const MouserPart*> versions;
    const std::string family = lower(part_number);
    if (family.empty()) return versions;
    std::vector<std::string> seen;
    for (const MouserPart& part : parts) {
        const std::string mpn = lower(part.manufacturer_part_number);
        if (mpn.size() <= family.size() || !mpn.starts_with(family)) continue;
        if (std::find(seen.begin(), seen.end(), mpn) != seen.end()) continue;  // other packaging, same part
        seen.push_back(mpn);
        versions.push_back(&part);
    }
    return versions;
}

void apply_mouser_part(Blueprint& bp, const MouserPart& part, std::string_view retrieved_at) {
    const std::string source_id = "s" + std::to_string(bp.sources.size() + 1);
    bp.sources.push_back(Source{.id = source_id,
                                .url = part.product_url.empty() ? "https://www.mouser.com/" : part.product_url,
                                .page = std::nullopt,
                                .retrieved_at = std::string(retrieved_at)});

    Identity& id = bp.identity;
    if (id.manufacturer.empty()) id.manufacturer = part.manufacturer;
    if (id.type == DeviceType::Unknown) id.type = type_from_category(part.category);
    // Adopt the manufacturer's spelling when it is the same part number.
    if (!part.manufacturer_part_number.empty() &&
        lower(id.part_number) == lower(part.manufacturer_part_number)) {
        id.part_number = part.manufacturer_part_number;
    }

    add_spec_if_missing(bp, "Description", part.description, source_id);
    add_spec_if_missing(bp, "Category", part.category, source_id);
    add_spec_if_missing(bp, "Lifecycle", part.lifecycle_status, source_id);

    if (lifecycle_is_risky(part.lifecycle_status)) {
        bp.gotchas.push_back(Gotcha{.text = "Lifecycle: " + part.lifecycle_status +
                                            ". Check availability and a successor before designing in.",
                                    .source_id = source_id});
    }

    if (!part.datasheet_url.empty()) {
        bool known = false;
        for (const Document& doc : bp.documents) known = known || doc.url == part.datasheet_url;
        if (!known) {
            bp.documents.push_back(Document{.kind = DocumentKind::Datasheet,
                                            .title = "Datasheet (linked by Mouser)",
                                            .url = part.datasheet_url,
                                            .verified = false,
                                            .revision = std::nullopt});
        }
    }
}

Result<std::vector<MouserPart>> parse_search_response(std::string_view json_body) {
    auto doc = json::parse(json_body);
    if (!doc) return std::unexpected(doc.error());

    // Mouser reports failures (e.g. an invalid key) in "Errors" with HTTP 200.
    if (const json::Value* errors = doc->find("Errors")) {
        if (const json::Array* list = errors->as_array(); list && !list->empty()) {
            return fail("Mouser API error: " + list->front().string_or("Message", "unknown error"));
        }
    }

    std::vector<MouserPart> parts;

    const json::Value* results = doc->find("SearchResults");
    if (results == nullptr || results->is_null()) return parts;

    const json::Value* parts_value = results->find("Parts");
    const json::Array* list = parts_value != nullptr ? parts_value->as_array() : nullptr;
    if (list == nullptr) return parts;

    for (const json::Value& item : *list) {
        if (!item.is_object()) continue;
        parts.push_back(MouserPart{
            .manufacturer_part_number = item.string_or("ManufacturerPartNumber"),
            .manufacturer             = item.string_or("Manufacturer"),
            .description              = item.string_or("Description"),
            .category                 = item.string_or("Category"),
            .datasheet_url            = item.string_or("DataSheetUrl"),
            .product_url              = item.string_or("ProductDetailUrl"),
            .lifecycle_status         = item.string_or("LifecycleStatus"),
            .mouser_part_number       = item.string_or("MouserPartNumber"),
        });
    }
    return parts;
}

MouserClient::MouserClient(std::string api_key, const net::HttpClient& http)
    : api_key_(std::move(api_key)), http_(http) {}

Result<std::string> MouserClient::search_part_number(std::string_view part_number) const {
    const std::string url = std::string(kPartNumberEndpoint) + "?apiKey=" + net::url_encode(api_key_);
    const std::string body =
        R"({"SearchByPartRequest":{"mouserPartNumber":")" + json_escape(part_number) +
        R"(","partSearchOptions":"Exact"}})";

    auto response = http_.post_json(url, body);
    if (!response) return fail(net::redact_secret(response.error().message, api_key_));

    if (response->status != 200) {
        return fail("Mouser API returned HTTP " + std::to_string(response->status));
    }
    if (response->final_url != net::redact_url(url)) {
        return fail("Mouser API response came from an unexpected URL: " + response->final_url);
    }
    return std::move(response->body);
}

Result<std::vector<MouserPart>> MouserClient::search(std::string_view part_number) const {
    auto body = search_part_number(part_number);
    if (!body) return std::unexpected(body.error());
    auto parts = parse_search_response(*body);
    if (!parts) return fail(net::redact_secret(parts.error().message, api_key_));
    return parts;
}

}  // namespace bp::sources
