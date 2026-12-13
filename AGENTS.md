# Repository Guidelines

## Project Structure & Module Organization

This repository currently contains design material for an HC32L196/ML307 FreeRTOS cellular middleware, not firmware source. Start with `README.md`, then read `Doc/ML307-Design-V0.1.md` for the architecture, C interface contract, resource budget, and validation plan. `Doc/adr/` records decisions; add new decisions as numbered Markdown files. `Doc/diagrams/` contains editable PlantUML (`.puml`) sources and their SVG previews. Keep diagrams and the design text consistent when changing behavior.

## Build, Test, and Development Commands

There is no build target or local executable yet. To regenerate diagram previews, run this from `Doc/diagrams/` with a local PlantUML JAR:

```sh
java -jar /path/to/plantuml.jar -charset UTF-8 -tsvg -nometadata *.puml
```

Review the resulting SVG changes before committing. When firmware is added, document its toolchain and exact build commands here rather than assuming a host build works for the target MCU.

## Coding Style & Naming Conventions

Write Markdown in UTF-8, use descriptive headings, and keep links relative to the document. Follow the existing `0003-...md` pattern for ADR filenames and use matching base names for `.puml` and `.svg` files. For C code, use Allman style: put each opening brace on a new line. Add Doxygen comments for every module, file, data structure, function, and global variable; document purpose, parameters, return values, and ownership where applicable. Follow the interface names and ownership rules in design §6, including the `cellular_` API and `CFG_CELLULAR_` configuration prefixes. No C formatter or lint configuration is present; define one when implementation begins.

## Testing Guidelines

No test framework, coverage threshold, or runnable test suite exists yet. Design §8 lists 18 planned acceptance scenarios. For changes to the contract, update the relevant scenarios and explain how the behavior will be checked. The planned PC tests use a controlled clock, fake UART, and event recorder; hardware tests require timestamped serial evidence and redacted logs. Do not report planned checks as completed tests.

## Commit & Pull Request Guidelines

The short Git history uses imperative, descriptive subjects such as `Add ML307 middleware design...`; follow that pattern. In pull requests, summarize the behavior or contract change, link affected design sections and ADRs, and include regenerated SVGs when diagrams change. State which checks ran and which remain pending; include hardware evidence only when hardware was actually tested.

## Agent skills

### Issue tracker

Use GitHub Issues. See [issue tracker](docs/agents/issue-tracker.md).

### Triage labels

Use the five default [triage labels](docs/agents/triage-labels.md).

### Domain docs

Use a single context with root GLOSSARY.md and Doc/adr/. See [domain docs](docs/agents/domain.md).
