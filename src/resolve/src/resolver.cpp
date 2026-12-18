#include <algorithm>

#include "blueprint/resolve/resolve.hpp"
#include "blueprint/sources/digikey.hpp"

namespace bp::resolve {

Result<Identification> Source::identify(std::string_view query) {
    static_cast<void>(query);
    return Identification{};
}

void Resolver::add(std::unique_ptr<Source> source) { sources_.push_back(std::move(source)); }

namespace {

bool several_pin_counts(const std::vector<Candidate>& candidates) {
    std::optional<int> first;
    for (const Candidate& candidate : candidates) {
        const auto pins = sources::package_pin_count(candidate.package);
        if (!pins) continue;
        if (!first) first = pins;
        else if (*first != *pins) return true;
    }
    return false;
}

}  // namespace

Resolution Resolver::resolve(std::string_view query, Chooser& chooser) {
    Resolution resolution;
    std::vector<SourceReport>& report = resolution.report;
    std::vector<bool> available(sources_.size(), true);
    for (const auto& source : sources_) report.push_back(SourceReport{.source = std::string(source->name()),
                                                                      .status = Status::NoMatch,
                                                                      .detail = {},
                                                                      .source_ids = {}});
    for (std::size_t k = 0; k < sources_.size(); ++k) {
        if (std::string reason = sources_[k]->unavailable_reason(); !reason.empty()) {
            available[k] = false;
            report[k].status = Status::Skipped;
            report[k].detail = std::move(reason);
        }
    }

    // 1. Identify: which orderable part does the query mean?
    Selection& selection = resolution.selection;
    bool offered = false;
    for (std::size_t k = 0; k < sources_.size() && selection.part_number.empty(); ++k) {
        Source& source = *sources_[k];
        if (!available[k] || !source.identifies()) continue;
        auto identification = source.identify(query);
        if (!identification) {
            available[k] = false;
            report[k].status = Status::Failed;
            report[k].detail = identification.error().message;
            continue;
        }
        if (identification->exact) {
            selection.part_number = *identification->exact;
            selection.identified_by = std::string(source.name());
        } else if (!identification->candidates.empty() && !offered) {
            offered = true;
            selection.several_packages = several_pin_counts(identification->candidates);
            const auto index = chooser.choose(source.name(), query, identification->candidates);
            if (index && *index < identification->candidates.size()) {
                selection.part_number = identification->candidates[*index].part_number;
                selection.identified_by = std::string(source.name());
                selection.picked = true;
            }
        }
    }

    // 2. Gather, most trusted kind first so library pins are only fetched when needed.
    std::vector<std::size_t> order(sources_.size());
    for (std::size_t k = 0; k < order.size(); ++k) order[k] = k;
    std::stable_sort(order.begin(), order.end(),
                     [&](std::size_t a, std::size_t b) { return sources_[a]->kind() < sources_[b]->kind(); });

    const LookupRequest request{.query = std::string(query), .part_number = selection.part_number};
    std::vector<MergeInput> inputs;
    std::string pins_from;
    for (const std::size_t k : order) {
        Source& source = *sources_[k];
        if (!available[k]) continue;
        if (source.kind() == SourceKind::Library && !pins_from.empty()) {
            report[k].status = Status::Skipped;
            report[k].detail = "pinout already provided by " + pins_from;
            continue;
        }
        auto result = source.lookup(request);
        if (!result) {
            report[k].status = Status::Failed;
            report[k].detail = result.error().message;
            continue;
        }
        if (!result->contribution) {
            report[k].status = Status::NoMatch;
            report[k].detail = std::move(result->detail);
            continue;
        }
        if (pins_from.empty() && source.kind() != SourceKind::Library && !result->contribution->data.pinout.empty()) {
            pins_from = std::string(source.name());
        }
        inputs.push_back(MergeInput{.source = std::string(source.name()),
                                    .kind = source.kind(),
                                    .contribution = std::move(*result->contribution)});
    }

    // 3. Merge.
    MergeResult merged = merge(query, selection, std::move(inputs));
    resolution.blueprint = std::move(merged.blueprint);
    for (SourceReport& outcome : merged.outcomes) {
        for (std::size_t k = 0; k < report.size(); ++k) {
            if (report[k].source == outcome.source) {
                report[k] = std::move(outcome);
                break;
            }
        }
    }
    return resolution;
}

}  // namespace bp::resolve
