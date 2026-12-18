#include "blueprint/resolve/default_sources.hpp"

#include <chrono>
#include <format>

#include "blueprint/net/http.hpp"
#include "blueprint/sample.hpp"
#include "blueprint/sources/digikey.hpp"
#include "blueprint/sources/kicad.hpp"
#include "blueprint/sources/mouser.hpp"
#include "blueprint/sources/st_pin_data.hpp"

namespace bp::resolve {

namespace {

std::string lower(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

// The part to look up: the identified one, else what the user typed.
const std::string& wanted(const LookupRequest& request) {
    return request.part_number.empty() ? request.query : request.part_number;
}

// A fragment that starts from the looked-up part, so sources can adopt its spelling.
Blueprint fragment_for(std::string_view part_number) {
    Blueprint data;
    data.identity.part_number = std::string(part_number);
    return data;
}

std::string join_label(std::string_view first, std::string_view second) {
    if (first.empty()) return std::string(second);
    if (second.empty()) return std::string(first);
    return std::string(first) + "  ·  " + std::string(second);
}

// ---------------------------------------------------------------------------
class SampleSource final : public Source {
public:
    std::string_view name() const override { return "Built-in sample"; }
    SourceKind kind() const override { return SourceKind::Vendor; }

    Result<LookupResult> lookup(const LookupRequest& request) override {
        Blueprint sample = make_sample_blueprint();
        if (lower(request.query) != lower(sample.query)) return LookupResult{};
        return LookupResult{.contribution = Contribution{.data = std::move(sample),
                                                         .listed_package = {},
                                                         .detail = "hand-written reference data"},
                            .detail = {}};
    }
};

// ---------------------------------------------------------------------------
class StSource final : public Source {
public:
    explicit StSource(const Settings& settings) : settings_(settings) {}

    std::string_view name() const override { return "ST pin data"; }
    SourceKind kind() const override { return SourceKind::Vendor; }
    std::string unavailable_reason() const override { return settings_.offline ? "offline mode" : ""; }

    Result<LookupResult> lookup(const LookupRequest& request) override {
        const std::string& part = lower(wanted(request)).starts_with("stm32") ? wanted(request) : request.query;
        if (!lower(part).starts_with("stm32")) return LookupResult{};
        const sources::StPinDataClient client(http_);
        auto mcu = client.fetch(part);
        if (!mcu) return std::unexpected(mcu.error());
        Contribution contribution{.data = fragment_for(part),
                                  .listed_package = {},
                                  .detail = std::format("{} ({} pins)", mcu->ref_name, mcu->pins.size())};
        sources::apply_st_mcu(contribution.data, *mcu, settings_.today);
        return LookupResult{.contribution = std::move(contribution), .detail = {}};
    }

private:
    Settings settings_;
    net::HttpClient http_;
};

// ---------------------------------------------------------------------------
class DigikeySource final : public Source {
public:
    explicit DigikeySource(const Settings& settings)
        : settings_(settings),
          http_(net::HttpOptions{.max_redirects = 0}),
          client_(settings.digikey_client_id.value_or(""), settings.digikey_client_secret.value_or(""), http_) {}

    std::string_view name() const override { return "DigiKey"; }
    SourceKind kind() const override { return SourceKind::Distributor; }
    bool identifies() const override { return true; }
    std::string unavailable_reason() const override {
        if (settings_.offline) return "offline mode";
        if (!settings_.digikey_client_id || !settings_.digikey_client_secret) {
            return "DIGIKEY_CLIENT_ID / DIGIKEY_CLIENT_SECRET not set";
        }
        return {};
    }

    Result<Identification> identify(std::string_view query) override {
        if (auto ok = search(query); !ok) return std::unexpected(ok.error());
        Identification identification;
        if (const auto* product = sources::select_product(last_, query)) {
            identification.exact = product->manufacturer_part_number;
            return identification;
        }
        for (const auto* product : sources::product_choices(last_, query, 20)) {
            identification.candidates.push_back(Candidate{.part_number = product->manufacturer_part_number,
                                                          .label = join_label(product->category, product->package),
                                                          .package = product->package});
        }
        return identification;
    }

    Result<LookupResult> lookup(const LookupRequest& request) override {
        const std::string& part = wanted(request);
        const sources::DigikeyProduct* product = searched_ ? sources::select_product(last_, part) : nullptr;
        if (product == nullptr) {
            if (auto ok = search(part); !ok) return std::unexpected(ok.error());
            product = sources::select_product(last_, part);
        }
        if (product == nullptr) return LookupResult{.contribution = std::nullopt, .detail = "no exact match for " + part};
        Contribution contribution{
            .data = fragment_for(part),
            .listed_package = product->package,
            .detail = std::format("{} ({})", product->manufacturer_part_number, product->manufacturer)};
        sources::apply_digikey_product(contribution.data, *product, settings_.today);
        return LookupResult{.contribution = std::move(contribution), .detail = {}};
    }

private:
    Result<void> search(std::string_view keywords) {
        auto result = client_.search(keywords);
        if (!result) return std::unexpected(result.error());
        last_ = std::move(*result);
        searched_ = true;
        return {};
    }

    Settings settings_;
    net::HttpClient http_;
    sources::DigikeyClient client_;
    sources::DigikeySearch last_;   // reused between identify() and lookup(): one request per run
    bool searched_ = false;
};

// ---------------------------------------------------------------------------
class MouserSource final : public Source {
public:
    explicit MouserSource(const Settings& settings)
        : settings_(settings),
          http_(net::HttpOptions{.max_redirects = 0}),
          client_(settings.mouser_api_key.value_or(""), http_) {}

    std::string_view name() const override { return "Mouser"; }
    SourceKind kind() const override { return SourceKind::Distributor; }
    bool identifies() const override { return true; }
    std::string unavailable_reason() const override {
        if (settings_.offline) return "offline mode";
        if (!settings_.mouser_api_key) return "MOUSER_API_KEY not set";
        return {};
    }

    Result<Identification> identify(std::string_view query) override {
        if (auto ok = search(query); !ok) return std::unexpected(ok.error());
        Identification identification;
        if (const auto* part = sources::select_part(last_, query)) {
            identification.exact = part->manufacturer_part_number;
            return identification;
        }
        const auto versions = sources::family_versions(last_, query);
        for (std::size_t k = 0; k < versions.size() && k < 20; ++k) {
            identification.candidates.push_back(
                Candidate{.part_number = versions[k]->manufacturer_part_number,
                          .label = versions[k]->category.empty() ? versions[k]->description : versions[k]->category,
                          .package = {}});
        }
        return identification;
    }

    Result<LookupResult> lookup(const LookupRequest& request) override {
        const std::string& part = wanted(request);
        const sources::MouserPart* found = searched_ ? sources::select_part(last_, part) : nullptr;
        if (found == nullptr) {
            if (auto ok = search(part); !ok) return std::unexpected(ok.error());
            found = sources::select_part(last_, part);
        }
        if (found == nullptr) return LookupResult{.contribution = std::nullopt, .detail = "no exact match for " + part};
        Contribution contribution{.data = fragment_for(part),
                                  .listed_package = {},
                                  .detail = std::format("{} ({})", found->manufacturer_part_number, found->manufacturer)};
        sources::apply_mouser_part(contribution.data, *found, settings_.today);
        return LookupResult{.contribution = std::move(contribution), .detail = {}};
    }

private:
    Result<void> search(std::string_view part_number) {
        auto result = client_.search(part_number);
        if (!result) return std::unexpected(result.error());
        last_ = std::move(*result);
        searched_ = true;
        return {};
    }

    Settings settings_;
    net::HttpClient http_;
    sources::MouserClient client_;
    std::vector<sources::MouserPart> last_;
    bool searched_ = false;
};

// ---------------------------------------------------------------------------
class KicadSource final : public Source {
public:
    explicit KicadSource(const Settings& settings)
        : settings_(settings),
          http_(net::HttpOptions{.connect_timeout = std::chrono::seconds(10),
                                 .total_timeout = std::chrono::seconds(180),
                                 .max_redirects = 5}),
          library_(http_, settings.cache_dir, settings.offline) {}

    std::string_view name() const override { return "KiCad symbols"; }
    SourceKind kind() const override { return SourceKind::Library; }

    Result<LookupResult> lookup(const LookupRequest& request) override {
        if (auto ok = library_.open(); !ok) return std::unexpected(ok.error());

        using Kind = sources::SymbolMatch::Kind;
        auto match = sources::match_symbol(library_.index(), request.query);
        if ((match.kind == Kind::None || match.kind == Kind::Ambiguous) && !request.part_number.empty()) {
            if (auto by_part = sources::match_symbol(library_.index(), request.part_number); by_part.kind != Kind::None) {
                match = std::move(by_part);
            }
        }
        if (match.kind == Kind::None || match.kind == Kind::Ambiguous) {
            std::string detail = (match.kind == Kind::None ? "no symbol for " : "ambiguous symbol for ") + request.query;
            if (!match.candidates.empty()) {
                detail += "; candidates:";
                for (const auto& candidate : match.candidates) detail += ' ' + candidate;
            }
            return LookupResult{.contribution = std::nullopt, .detail = std::move(detail)};
        }

        auto symbol = library_.load(match.path);
        if (!symbol) return std::unexpected(symbol.error());
        const bool exact = match.kind == Kind::Exact || match.kind == Kind::Wildcard;
        Contribution contribution{
            .data = fragment_for(wanted(request)),
            .listed_package = {},
            .detail = std::format("{}/{} ({} pins{})", sources::library_of(match.path), symbol->name,
                                  symbol->pins.size(), exact ? "" : ", matched by prefix")};
        if (!library_.warning().empty()) contribution.detail += "; " + library_.warning();
        sources::apply_kicad_symbol(contribution.data, *symbol, sources::library_of(match.path),
                                    library_.source_url(match.path), settings_.today, exact);
        return LookupResult{.contribution = std::move(contribution), .detail = {}};
    }

private:
    Settings settings_;
    net::HttpClient http_;
    sources::KicadLibrary library_;
};

}  // namespace

std::vector<std::unique_ptr<Source>> make_default_sources(const Settings& settings) {
    std::vector<std::unique_ptr<Source>> sources;
    sources.push_back(std::make_unique<StSource>(settings));
    sources.push_back(std::make_unique<SampleSource>());   // hand-written; real vendor data wins
    sources.push_back(std::make_unique<DigikeySource>(settings));
    sources.push_back(std::make_unique<MouserSource>(settings));
    sources.push_back(std::make_unique<KicadSource>(settings));
    return sources;
}

}  // namespace bp::resolve
