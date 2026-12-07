# The most important guidelines

1. Don’t assume. Don’t hide confusion. Surface tradeoffs.

2. Minimum code that solves the problem. Nothing speculative

3. Touch only what you must. Clean up only your own mess.

4. Define success criteria. Loop until verified.

# Repository Guidelines

This file is for agent-specific instructions. Project information that is useful
to developers and users should live in the public documentation and be linked
from here.

## Canonical Documentation

- Project overview and user entry points: [`README.md`](README.md)
- Systems-engineering record (source of truth for intent, product, architecture,
  implementation, verification, operation, review, and open work):
  [`docs/breakdown/README.md`](docs/breakdown/README.md), managed with the
  product-breakdown skill (`pb check`, `pb node-size`, `pb registers`, `pb archive`)
- Running the CLI and Python API: [`docs/usage.md`](docs/usage.md)
- Separate local web GUI (control daemon + result files):
  [`docs/gui.md`](docs/gui.md)
- Daemon public control interface for external applications (NDJSON over
  `AF_UNIX`, independent of the GUI):
  [`docs/daemon-interface.md`](docs/daemon-interface.md)
- Core-owned result artifacts (CSV, SQLite, future telemetry) and the reader
  contract referenced by the daemon:
  [`docs/result-artifacts.md`](docs/result-artifacts.md)
- Local build commands: [`docs/build_from_source.md`](docs/build_from_source.md)
- Development workflows, repository layout, coding style, dependencies, generated
  data, and contribution conventions: [`docs/development.md`](docs/development.md)
- Test architecture, commands, reference fixtures, and expected failures:
  [`tests/README.md`](tests/README.md)
- Runtime configuration: [`docs/configuration.md`](docs/configuration.md)
- Profiling and logging: [`docs/profiling.md`](docs/profiling.md),
  [`docs/logging_guidlines.md`](docs/logging_guidlines.md)

## Agent Workflow

- After each task, update relevant documentation when behavior, commands,
  architecture, expected failures, or workflow assumptions changed. Prefer
  `README.md`, `tests/README.md`, or `docs/` depending on scope.
- Avoid monkey patching or similar workarounds. Find and fix the root cause for
  errors whenever the repository context makes that practical.
- Keep repository context narrow. Start with the files directly involved in the
  task and expand only when the local design or failure mode requires it.
- Avoid bulk-reading generated artifacts, vendored code, or large fixture
  directories unless the task explicitly depends on them.
- Before changing files under `resources/reference_ssp/`, read
  `resources/reference_ssp/AGENTS.md`.

## Quick Commands

Use the canonical docs above for details. Common commands:

```bash
cmake --preset=vcpkg
cmake --build build
ctest --test-dir build --output-on-failure -j   # canonical C++ test runner
tests/run_unit.sh --tier T1                     # focused unit tier (T1/T2/T3)
pip install -e ./build/src/public/pyssp4sim        # Python API; never pip install the repo root
pytest -q tests/python
pip install -e src/public/ssp4sim_gui               # separate GUI package (not CMake)
ssp4sim-gui --offline --results-dir ./wd            # GUI without a daemon
pytest -q tests/python/gui                          # readers/backends/API/static
```

There is no Python lint or format gate: the repository has no `ruff.toml` and
no lint configuration in a Python project file. Match the surrounding C++ style
in [docs/development.md](docs/development.md).

### Information Hygiene — Mandatory

* **Maintain canonical state, not historical accumulation.** Whenever information changes, **remove, replace, or supersede stale information**. Do not simply append new information on top of existing information.
* **Treat excessive information as an anti-pattern.** Unnecessary, redundant, outdated, or conflicting information increases cognitive load, slows development, and creates ambiguity. **Prefer the smallest set of information necessary to represent the current canonical state.**
* **Determine the canonical disposition before storing information.** For every piece of information, evaluate whether it should be **created, updated, replaced, merged, superseded, or removed**.
* **Prevent duplication and contradiction.** Before adding information, check whether an existing representation already covers it. Update the existing source of truth rather than creating another competing representation.
* **Do not preserve stale state by default.** Historical information should only be retained when it has an explicit purpose and a clearly defined place to live.
* **Optimize for future retrieval and action.** Information should be structured so an agent can quickly determine **what is current, what is authoritative, and what should be ignored**.