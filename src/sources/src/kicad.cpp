#include "blueprint/sources/kicad.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <set>

#include "blueprint/archive/archive.hpp"
#include "blueprint/sexpr/sexpr.hpp"

namespace bp::sources {

namespace {

constexpr std::string_view kArchiveUrl =
    "https://gitlab.com/kicad/libraries/kicad-symbols/-/archive/master/kicad-symbols-master.tar.gz";
constexpr std::string_view kBlobBase = "https://gitlab.com/kicad/libraries/kicad-symbols/-/blob/";
constexpr std::string_view kLibrarySuffix = ".kicad_symdir";
constexpr std::string_view kSymbolSuffix = ".kicad_sym";
constexpr std::uint64_t kMaxUnpacked = std::uint64_t{1} << 30;
constexpr std::size_t kMaxPrefixRemainder = 3;
constexpr int kMaxExtendsDepth = 8;

char lower(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }
char upper(char c) { return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c; }
bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

std::string to_upper(std::string_view text) {
    std::string out(text);
    for (char& c : out) c = upper(c);
    return out;
}

bool iequals(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (lower(a[i]) != lower(b[i])) return false;
    }
    return true;
}

bool istarts_with(std::string_view text, std::string_view prefix) {
    return text.size() >= prefix.size() && iequals(text.substr(0, prefix.size()), prefix);
}

// ---------------------------------------------------------------------------
// Files
// ---------------------------------------------------------------------------
Result<std::string> read_file(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return fail("cannot open " + path.string());
    std::string data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (file.bad()) return fail("cannot read " + path.string());
    return data;
}

// Writes to "<path>.part" first, then renames, so a crash never leaves a
// truncated file under the final name.
Result<void> write_file_atomic(const std::filesystem::path& path, std::string_view data) {
    std::filesystem::path part = path;
    part += ".part";
    {
        std::ofstream file(part, std::ios::binary | std::ios::trunc);
        file.write(data.data(), static_cast<std::streamsize>(data.size()));
        if (!file.flush()) return fail("cannot write " + part.string());
    }
    std::error_code ec;
    std::filesystem::rename(part, path, ec);
    if (ec) return fail("cannot replace " + path.string() + ": " + ec.message());
    return {};
}

// "kicad-symbols-master/MCU_Nordic.kicad_symdir/nRF52840.kicad_sym" ->
// "MCU_Nordic.kicad_symdir/nRF52840.kicad_sym"; empty for anything else.
std::string index_path(std::string_view archive_path) {
    const auto top = archive_path.find('/');
    if (top == std::string_view::npos) return {};
    const std::string_view rest = archive_path.substr(top + 1);
    const auto slash = rest.find('/');
    if (slash == std::string_view::npos || rest.find('/', slash + 1) != std::string_view::npos) return {};
    if (!rest.substr(0, slash).ends_with(kLibrarySuffix) || !rest.ends_with(kSymbolSuffix)) return {};
    return std::string(rest);
}

// ---------------------------------------------------------------------------
// Pin mapping
// ---------------------------------------------------------------------------

// KiCad text markup: "~{RESET}" (overbar, active low) -> "nRESET", "{slash}" -> "/".
std::string clean_name(std::string text) {
    for (std::size_t pos; (pos = text.find("{slash}")) != std::string::npos;) text.replace(pos, 7, "/");
    for (std::size_t pos; (pos = text.find("~{")) != std::string::npos;) {
        const auto close = text.find('}', pos);
        if (close == std::string::npos) {
            text.erase(pos, 2);
            continue;
        }
        text = text.substr(0, pos) + "n" + text.substr(pos + 2, close - pos - 2) + text.substr(close + 1);
    }
    return text;
}

std::vector<std::string> split_functions(std::string_view name) {
    std::vector<std::string> tokens;
    std::size_t start = 0;
    while (start <= name.size()) {
        auto end = name.find('/', start);
        if (end == std::string_view::npos) end = name.size();
        std::string token = clean_name(std::string(name.substr(start, end - start)));
        if (!token.empty()) tokens.push_back(std::move(token));
        start = end + 1;
    }
    return tokens;
}

bool all_digits(std::string_view text) {
    return !text.empty() && std::all_of(text.begin(), text.end(), is_digit);
}

// GPIO port pins: PB0, PC13, P0.31, P1_15, RA0 (PIC), GPIO5, GPIO_5, IO4.
bool is_gpio(std::string_view t) {
    const std::string u = to_upper(t);
    const std::string_view s = u;
    if (s.size() >= 3 && s.size() <= 4 && s[0] == 'P' && is_alpha(s[1]) && all_digits(s.substr(2))) return true;
    if (s.size() >= 3 && s.size() <= 4 && s[0] == 'R' && s[1] >= 'A' && s[1] <= 'K' && all_digits(s.substr(2)))
        return true;
    if (s.size() >= 4 && s[0] == 'P' && is_digit(s[1])) {
        const auto sep = s.find_first_of("._");
        if (sep != std::string_view::npos && all_digits(s.substr(1, sep - 1)) && all_digits(s.substr(sep + 1)))
            return true;
    }
    if (s.starts_with("GPIO_") && all_digits(s.substr(5))) return true;
    if (s.starts_with("GPIO") && all_digits(s.substr(4))) return true;
    if (s.starts_with("IO") && all_digits(s.substr(2))) return true;
    return false;
}

bool is_power_name(std::string_view t) {
    const std::string u = to_upper(t);
    for (const std::string_view prefix : {"VDD", "VCC", "VSS", "GND", "AVCC", "AVDD", "AVSS", "AGND", "DGND",
                                          "DVDD", "DVCC", "IOVDD", "VBAT", "DEC", "VCORE", "VREG"}) {
        if (u.starts_with(prefix)) return true;
    }
    return u == "3V3" || u == "5V" || u == "V3" || u == "VIN" || u == "VBUS";
}

bool is_control_name(std::string_view t) {
    const std::string u = to_upper(t);
    if (u.find("RESET") != std::string::npos || u.find("BOOT") != std::string::npos) return true;
    for (const std::string_view name : {"RST", "NRST", "RSTN", "RUN", "EN", "CHIP_EN", "CHIP_PU", "PROG", "MCLR",
                                        "NMCLR"}) {
        if (u == name) return true;
    }
    return false;
}

PinKind pin_kind(const KicadPin& pin, const std::vector<std::string>& tokens) {
    if (pin.type == "power_in" || pin.type == "power_out") return PinKind::Power;
    if (std::any_of(tokens.begin(), tokens.end(), [](const std::string& t) { return is_control_name(t); }))
        return PinKind::Control;
    if (!tokens.empty() && std::all_of(tokens.begin(), tokens.end(), [](const std::string& t) {
            return is_power_name(t);
        })) {
        return PinKind::Power;
    }
    if (pin.type == "no_connect") return PinKind::Other;
    for (const std::string_view io : {"bidirectional", "input", "output", "tri_state", "open_collector",
                                      "open_emitter"}) {
        if (pin.type == io) return PinKind::Io;
    }
    return PinKind::Other;
}

Pin map_pin(const KicadPin& kicad, const std::string& source_id) {
    const std::vector<std::string> tokens = split_functions(kicad.name);
    Pin pin;
    const auto gpio = std::find_if(tokens.begin(), tokens.end(), [](const std::string& t) { return is_gpio(t); });
    pin.name = gpio != tokens.end() ? *gpio : (tokens.empty() ? kicad.number : tokens.front());

    auto add = [&](const std::string& function) {
        if (!function.empty() && std::find(pin.functions.begin(), pin.functions.end(), function) == pin.functions.end())
            pin.functions.push_back(function);
    };
    add(pin.name);
    for (const std::string& token : tokens) add(token);
    for (const std::string& alternate : kicad.alternates) add(clean_name(alternate));

    if (all_digits(kicad.number) && kicad.number.size() <= 6) {
        int number = 0;
        std::from_chars(kicad.number.data(), kicad.number.data() + kicad.number.size(), number);
        pin.number = number;
    } else if (!kicad.number.empty()) {
        pin.pad = kicad.number;
    }
    pin.source_id = source_id;
    pin.kind = pin_kind(kicad, tokens);
    return pin;
}

DeviceType type_from_library(std::string_view library) {
    if (library == "MCU_Module" || library == "RF_Module") return DeviceType::Module;
    if (library.starts_with("MCU_")) return DeviceType::Mcu;
    if (library.starts_with("CPU_")) return DeviceType::SoC;
    if (library.starts_with("Sensor")) return DeviceType::Sensor;
    if (library == "Device" || library.starts_with("Connector") || library.starts_with("Mechanical") ||
        library.starts_with("power") || library.starts_with("Switch")) {
        return DeviceType::Unknown;
    }
    return DeviceType::Ic;
}

// ---------------------------------------------------------------------------
// Matching
// ---------------------------------------------------------------------------
struct Compare {
    bool matches = false;
    bool wildcard = false;
};

// Compares `symbol` with the first symbol.size() characters of `part`.
Compare compare_prefix(std::string_view symbol, std::string_view part) {
    Compare result;
    if (part.size() < symbol.size()) return result;
    for (std::size_t i = 0; i < symbol.size(); ++i) {
        const char s = symbol[i], p = part[i];
        if (lower(s) == lower(p)) continue;
        if (s == 'x') {
            result.wildcard = true;
            continue;
        }
        return result;
    }
    result.matches = true;
    return result;
}

std::string display_name(std::string_view path) { return library_of(path) + "/" + symbol_of(path); }

}  // namespace

