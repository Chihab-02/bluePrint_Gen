#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "blueprint/model.hpp"
#include "blueprint/result.hpp"

namespace bp::resolve {

// Trust order when sources disagree: the manufacturer's own data first, then
// distributors, then community libraries.
enum class SourceKind { Vendor, Distributor, Library };

// An orderable part a source offers when the query is not an exact part number.
struct Candidate {
    std::string part_number;
    std::string label;     // category, package
    std::string package;   // as the source lists it ("56-QFN (7x7)"); may be empty
};

struct Identification {
    std::optional<std::string> exact;    // the query is this part (in the source's spelling)
    std::vector<Candidate> candidates;   // otherwise, the parts it may mean
};

struct LookupRequest {
    std::string query;         // what the user typed
    std::string part_number;   // the identified orderable part; empty if none
};

// What one source knows: a Blueprint fragment whose facts are tagged with the
// fragment's own Source records. Ids are renumbered when fragments are merged.
struct Contribution {
    Blueprint data;
    std::string listed_package;   // package as a distributor lists it, for the pin-count check
    std::string detail;           // what was used, for the run report
};

struct LookupResult {
    std::optional<Contribution> contribution;   // empty: nothing for this part
    std::string detail;                         // why not, when empty (may be blank)
};

// One data source. Implementations own their clients and may keep results
// between identify() and lookup() to avoid repeated requests.
class Source {
public:
    virtual ~Source() = default;

    virtual std::string_view name() const = 0;
    virtual SourceKind kind() const = 0;

    // Empty when the source can be used; otherwise the reason it cannot
    // ("MOUSER_API_KEY not set", "offline mode").
    virtual std::string unavailable_reason() const { return {}; }

    // Sources that know orderable part numbers resolve the query first.
    virtual bool identifies() const { return false; }
    virtual Result<Identification> identify(std::string_view query);

    virtual Result<LookupResult> lookup(const LookupRequest& request) = 0;
};

// Asks the user which candidate the query means (terminal prompt, dialog, test script).
class Chooser {
public:
    virtual ~Chooser() = default;
    // Index into `candidates`, or empty to choose none.
    virtual std::optional<std::size_t> choose(std::string_view source, std::string_view query,
                                              const std::vector<Candidate>& candidates) = 0;
};

// The part a run settled on.
struct Selection {
    std::string part_number;          // empty: no source identified one
    std::string identified_by;        // source name
    bool picked = false;              // chosen by the user from candidates
    bool several_packages = false;    // the offered candidates differ in pin count
};

enum class Status { Used, Skipped, NoMatch, Refused, Failed };
std::string_view to_string(Status status);

struct SourceReport {
    std::string source;
    Status status = Status::NoMatch;
    std::string detail;                    // what was used, or why not
    std::vector<std::string> source_ids;   // its records in the blueprint ("s2")
};

// ---------------------------------------------------------------------------
// Merge stage (pure)
// ---------------------------------------------------------------------------
struct MergeInput {
    std::string source;
    SourceKind kind = SourceKind::Library;
    Contribution contribution;
};

struct MergeResult {
    Blueprint blueprint;
    std::vector<SourceReport> outcomes;   // one per input: Used or Refused
};

// Combines contributions into one blueprint:
//  - inputs are taken in trust order (Vendor, Distributor, Library; stable);
//  - a Library pinout is refused when its package pin count differs from a
//    package a distributor lists for the selected part;
//  - source ids are renumbered s1, s2, ... and every fact is re-tagged;
//  - identity fields and the pinout come from the most trusted input that has them;
//  - specs keep the first value per name; differing values (and lifecycle
//    states that disagree) are kept and reported as notes;
//  - documents, interfaces, tooling and notes are united without duplicates.
MergeResult merge(std::string_view query, const Selection& selection, std::vector<MergeInput> inputs);

// ---------------------------------------------------------------------------
// Resolver: identify -> gather -> merge
// ---------------------------------------------------------------------------
struct Resolution {
    Blueprint blueprint;
    Selection selection;
    std::vector<SourceReport> report;   // one entry per registered source, in registration order
};

class Resolver {
public:
    void add(std::unique_ptr<Source> source);

    // Identify: the identifying sources are asked in registration order; the
    // first exact match wins, otherwise the first candidate list is offered to
    // `chooser` once. Gather: every available source is asked for the selected
    // part, Vendor first; Library sources are skipped when a pinout is already
    // known. Merge: see merge(). A failing source never stops the others.
    Resolution resolve(std::string_view query, Chooser& chooser);

private:
    std::vector<std::unique_ptr<Source>> sources_;
};

}  // namespace bp::resolve
