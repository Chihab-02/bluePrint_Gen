#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "blueprint/model.hpp"
#include "blueprint/net/http.hpp"
#include "blueprint/result.hpp"

namespace bp::sources {

// One part from a Mouser search response.
struct MouserPart {
    std::string manufacturer_part_number;
    std::string manufacturer;
    std::string description;
    std::string category;
    std::string datasheet_url;     // often empty
    std::string product_url;
    std::string lifecycle_status;  // often empty
    std::string mouser_part_number;
};

// Parses a Mouser search response body. Fails if the JSON is invalid or the
// response's "Errors" array is non-empty (Mouser reports errors with HTTP 200).
Result<std::vector<MouserPart>> parse_search_response(std::string_view json_body);

// The result whose manufacturer part number equals `part_number`
// (case-insensitive), or nullptr. Mouser's "Exact" search also returns related
// parts (e.g. a dev kit for a chip name), so nothing looser is accepted.
const MouserPart* select_part(const std::vector<MouserPart>& parts, std::string_view part_number);

// The orderable versions of a family name: results whose manufacturer part
// number starts with `part_number` (case-insensitive) and is longer, e.g.
// "nRF52840" -> "NRF52840-QIAA-R7", "nRF52840-DK". One entry per part number,
// in Mouser's order.
std::vector<const MouserPart*> family_versions(const std::vector<MouserPart>& parts, std::string_view part_number);

// Merges distributor data into a Blueprint as a new Source (the public product
// page). Fills identity fields that are still empty, adds Description /
// Category / Lifecycle spec rows, a note for NRND / obsolete / end-of-life
// parts, and the datasheet link (unverified) if Mouser has one.
void apply_mouser_part(Blueprint& blueprint, const MouserPart& part, std::string_view retrieved_at);

// Client for the Mouser Search API (v1).
// Free tier: 30 calls/min, 1000 calls/day, 50 results/call.
// The API only accepts the key as a query parameter, so every error message
// leaving this class has the key removed, and redirects are treated as errors
// (construct the HttpClient with max_redirects = 0).
class MouserClient {
public:
    MouserClient(std::string api_key, const net::HttpClient& http);

    // Exact part-number search. Returns the raw JSON response body.
    Result<std::string> search_part_number(std::string_view part_number) const;

    // search_part_number + parse_search_response.
    Result<std::vector<MouserPart>> search(std::string_view part_number) const;

private:
    std::string api_key_;
    const net::HttpClient& http_;
};

}  // namespace bp::sources