// ---------------------------------------------------------------------------
// Parsing
// ---------------------------------------------------------------------------
Result<KicadSymbol> parse_kicad_symbol(std::string_view text) {
    auto root = sexpr::parse(text);
    if (!root) return std::unexpected(root.error());
    if (root->head() != "kicad_symbol_lib") return fail("not a KiCad symbol library file");
    const sexpr::Node* node = root->find("symbol");
    if (node == nullptr || node->atom_at(1) == nullptr) return fail("KiCad file contains no symbol");

    KicadSymbol symbol;
    symbol.name = *node->atom_at(1);
    if (const sexpr::Node* extends = node->find("extends"); extends && extends->atom_at(1)) {
        symbol.extends = *extends->atom_at(1);
    }
    for (const sexpr::Node* property : node->find_all("property")) {
        if (property->atom_at(1) && property->atom_at(2)) symbol.properties[*property->atom_at(1)] = *property->atom_at(2);
    }

    // Units are named "<symbol>_<unit>_<style>"; style 2 is the alternate (De Morgan) body.
    for (const sexpr::Node* unit : node->find_all("symbol")) {
        const std::string* unit_name = unit->atom_at(1);
        if (unit_name == nullptr) continue;
        const std::string_view style = std::string_view(*unit_name).substr(unit_name->rfind('_') + 1);
        if (style != "0" && style != "1") continue;
        for (const sexpr::Node* p : unit->find_all("pin")) {
            KicadPin pin;
            if (const std::string* type = p->atom_at(1)) pin.type = *type;
            if (const sexpr::Node* name = p->find("name"); name && name->atom_at(1)) pin.name = *name->atom_at(1);
            if (const sexpr::Node* number = p->find("number"); number && number->atom_at(1))
                pin.number = *number->atom_at(1);
            for (const sexpr::Node* alternate : p->find_all("alternate")) {
                if (alternate->atom_at(1)) pin.alternates.push_back(*alternate->atom_at(1));
            }
            symbol.pins.push_back(std::move(pin));
        }
    }
    return symbol;
}

