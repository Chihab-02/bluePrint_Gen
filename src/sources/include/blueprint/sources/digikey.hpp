#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "blueprint/model.hpp"
#include "blueprint/net/http.hpp"
#include "blueprint/result.hpp"

namespace bp::sources {

// One "ParameterText: ValueText" row of a DigiKey product, kept verbatim.
struct DigikeyParameter {
    std::string name;
    std::string value;
};

// One product from a DigiKey Product Information v4 response.
struct DigikeyProduct {
    std::string manufacturer_part_number;
    std::string manufacturer;
    std::string description;        // DetailedDescription, else ProductDescription
    std::string category;           // most specific category name
    std::string status;             // ProductStatus, e.g. "Active", "Obsolete"
    std::string datasheet_url;      // absolute (protocol-relative links get https:)
    std::string product_url;        // DigiKey product page, unmodified
    std::string package;            // "Supplier Device Package", else "Package / Case"
    std::vector<DigikeyParameter> parameters;
};

struct DigikeySearch {
    std::vector<DigikeyProduct> exact;      // "ExactMatches"
    std::vector<DigikeyProduct> products;   // "Products", in DigiKey's relevance order
};

// The access token from an OAuth2 token response.
Result<std::string> parse_token_response(std::string_view json_body);

// Parses a KeywordSearch response.
Result<DigikeySearch> parse_keyword_response(std::string_view json_body);

// The product whose manufacturer part number equals `part_number`
// (case-insensitive), or nullptr.
const DigikeyProduct* select_product(const DigikeySearch& search, std::string_view part_number);

// Products to offer when there is no exact match: the versions whose part
// number starts with `query` if there are any (a family name such as
// "nRF52840"), otherwise every product in relevance order (a name sold under
// another code, such as "RP2040"). One entry per part number, at most `max`.
std::vector<const DigikeyProduct*> product_choices(const DigikeySearch& search, std::string_view query,
                                                   std::size_t max);

// Pin count encoded in a package name: "56-QFN (7x7)" -> 56, "94-WLCSP" -> 94,
// "QFN56" -> 56, "AQFN73" -> 73. Empty if there is none.
std::optional<int> package_pin_count(std::string_view package);

// Merges a DigiKey product into a Blueprint as a new Source (its DigiKey
// product page). Every value is kept as DigiKey wrote it and tagged with that
// source: identity fields that are still empty, Description / Category /
// Product Status rows, one spec row per parameter, a note for risky
// lifecycle states, and the datasheet link (unverified).
void apply_digikey_product(Blueprint& blueprint, const DigikeyProduct& product, std::string_view retrieved_at);

// Client for the DigiKey Product Information v4 API (OAuth2 client
// credentials). The client secret and the access token never appear in
// returned errors; redirects are treated as errors (construct the HttpClient
// with max_redirects = 0). Results are not stored on disk.
class DigikeyClient {
public:
    DigikeyClient(std::string client_id, std::string client_secret, const net::HttpClient& http);

    Result<DigikeySearch> search(std::string_view keywords) const;

private:
    Result<void> ensure_token() const;
    std::string redact(std::string_view text) const;

    std::string client_id_;
    std::string client_secret_;
    const net::HttpClient& http_;
    mutable std::string token_;   // valid for ~10 minutes; one run needs one
};

}  // namespace bp::sources
