#include <algorithm>
#include <format>
#include <map>
#include <string>

#include "blueprint/resolve/resolve.hpp"
#include "blueprint/sources/digikey.hpp"
#include "blueprint/sources/lifecycle.hpp"

namespace bp::resolve {

namespace {

std::string lower(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

// Case and whitespace do not make two values different.
std::string normalized(std::string_view text) {
    std::string out;
    for (const char c : lower(text)) {
        if (c != ' ' && c != '\t') out += c;
    }
    return out;
}

// Free-text rows that always differ between sources; not compared.
bool is_descriptive(std::string_view name) {
    return name == "Description" || name == "Summary" || name == "Category";
}

bool is_lifecycle(std::string_view name) { return name == "Lifecycle" || name == "Product Status"; }

template <typename T>
void add_unique(std::vector<T>& into, const std::vector<T>& from) {
    for (const T& item : from) {
        if (std::find(into.begin(), into.end(), item) == into.end()) into.push_back(item);
    }
}

// Renumbers a fragment's sources from `next_id` on and re-tags every fact.
std::vector<std::string> renumber(Blueprint& data, int& next_id) {
    std::map<std::string, std::string> ids;
    std::vector<std::string> assigned;
    for (bp::Source& source : data.sources) {
        const std::string id = "s" + std::to_string(next_id++);
        ids[source.id] = id;
        source.id = id;
        assigned.push_back(id);
    }
    const auto retag = [&](std::string& source_id) {
        if (const auto it = ids.find(source_id); it != ids.end()) source_id = it->second;
    };
    for (Spec& spec : data.specs) retag(spec.source_id);
    for (Pin& pin : data.pinout) retag(pin.source_id);
    for (Gotcha& gotcha : data.gotchas) retag(gotcha.source_id);
    retag(data.power.source_id);
    return assigned;
}

bool has_power(const PowerInfo& power) {
    return power.vdd_min_mv || power.vdd_max_mv || power.idd_max_ua || !power.notes.empty();
}

std::string first_source_id(const Blueprint& data) { return data.sources.empty() ? std::string{} : data.sources.front().id; }

}  // namespace

std::string_view to_string(Status status) {
    switch (status) {
        case Status::Used:    return "used";
        case Status::Skipped: return "skipped";
        case Status::NoMatch: return "no match";
        case Status::Refused: return "refused";
        case Status::Failed:  return "failed";
    }
    return "unknown";
}

MergeResult merge(std::string_view query, const Selection& selection, std::vector<MergeInput> inputs) {
    std::stable_sort(inputs.begin(), inputs.end(),
                     [](const MergeInput& a, const MergeInput& b) { return a.kind < b.kind; });

    MergeResult result;
    Blueprint& bp = result.blueprint;
    bp.query = std::string(query);
    std::vector<Gotcha> notes;   // merge notes, added after the sources' own

    // Package check: a library symbol is drawn for one package.
    std::vector<std::pair<std::string, const MergeInput*>> listed;   // package text, distributor
    for (const MergeInput& input : inputs) {
        if (!input.contribution.listed_package.empty()) listed.emplace_back(input.contribution.listed_package, &input);
    }
    std::vector<bool> refused(inputs.size(), false);
    std::vector<std::string> refusal(inputs.size());
    for (std::size_t k = 0; k < inputs.size(); ++k) {
        const Blueprint& data = inputs[k].contribution.data;
        if (inputs[k].kind != SourceKind::Library || data.pinout.empty() || selection.part_number.empty()) continue;
        const auto drawn = data.identity.package ? sources::package_pin_count(*data.identity.package) : std::nullopt;
        for (const auto& [package, distributor] : listed) {
            const auto sold = sources::package_pin_count(package);
            if (drawn && sold && *drawn != *sold) {
                refused[k] = true;
                refusal[k] = std::format("{} is drawn for {}, but {} comes in {}", inputs[k].contribution.detail,
                                         *data.identity.package, selection.part_number, package);
                break;
            }
        }
    }

    int next_id = 1;
    std::vector<std::vector<std::string>> ids(inputs.size());
    for (std::size_t k = 0; k < inputs.size(); ++k) {
        if (!refused[k]) ids[k] = renumber(inputs[k].contribution.data, next_id);
    }

    // Identity: the most trusted input that has each field.
    Identity& id = bp.identity;
    id.part_number = selection.part_number.empty() ? std::string(query) : selection.part_number;
    bool spelled = false;
    for (std::size_t k = 0; k < inputs.size(); ++k) {
        if (refused[k]) continue;
        const Blueprint& data = inputs[k].contribution.data;
        const Identity& from = data.identity;
        if (!spelled && !from.part_number.empty() && lower(from.part_number) == lower(id.part_number)) {
            id.part_number = from.part_number;
            spelled = true;
        }
        if (id.manufacturer.empty()) id.manufacturer = from.manufacturer;
        if (id.family.empty()) id.family = from.family;
        if (id.type == DeviceType::Unknown) id.type = from.type;
        if (!id.flash) id.flash = from.flash;
        if (!id.package) id.package = from.package;
        if (!id.temp_range) id.temp_range = from.temp_range;
    }
    if (!id.package) {
        for (const auto& [package, distributor] : listed) {
            if (!refused[static_cast<std::size_t>(distributor - inputs.data())]) {
                id.package = package;
                break;
            }
        }
    }

    // Specs: first value per name wins; a different value is reported.
    std::map<std::string, std::size_t> spec_index;
    std::vector<std::pair<std::string, std::string>> lifecycle;   // value, source id
    for (std::size_t k = 0; k < inputs.size(); ++k) {
        if (refused[k]) continue;
        for (const Spec& spec : inputs[k].contribution.data.specs) {
            if (is_lifecycle(spec.name)) lifecycle.emplace_back(spec.value, spec.source_id);
            const auto it = spec_index.find(spec.name);
            if (it == spec_index.end()) {
                spec_index[spec.name] = bp.specs.size();
                bp.specs.push_back(spec);
                continue;
            }
            const Spec& kept = bp.specs[it->second];
            if (is_descriptive(spec.name) || normalized(kept.value) == normalized(spec.value)) continue;
            notes.push_back(Gotcha{.text = std::format("Sources disagree on {}: {} [{}] vs {} [{}].", spec.name,
                                                       kept.value, kept.source_id, spec.value, spec.source_id),
                                   .source_id = spec.source_id});
        }
    }
    const auto risky = std::find_if(lifecycle.begin(), lifecycle.end(),
                                    [](const auto& entry) { return sources::lifecycle_is_risky(entry.first); });
    const auto safe = std::find_if(lifecycle.begin(), lifecycle.end(),
                                   [](const auto& entry) { return !sources::lifecycle_is_risky(entry.first); });
    if (risky != lifecycle.end() && safe != lifecycle.end()) {
        notes.push_back(Gotcha{.text = std::format("Sources disagree on the lifecycle: {} [{}] vs {} [{}]. Check with "
                                                   "the manufacturer before designing in.",
                                                   safe->first, safe->second, risky->first, risky->second),
                               .source_id = risky->second});
    }

    // Pinout, power: the most trusted input that has them.
    std::size_t pin_input = inputs.size();
    for (std::size_t k = 0; k < inputs.size(); ++k) {
        if (refused[k]) continue;
        const Blueprint& data = inputs[k].contribution.data;
        if (bp.pinout.empty() && !data.pinout.empty()) {
            bp.pinout = data.pinout;
            pin_input = k;
        }
        if (!has_power(bp.power) && has_power(data.power)) bp.power = data.power;
    }

    // Everything else is united.
    for (std::size_t k = 0; k < inputs.size(); ++k) {
        if (refused[k]) continue;
        const Blueprint& data = inputs[k].contribution.data;
        bp.sources.insert(bp.sources.end(), data.sources.begin(), data.sources.end());
        add_unique(bp.interfaces, data.interfaces);
        add_unique(bp.tooling.ide, data.tooling.ide);
        add_unique(bp.tooling.sdk, data.tooling.sdk);
        add_unique(bp.tooling.debug, data.tooling.debug);
        add_unique(bp.tooling.programmers, data.tooling.programmers);
        for (const Document& doc : data.documents) {
            const bool known = std::any_of(bp.documents.begin(), bp.documents.end(),
                                           [&](const Document& d) { return d.url == doc.url; });
            if (!known) bp.documents.push_back(doc);
        }
        for (const Gotcha& gotcha : data.gotchas) {
            const bool known = std::any_of(bp.gotchas.begin(), bp.gotchas.end(),
                                           [&](const Gotcha& g) { return g.text == gotcha.text; });
            if (!known) bp.gotchas.push_back(gotcha);
        }
        bp.confidence = std::max(bp.confidence, data.confidence);
    }

    // Notes about where the pinout came from.
    for (std::size_t k = 0; k < inputs.size(); ++k) {
        if (!refused[k]) continue;
        const std::string distributor_id = listed.empty() ? std::string{} : first_source_id(listed.front().second->contribution.data);
        notes.push_back(Gotcha{.text = "No pinout: " + refusal[k] + ". Use the datasheet pin table for this package.",
                               .source_id = distributor_id});
    }
    if (pin_input < inputs.size() && inputs[pin_input].kind == SourceKind::Library) {
        const Blueprint& data = inputs[pin_input].contribution.data;
        const std::string package = data.identity.package.value_or("its package");
        const std::string pins_id = first_source_id(data);
        if (selection.picked) {
            const std::string check =
                listed.empty() ? std::format("check in the datasheet that {} uses this package", selection.part_number)
                               : std::format("{} is listed as {}: pin counts match", selection.part_number,
                                             listed.front().first);
            notes.push_back(Gotcha{.text = std::format("Pinout is from a generic library symbol ({}); {}.", package, check),
                                   .source_id = pins_id});
        } else if (selection.part_number.empty() && selection.several_packages) {
            notes.push_back(Gotcha{.text = std::format("{} is sold in packages with different pin counts; this pinout "
                                                       "is for {}. Give a full part number to check it.",
                                                       query, package),
                                   .source_id = pins_id});
        }
    }
    bp.gotchas.insert(bp.gotchas.end(), notes.begin(), notes.end());

    for (std::size_t k = 0; k < inputs.size(); ++k) {
        result.outcomes.push_back(SourceReport{.source = inputs[k].source,
                                               .status = refused[k] ? Status::Refused : Status::Used,
                                               .detail = refused[k] ? refusal[k] : inputs[k].contribution.detail,
                                               .source_ids = ids[k]});
    }
    return result;
}

}  // namespace bp::resolve