Result<KicadSymbol> resolve_symbol(const KicadSymbol& symbol,
                                   const std::function<const KicadSymbol*(std::string_view)>& lookup) {
    std::vector<const KicadSymbol*> chain = {&symbol};
    while (!chain.back()->extends.empty()) {
        if (static_cast<int>(chain.size()) > kMaxExtendsDepth) {
            return fail("KiCad symbol " + symbol.name + ": extends chain too long or cyclic");
        }
        const KicadSymbol* parent = lookup(chain.back()->extends);
        if (parent == nullptr) {
            return fail("KiCad symbol " + chain.back()->name + " extends missing symbol " + chain.back()->extends);
        }
        chain.push_back(parent);
    }

    KicadSymbol resolved;
    resolved.name = symbol.name;
    resolved.pins = chain.back()->pins;
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        for (const auto& [key, value] : (*it)->properties) resolved.properties[key] = value;
    }
    return resolved;
}

std::string library_of(std::string_view path) {
    std::string_view library = path.substr(0, path.find('/'));
    if (library.ends_with(kLibrarySuffix)) library.remove_suffix(kLibrarySuffix.size());
    return std::string(library);
}

std::string symbol_of(std::string_view path) {
    const auto slash = path.rfind('/');
    std::string_view name = slash == std::string_view::npos ? path : path.substr(slash + 1);
    if (name.ends_with(kSymbolSuffix)) name.remove_suffix(kSymbolSuffix.size());
    return std::string(name);
}

