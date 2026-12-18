#pragma once

// Blueprint data model: plain data structs, no logic or I/O.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace bp {

enum class DeviceType { Unknown, Mcu, SoC, Module, DevBoard, Sensor, Ic, Product };

enum class DocumentKind {
    Datasheet,
    ReferenceManual,
    ProgrammingManual,   // core-level manual (e.g. ARM Cortex-M3 PM0056)
    Errata,
    DesignGuide,
    AppNote,
    Schematic,
    Other
};

enum class Confidence { Low, Medium, High };

enum class PinKind { Unknown, Io, Power, Control, Other };   // Control = reset/boot

std::string_view to_string(DeviceType type) noexcept;
std::string_view to_string(DocumentKind kind) noexcept;
std::string_view to_string(Confidence confidence) noexcept;

// Provenance: facts reference a Source by its `id`.
struct Source {
    std::string id;                 // short key, e.g. "s1"
    std::string url;
    std::optional<int> page;        // web pages have no page number -> empty
    std::string retrieved_at;       // ISO-8601 date
};

struct Spec {
    std::string name;
    std::string value;
    std::optional<std::string> unit;   // some specs have no unit ("ARM Cortex-M3")
    std::string source_id;             // must match a Source::id
};

struct Identity {
    std::string manufacturer;
    std::string family;
    std::string part_number;
    DeviceType  type = DeviceType::Unknown;

    // Decoded from the part number; absent for boards/products.
    std::optional<std::string> flash;        // "64 KB"
    std::optional<std::string> package;      // "LQFP48"
    std::optional<std::string> temp_range;   // "-40..+85 °C"
};

struct Document {
    DocumentKind kind = DocumentKind::Other;
    std::string  title;
    std::string  url;
    bool         verified = false;           // link checked and reachable
    std::optional<std::string> revision;     // "Rev 17", if known
};

// Integer milli/micro units for exactness. Signed to allow negative rails.
struct PowerInfo {
    std::optional<std::int32_t> vdd_min_mv;
    std::optional<std::int32_t> vdd_max_mv;
    std::optional<std::int32_t> idd_max_ua;   // test conditions go in `notes`
    std::string notes;
    std::string source_id;
};

struct Pin {
    std::string name;                     // "PA9", "BOOT0", "VDD_1"
    std::optional<int> number;            // absent when there is no fixed numbering
    std::vector<std::string> functions;   // [0] = function after reset, then alternates
    std::string source_id;
    PinKind kind = PinKind::Unknown;
    std::optional<std::string> pad{};     // ball / pad label when there is no plain number ("A8")
};

struct Tooling {
    std::vector<std::string> ide;
    std::vector<std::string> sdk;
    std::vector<std::string> debug;         // debug interfaces: "SWD", "JTAG"
    std::vector<std::string> programmers;   // "ST-LINK/V2", "UART bootloader"
};

struct Gotcha {
    std::string text;
    std::string source_id;
};

struct Blueprint {
    std::string               query;       // exactly what the user typed
    Identity                  identity;
    std::vector<Spec>         specs;
    PowerInfo                 power;
    std::vector<Pin>          pinout;
    std::vector<std::string>  interfaces;
    std::vector<Document>     documents;
    Tooling                   tooling;
    std::vector<Gotcha>       gotchas;
    std::vector<Source>       sources;
    Confidence                confidence = Confidence::Low;
};

}  // namespace bp
