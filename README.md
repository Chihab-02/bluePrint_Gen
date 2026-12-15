# BluePrint-Gen

A command-line utility that generates a **blueprint** of an embedded device or chip: a single
structured report with identity, key specs, power, pinout, interfaces, tooling, known gotchas and
links to the primary documents (datasheet, reference manual, errata, app notes), with every fact
traced to its source.

```
blueprint STM32F103C8T6 > STM32F103C8T6.md
```

> **Status: early development (v0.1.0).** The data model and Markdown renderer are in place. The
> tool currently outputs a built-in sample blueprint; source gathering, document extraction and
> the AI engine are in progress.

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
| `identify` | Part-number normalization and decoding | planned |
| `sources` | Distributor/aggregator API queries | planned |
| `fetch` / `extract` | Document download, link checking, PDF text extraction | planned |
| `ai` | Model backend interface (local and cloud) with schema-constrained output | planned |
| `validate` | Schema validation and cross-checking against source text | planned |
| `cache` | SQLite storage | planned |

## Building

Requirements: a C++20 compiler (tested with GCC 16 / MSYS2 UCRT64 on Windows), CMake ≥ 3.25, Ninja.

```bash
cmake --preset debug
cmake --build --preset debug
./build/debug/bin/blueprint STM32F103C8T6
```

Use the `release` preset for an optimized build. Warnings are treated as errors.

## Project layout

```
src/
  core/     data model, sample data, version
  render/   output formats
  cli/      executable entry point
```