SymbolMatch match_symbol(const std::vector<std::string>& index, std::string_view part_number) {
    SymbolMatch match;
    if (part_number.empty()) return match;

    std::vector<const std::string*> exact, wildcard, prefix;
    std::size_t longest = 0;
    for (const std::string& path : index) {
        const std::string name = symbol_of(path);
        const Compare c = compare_prefix(name, part_number);
        if (!c.matches) continue;
        if (name.size() == part_number.size()) {
            (c.wildcard ? wildcard : exact).push_back(&path);
        } else if (part_number.size() - name.size() <= kMaxPrefixRemainder) {
            if (name.size() > longest) {
                longest = name.size();
                prefix.clear();
            }
            if (name.size() == longest) prefix.push_back(&path);
        }
    }

    auto choose = [&](const std::vector<const std::string*>& found, SymbolMatch::Kind kind) {
        if (found.size() == 1) {
            match.kind = kind;
            match.path = *found.front();
        } else {
            match.kind = SymbolMatch::Kind::Ambiguous;
            for (const std::string* path : found) match.candidates.push_back(display_name(*path));
        }
    };
    if (!exact.empty()) {
        choose(exact, SymbolMatch::Kind::Exact);
    } else if (!wildcard.empty()) {
        choose(wildcard, SymbolMatch::Kind::Wildcard);
    } else if (!prefix.empty()) {
        choose(prefix, SymbolMatch::Kind::Prefix);
    } else {
        // Suggestions: longer names starting with the query, else names the query starts with.
        for (const std::string& path : index) {
            if (istarts_with(symbol_of(path), part_number)) match.candidates.push_back(display_name(path));
        }
        if (match.candidates.empty()) {
            for (const std::string& path : index) {
                const std::string name = symbol_of(path);
                if (name.size() >= 4 && compare_prefix(name, part_number).matches)
                    match.candidates.push_back(display_name(path));
            }
        }
        std::sort(match.candidates.begin(), match.candidates.end());
        if (match.candidates.size() > 8) match.candidates.resize(8);
    }
    return match;
}

std::optional<std::string> package_from_footprint(std::string_view footprint) {
    const auto colon = footprint.find(':');
    std::string_view name = colon == std::string_view::npos ? footprint : footprint.substr(colon + 1);
    std::size_t start = 0;
    while (start < name.size()) {
        auto end = name.find('_', start);
        if (end == std::string_view::npos) end = name.size();
        const std::string_view token = name.substr(start, end - start);
        // <LETTERS>-<DIGITS>[-...]  e.g. DIP-28, LQFP-48, QFN-56-1EP, AQFN-73-1EP
        std::size_t i = 0;
        while (i < token.size() && is_alpha(token[i])) ++i;
        if (i > 0 && i + 1 < token.size() && token[i] == '-' && is_digit(token[i + 1])) {
            std::size_t j = i + 1;
            while (j < token.size() && is_digit(token[j])) ++j;
            if (j == token.size() || token[j] == '-') {
                return to_upper(token.substr(0, i)) + std::string(token.substr(i + 1, j - i - 1));
            }
        }
        start = end + 1;
    }
    return std::nullopt;
}

