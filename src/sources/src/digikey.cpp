#include "blueprint/sources/digikey.hpp"

#include <algorithm>
#include <string>

#include "blueprint/json/json.hpp"
#include "common.hpp"

namespace bp::sources {

using detail::add_spec_if_missing;
using detail::lifecycle_is_risky;
using detail::lower;
using detail::type_from_category;

namespace {

constexpr std::string_view kTokenEndpoint = "https://api.digikey.com/v1/oauth2/token";
constexpr std::string_view kKeywordEndpoint = "https://api.digikey.com/products/v4/search/keyword";
constexpr int kSearchLimit = 25;

bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_alpha(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }

std::string nested_string(const json::Value& item, std::string_view object, std::string_view key) {
    const json::Value* inner = item.find(object);
    return inner != nullptr ? inner->string_or(key) : std::string{};
}

// The most specific name in a Category { Name, ChildCategories: [...] } tree.
std::string deepest_category(const json::Value* category) {
    std::string name;
    for (int depth = 0; category != nullptr && depth < 8; ++depth) {
        if (const std::string current = category->string_or("Name"); !current.empty()) name = current;
        const json::Value* children = category->find("ChildCategories");
        const json::Array* list = children != nullptr ? children->as_array() : nullptr;
        category = list != nullptr && !list->empty() ? &list->front() : nullptr;
    }
    return name;
}

// Protocol-relative links ("//mm.digikey.com/...") get https:; anything that
// is not http(s) afterwards is dropped.
std::string absolute_url(std::string url) {
    if (url.starts_with("//")) url = "https:" + url;
    if (!url.starts_with("https://") && !url.starts_with("http://")) return {};
    return url;
}

DigikeyProduct parse_product(const json::Value& item) {
    DigikeyProduct product{
        .manufacturer_part_number = item.string_or("ManufacturerProductNumber"),
        .manufacturer = nested_string(item, "Manufacturer", "Name"),
        .description = nested_string(item, "Description", "DetailedDescription"),
        .category = deepest_category(item.find("Category")),
        .status = nested_string(item, "ProductStatus", "Status"),
        .datasheet_url = absolute_url(item.string_or("DatasheetUrl")),
        .product_url = absolute_url(item.string_or("ProductUrl")),
        .package = {},
        .parameters = {},
    };
    if (product.description.empty()) product.description = nested_string(item, "Description", "ProductDescription");

    std::string package_case;
    if (const json::Value* params = item.find("Parameters")) {
        if (const json::Array* list = params->as_array()) {
            for (const json::Value& param : *list) {
                DigikeyParameter row{.name = param.string_or("ParameterText"), .value = param.string_or("ValueText")};
                if (row.name.empty()) continue;
                if (row.name == "Supplier Device Package") product.package = row.value;
                if (row.name == "Package / Case") package_case = row.value;
                product.parameters.push_back(std::move(row));
            }
        }
    }
    if (product.package.empty() || product.package == "-") product.package = package_case == "-" ? "" : package_case;
    return product;
}

std::vector<DigikeyProduct> parse_products(const json::Value& doc, std::string_view key) {
    std::vector<DigikeyProduct> products;
    const json::Value* value = doc.find(key);
    const json::Array* list = value != nullptr ? value->as_array() : nullptr;
    if (list == nullptr) return products;
    for (const json::Value& item : *list) {
        if (item.is_object()) products.push_back(parse_product(item));
    }
    return products;
}

// Rows that describe DigiKey's catalogue rather than the device.
bool is_catalogue_parameter(std::string_view name) {
    return name == "DigiKey Programmable" || name == "Packaging" || name == "Series" || name == "Part Status" ||
           name == "Product Status" || name == "Base Product Number" || name == "Mfr";
}

std::string error_message(const net::HttpResponse& response) {
    std::string detail;
    if (auto doc = json::parse(response.body); doc && doc->is_object()) {
        detail = doc->string_or("ErrorMessage", doc->string_or("detail", doc->string_or("error_description")));
    }
    std::string message = "DigiKey API returned HTTP " + std::to_string(response.status);
    if (response.status == 401) message += " (client id/secret rejected or token expired)";
    if (response.status == 403) {
        message += " (access suspended for 10 minutes after exceeding the rate limit, or the app is not "
                   "subscribed to Product Information V4)";
    }
    if (response.status == 429) message += " (rate limit reached; try again later)";
    if (!detail.empty()) message += ": " + detail.substr(0, 200);
    return message;
}

}  // namespace

Result<std::string> parse_token_response(std::string_view json_body) {
    auto doc = json::parse(json_body);
    if (!doc) return std::unexpected(doc.error());
    std::string token = doc->string_or("access_token");
    if (token.empty()) return fail("DigiKey token response has no access_token");
    return token;
}

Result<DigikeySearch> parse_keyword_response(std::string_view json_body) {
    auto doc = json::parse(json_body);
    if (!doc) return std::unexpected(doc.error());
    if (!doc->is_object()) return fail("DigiKey response is not a JSON object");
    return DigikeySearch{.exact = parse_products(*doc, "ExactMatches"), .products = parse_products(*doc, "Products")};
}

const DigikeyProduct* select_product(const DigikeySearch& search, std::string_view part_number) {
    const std::string wanted = lower(part_number);
    if (wanted.empty()) return nullptr;
    for (const auto* list : {&search.exact, &search.products}) {
        for (const DigikeyProduct& product : *list) {
            if (lower(product.manufacturer_part_number) == wanted) return &product;
        }
    }
    return nullptr;
}

std::vector<const DigikeyProduct*> product_choices(const DigikeySearch& search, std::string_view query,
                                                   std::size_t max) {
    const std::string family = lower(query);
    std::vector<const DigikeyProduct*> versions;
    std::vector<const DigikeyProduct*> all;
    std::vector<std::string> seen;
    for (const auto* list : {&search.exact, &search.products}) {
        for (const DigikeyProduct& product : *list) {
            const std::string mpn = lower(product.manufacturer_part_number);
            if (mpn.empty() || std::find(seen.begin(), seen.end(), mpn) != seen.end()) continue;
            seen.push_back(mpn);
            all.push_back(&product);
            if (!family.empty() && mpn.size() > family.size() && mpn.starts_with(family)) versions.push_back(&product);
        }
    }
    std::vector<const DigikeyProduct*>& chosen = versions.empty() ? all : versions;
    if (chosen.size() > max) chosen.resize(max);
    return chosen;
}

std::optional<int> package_pin_count(std::string_view package) {
    for (std::size_t i = 0; i < package.size();) {
        if (!is_digit(package[i])) {
            ++i;
            continue;
        }
        std::size_t end = i;
        while (end < package.size() && is_digit(package[end])) ++end;
        const bool leading = i == 0 && end < package.size() && package[end] == '-';
        const bool after_letters = i > 0 && is_alpha(package[i - 1]);
        if ((leading || after_letters) && end - i <= 4) {
            int value = 0;
            for (std::size_t k = i; k < end; ++k) value = value * 10 + (package[k] - '0');
            if (value > 0) return value;
        }
        i = end;
    }
    return std::nullopt;
}

void apply_digikey_product(Blueprint& bp, const DigikeyProduct& product, std::string_view retrieved_at) {
    const std::string source_id = "s" + std::to_string(bp.sources.size() + 1);
    // The product page link is used exactly as DigiKey returned it.
    bp.sources.push_back(Source{.id = source_id,
                                .url = product.product_url.empty() ? "https://www.digikey.com/" : product.product_url,
                                .page = std::nullopt,
                                .retrieved_at = std::string(retrieved_at)});

    Identity& id = bp.identity;
    if (id.manufacturer.empty()) id.manufacturer = product.manufacturer;
    if (id.type == DeviceType::Unknown) id.type = type_from_category(product.category);
    if (!product.manufacturer_part_number.empty() && lower(id.part_number) == lower(product.manufacturer_part_number)) {
        id.part_number = product.manufacturer_part_number;
    }

    add_spec_if_missing(bp, "Description", product.description, source_id);
    add_spec_if_missing(bp, "Category", product.category, source_id);
    add_spec_if_missing(bp, "Product Status", product.status, source_id);
    for (const DigikeyParameter& param : product.parameters) {
        if (param.value.empty() || param.value == "-" || is_catalogue_parameter(param.name)) continue;
        add_spec_if_missing(bp, param.name, param.value, source_id);
    }

    if (lifecycle_is_risky(product.status)) {
        bp.gotchas.push_back(Gotcha{.text = "Product status (DigiKey): " + product.status +
                                            ". Check availability and a successor before designing in.",
                                    .source_id = source_id});
    }

    if (!product.datasheet_url.empty()) {
        bool known = false;
        for (const Document& doc : bp.documents) known = known || doc.url == product.datasheet_url;
        if (!known) {
            bp.documents.push_back(Document{.kind = DocumentKind::Datasheet,
                                            .title = "Datasheet (linked by DigiKey)",
                                            .url = product.datasheet_url,
                                            .verified = false,
                                            .revision = std::nullopt});
        }
    }
}

DigikeyClient::DigikeyClient(std::string client_id, std::string client_secret, const net::HttpClient& http)
    : client_id_(std::move(client_id)), client_secret_(std::move(client_secret)), http_(http) {}

std::string DigikeyClient::redact(std::string_view text) const {
    std::string out = net::redact_secret(text, client_secret_);
    if (!token_.empty()) out = net::redact_secret(out, token_);
    return out;
}

Result<void> DigikeyClient::ensure_token() const {
    if (!token_.empty()) return {};
    const net::PostRequest request{
        .url = std::string(kTokenEndpoint),
        .body = "client_id=" + net::url_encode(client_id_) + "&client_secret=" + net::url_encode(client_secret_) +
                "&grant_type=client_credentials",
        .content_type = "application/x-www-form-urlencoded",
        .headers = {},
    };
    auto response = http_.post(request);
    if (!response) return fail(redact(response.error().message));
    if (response->status != 200) return fail(redact(error_message(*response)));
    if (response->final_url != request.url) {
        return fail("DigiKey token response came from an unexpected URL: " + response->final_url);
    }
    auto token = parse_token_response(response->body);
    if (!token) return fail(redact(token.error().message));
    token_ = std::move(*token);
    return {};
}

Result<DigikeySearch> DigikeyClient::search(std::string_view keywords) const {
    if (auto ok = ensure_token(); !ok) return std::unexpected(ok.error());
    const net::PostRequest request{
        .url = std::string(kKeywordEndpoint),
        .body = R"({"Keywords":")" + json::escape(keywords) + R"(","Limit":)" + std::to_string(kSearchLimit) + "}",
        .content_type = "application/json",
        .headers = {"Authorization: Bearer " + token_, "X-DIGIKEY-Client-Id: " + client_id_,
                    "X-DIGIKEY-Locale-Site: US", "X-DIGIKEY-Locale-Language: en", "X-DIGIKEY-Locale-Currency: USD"},
    };
    auto response = http_.post(request);
    if (!response) return fail(redact(response.error().message));
    if (response->status != 200) return fail(redact(error_message(*response)));
    if (response->final_url != request.url) {
        return fail("DigiKey response came from an unexpected URL: " + response->final_url);
    }
    auto result = parse_keyword_response(response->body);
    if (!result) return fail(redact(result.error().message));
    return result;
}

}  // namespace bp::sources
