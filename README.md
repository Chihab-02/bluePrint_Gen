# BluePrint-Gen

A command-line utility that generates a **blueprint** of an embedded device or chip: a single
structured report with identity, key specs, power, pinout, interfaces, tooling, known gotchas and
links to the primary documents (datasheet, reference manual, errata, app notes), with every fact
traced to its source.

```
blueprint STM32F103C8T6 > STM32F103C8T6.md
```

> **Status: early development (v0.1.0).** The data model, Markdown renderer, HTTP layer and
> Mouser Search API client are in place. The blueprint output still uses a built-in sample;
> source aggregation, document extraction and the AI engine are in progress.

## Design principles

- **Grounded, not generated.** Facts come from real documents and distributor/manufacturer data.
  The AI model organizes and summarizes them; it is never the source of truth.
- **Provenance everywhere.** Every spec, pin and gotcha references a source (`[s1]`), and
  unverified data is labelled as such.
- **Verified links.** Document URLs are checked before being reported as verified.

## Architecture

```
Input → Identify → Source gathering → Document fetch/extract → AI structuring → Validate → Render
                                     (cache shared by all stages)
```

| Module | Responsibility | Status |
|--------|----------------|--------|
| `core` | Data model (`Blueprint`, `Identity`, `Spec`, `Pin`, `Source`, ...) | ✅ |
| `render` | Markdown output (HTML/JSON planned) | ✅ Markdown |
| `cli` | Command-line entry point | ✅ basic |
| `net` | HTTP(S) client (libcurl wrapper, secret redaction) | ✅ |
| `json` | JSON parser (RFC 8259, recursive descent) | ✅ |
| `identify` | Part-number normalization and decoding | planned |
| `sources` | Distributor/aggregator API queries | ✅ Mouser |
| `fetch` / `extract` | Document download, link checking, PDF text extraction | planned |
| `ai` | Model backend interface (local and cloud) with schema-constrained output | planned |
| `validate` | Schema validation and cross-checking against source text | planned |
| `cache` | SQLite storage | planned |

## Building

Requirements: a C++23 compiler (tested with GCC 16 / MSYS2 UCRT64 on Windows), CMake ≥ 3.25, Ninja, libcurl ≥ 8.

On MSYS2 UCRT64: `pacman -S mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,curl}`

```bash
cmake --preset debug
cmake --build --preset debug
./build/debug/bin/blueprint STM32F103C8T6
```

Use the `release` preset for an optimized build. Warnings are treated as errors.

Run the tests:

```bash
ctest --test-dir build/debug --output-on-failure
```

## Configuration

API keys are read from the environment, or from a `.env` file in the working directory
(never commit it):

```
MOUSER_API_KEY=<your Mouser Search API key>
```

```bash
./build/debug/bin/blueprint --mouser STM32F103C8T6
```

## Project layout

```
src/
  core/     data model, Result/Error, configuration, sample data
  json/     JSON parser
  net/      HTTP client
  sources/  external data sources (Mouser)
  render/   output formats
  cli/      executable entry point
tests/      unit tests
```