void apply_kicad_symbol(Blueprint& bp, const KicadSymbol& symbol, std::string_view library,
                        std::string_view source_url, std::string_view retrieved_at, bool exact) {
    const std::string source_id = "s" + std::to_string(bp.sources.size() + 1);
    bp.sources.push_back(Source{.id = source_id, .url = std::string(source_url), .page = std::nullopt,
                                .retrieved_at = std::string(retrieved_at)});

    const auto property = [&](const std::string& key) -> std::string {
        const auto it = symbol.properties.find(key);
        return it == symbol.properties.end() || it->second == "~" ? std::string() : it->second;
    };

    bool pins_added = false;
    if (bp.pinout.empty()) {
        std::set<std::string> numbers;
        for (const KicadPin& kicad : symbol.pins) {
            if (!kicad.number.empty() && !numbers.insert(kicad.number).second) continue;
            bp.pinout.push_back(map_pin(kicad, source_id));
        }
        pins_added = !bp.pinout.empty();
    }

    if (!bp.identity.package) bp.identity.package = package_from_footprint(property("Footprint"));
    if (bp.identity.type == DeviceType::Unknown) bp.identity.type = type_from_library(library);

    const std::string summary = property("Description");
    if (!summary.empty() && std::none_of(bp.specs.begin(), bp.specs.end(),
                                         [](const Spec& s) { return s.name == "Summary"; })) {
        bp.specs.push_back(Spec{.name = "Summary", .value = summary, .unit = std::nullopt, .source_id = source_id});
    }

    const std::string datasheet = property("Datasheet");
    if (!datasheet.empty() && std::none_of(bp.documents.begin(), bp.documents.end(),
                                           [&](const Document& d) { return d.url == datasheet; })) {
        bp.documents.push_back(Document{.kind = DocumentKind::Datasheet,
                                        .title = "Datasheet (linked by KiCad)",
                                        .url = datasheet,
                                        .verified = false,
                                        .revision = std::nullopt});
    }

    if (exact && pins_added && bp.confidence == Confidence::Low) bp.confidence = Confidence::Medium;
}

// ---------------------------------------------------------------------------
// KicadLibrary
// ---------------------------------------------------------------------------
KicadLibrary::KicadLibrary(const net::HttpClient& http, std::filesystem::path cache_dir, bool offline,
                           std::chrono::hours max_age)
    : http_(http), dir_(std::move(cache_dir) / "kicad"), offline_(offline), max_age_(max_age) {}

Result<void> KicadLibrary::open() {
    const auto archive = dir_ / "kicad-symbols.tar.gz";
    std::error_code ec;
    const bool exists = std::filesystem::exists(archive, ec);
    bool fresh = false;
    if (exists) {
        const auto age = std::filesystem::file_time_type::clock::now() - std::filesystem::last_write_time(archive, ec);
        fresh = !ec && age < max_age_;
    }
    if (!fresh && !offline_) {
        if (auto ok = download(); !ok) {
            if (!exists) return ok;
            warning_ = "using cached KiCad library; refresh failed: " + ok.error().message;
        }
    }
    if (!std::filesystem::exists(archive, ec)) {
        return fail(offline_ ? "KiCad symbol library is not cached (offline mode)" : "KiCad symbol library missing");
    }

    const auto index = dir_ / "index.txt";
    const bool index_current = std::filesystem::exists(index, ec) &&
                               std::filesystem::last_write_time(index, ec) >= std::filesystem::last_write_time(archive, ec);
    if (index_current) {
        if (auto ok = read_index(); ok) return ok;
    }
    return build_index();
}

Result<void> KicadLibrary::download() {
    auto response = http_.get(std::string(kArchiveUrl));
    if (!response) return std::unexpected(response.error());
    if (response->status != 200) return fail("KiCad library download returned HTTP " + std::to_string(response->status));
    if (response->body.size() < 2 || static_cast<unsigned char>(response->body[0]) != 0x1F ||
        static_cast<unsigned char>(response->body[1]) != 0x8B) {
        return fail("KiCad library download is not a gzip archive");
    }
    std::error_code ec;
    std::filesystem::create_directories(dir_, ec);
    if (ec) return fail("cannot create " + dir_.string() + ": " + ec.message());
    return write_file_atomic(dir_ / "kicad-symbols.tar.gz", response->body);
}

