#pragma once

#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "blueprint/model.hpp"
#include "blueprint/net/http.hpp"
#include "blueprint/result.hpp"

namespace bp::sources {

// Data from the KiCad symbol library (gitlab.com/kicad/libraries/kicad-symbols,
// CC-BY-SA 4.0 with a design exception). The library is downloaded as one
// archive, cached locally and never redistributed.

struct KicadPin {
    std::string number;                    // "14", or a pad label such as "A8"
    std::string name;                      // "~{RESET}/PC6"
    std::string type;                      // "bidirectional", "power_in", ...
    std::vector<std::string> alternates;   // alternate pin functions
};

struct KicadSymbol {
    std::string name;
    std::string extends;                              // parent symbol, empty if none
    std::map<std::string, std::string> properties;    // Footprint, Datasheet, Description, ...
    std::vector<KicadPin> pins;
};

// Parses a .kicad_sym file holding one symbol (the library's per-symbol
// layout). Pins of all units are collected; alternate body styles are skipped.
Result<KicadSymbol> parse_kicad_symbol(std::string_view text);

// Applies the `extends` chain: pins come from the root parent, properties
// from the closest symbol that defines them. Fails on a missing parent or a
// chain longer than 8 (which also catches cycles).
Result<KicadSymbol> resolve_symbol(const KicadSymbol& symbol,
                                   const std::function<const KicadSymbol*(std::string_view)>& lookup);

struct SymbolMatch {
    enum class Kind { None, Exact, Wildcard, Prefix, Ambiguous };
    Kind kind = Kind::None;
    std::string path;                       // "MCU_Nordic.kicad_symdir/nRF52840.kicad_sym"
    std::vector<std::string> candidates;    // symbol names to suggest when nothing is chosen
};

// Finds the symbol for a part number in the index of library paths
// ("<Library>.kicad_symdir/<Symbol>.kicad_sym"). Case-insensitive; a lowercase
// 'x' in a symbol name matches any character ("STM32F103C8Tx"). A symbol name
// that is a prefix of the part number is accepted only when at most 3
// characters remain (ordering suffixes such as "-PU" vs "-P"), choosing the
// longest. Equal-ranked matches are reported as Ambiguous.
SymbolMatch match_symbol(const std::vector<std::string>& index, std::string_view part_number);

// Library and symbol name from an index path.
std::string library_of(std::string_view path);
std::string symbol_of(std::string_view path);

// Package code from a footprint id: "Package_DIP:DIP-28_W7.62mm" -> "DIP28".
std::optional<std::string> package_from_footprint(std::string_view footprint);

// Merges a resolved symbol into a Blueprint as a new Source. The pinout is
// only filled when it is empty; other fields only when they are missing.
// `exact` (exact or wildcard match) allows raising confidence to Medium.
void apply_kicad_symbol(Blueprint& blueprint, const KicadSymbol& symbol, std::string_view library,
                        std::string_view source_url, std::string_view retrieved_at, bool exact);

// Local copy of the KiCad symbol library: one archive plus an index of
// symbol paths, refreshed when older than `max_age`.
class KicadLibrary {
public:
    KicadLibrary(const net::HttpClient& http, std::filesystem::path cache_dir, bool offline,
                 std::chrono::hours max_age = std::chrono::hours(24 * 30));

    // Downloads the archive if it is missing or stale (unless offline; a stale
    // copy is used if the download fails) and loads the index.
    Result<void> open();

    const std::vector<std::string>& index() const { return index_; }
    const std::string& commit() const { return commit_; }

    // Reads one symbol from the archive and resolves its `extends` chain.
    Result<KicadSymbol> load(std::string_view path) const;

    // Web URL of a symbol file at the cached commit.
    std::string source_url(std::string_view path) const;

    // Non-fatal problem from open(), e.g. a failed refresh of a cached copy.
    const std::string& warning() const { return warning_; }

private:
    Result<void> download();
    Result<void> build_index();
    Result<void> read_index();

    const net::HttpClient& http_;
    std::filesystem::path dir_;
    bool offline_;
    std::chrono::hours max_age_;
    std::vector<std::string> index_;
    std::string commit_;
    std::string warning_;
};

}  // namespace bp::sources
