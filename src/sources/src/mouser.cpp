#include "blueprint/sources/mouser.hpp"

#include <cstdio>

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

}  // namespace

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