Result<void> KicadLibrary::build_index() {
    auto archive = read_file(dir_ / "kicad-symbols.tar.gz");
    if (!archive) return std::unexpected(archive.error());

    std::vector<std::string> paths;
    archive::TarReader reader(
        [&](const archive::TarEntry& entry) {
            if (std::string path = index_path(entry.path); !path.empty()) paths.push_back(std::move(path));
            return false;
        },
        nullptr);
    if (auto ok = archive::gunzip(*archive, [&](std::string_view chunk) { return reader.feed(chunk); }, kMaxUnpacked);
        !ok) {
        return fail("KiCad library archive: " + ok.error().message);
    }
    if (auto ok = reader.finish(); !ok) return fail("KiCad library archive: " + ok.error().message);
    if (paths.empty()) return fail("KiCad library archive contains no symbols");

    std::sort(paths.begin(), paths.end());
    index_ = std::move(paths);
    commit_ = reader.global_comment();

    std::string text = "commit " + commit_ + "\n";
    for (const std::string& path : index_) text += path + "\n";
    return write_file_atomic(dir_ / "index.txt", text);
}

Result<void> KicadLibrary::read_index() {
    auto text = read_file(dir_ / "index.txt");
    if (!text) return std::unexpected(text.error());
    std::vector<std::string> paths;
    std::string commit;
    std::size_t start = 0;
    while (start < text->size()) {
        auto end = text->find('\n', start);
        if (end == std::string::npos) end = text->size();
        std::string_view line = std::string_view(*text).substr(start, end - start);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.starts_with("commit ")) {
            commit = std::string(line.substr(7));
        } else if (!line.empty()) {
            paths.emplace_back(line);
        }
        start = end + 1;
    }
    if (paths.empty()) return fail("KiCad index is empty");
    index_ = std::move(paths);
    commit_ = std::move(commit);
    return {};
}

Result<KicadSymbol> KicadLibrary::load(std::string_view path) const {
    auto archive = read_file(dir_ / "kicad-symbols.tar.gz");
    if (!archive) return std::unexpected(archive.error());

    // Parents named by `extends` live in the same library, so read that directory.
    const std::string library_dir = std::string(path.substr(0, path.find('/') + 1));
    std::map<std::string, std::string> files;   // symbol name -> file text
    bool inside = false, passed = false;
    archive::TarReader reader(
        [&](const archive::TarEntry& entry) {
            const std::string p = index_path(entry.path);
            const bool here = !p.empty() && p.starts_with(library_dir);
            if (here) inside = true;
            if (!here && inside && !p.empty()) passed = true;
            return here;
        },
        [&](const archive::TarEntry& entry, std::string&& content) {
            files[symbol_of(entry.path)] = std::move(content);
        });

    constexpr std::string_view kStop = "stop: library read";
    const auto ok = archive::gunzip(*archive, [&](std::string_view chunk) -> Result<void> {
        if (auto fed = reader.feed(chunk); !fed) return fed;
        if (passed) return fail(std::string(kStop));   // archive is sorted: nothing more to find
        return {};
    }, kMaxUnpacked);
    if (!ok && ok.error().message != kStop) return fail("KiCad library archive: " + ok.error().message);

    std::map<std::string, KicadSymbol> parsed;
    std::string parse_error;
    const auto lookup = [&](std::string_view name) -> const KicadSymbol* {
        const std::string key(name);
        if (const auto it = parsed.find(key); it != parsed.end()) return &it->second;
        const auto file = files.find(key);
        if (file == files.end()) return nullptr;
        auto symbol = parse_kicad_symbol(file->second);
        if (!symbol) {
            parse_error = symbol.error().message;
            return nullptr;
        }
        return &parsed.emplace(key, std::move(*symbol)).first->second;
    };

    const KicadSymbol* symbol = lookup(symbol_of(path));
    if (symbol == nullptr) {
        return fail(parse_error.empty() ? "KiCad symbol not found in archive: " + std::string(path)
                                        : "KiCad symbol " + std::string(path) + ": " + parse_error);
    }
    return resolve_symbol(*symbol, lookup);
}

std::string KicadLibrary::source_url(std::string_view path) const {
    return std::string(kBlobBase) + (commit_.empty() ? std::string("master") : commit_) + "/" + std::string(path);
}

}  // namespace bp::sources
