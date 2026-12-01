# Tests
<!-- Layer: 04-verification -->


This page describes test layout and test-specific behavior. Build setup lives in
[Build From Source](../docs/build_from_source.md).

## Quick Commands

Build and test commands are documented in [Build From Source](../docs/build_from_source.md).
This page focuses on test layout and behavior; use the commands there when you
need to run the C++ binary or the Python suite.

## Test Architecture

See [test strategy](../docs/breakdown/04-verification/test-strategy.md) for the strategic rationale and test coverage targets.

The suite is split by layer so each test has a clear responsibility:

- `tests/lib/core/`: C++ tests for core runtime primitives such as FMU adapter,
  recorder, ring buffer, signal storage, start values, and SQLite recording.
- `tests/lib/control/`: C++ unit tests for the `ControlChannel` action queue and pacing
  (`test_control_channel`).
- `tests/lib/utils/`: C++ tests for utility data structures and support code.
- `tests/lib/high_level/`: C++ smoke tests through the public simulator entry
  point, including CSV recording and the threaded C ABI control surface
  (`test_c_api_control.cpp`) and the synchronous SimulatorCore C ABI surface
  (`test_simulator_core_c_api.cpp`).
- `tests/python/high_level/`: Python API tests for full SSP workflows,
  result-file validation, and implemented runtime control
  (`test_runtime_control.py`).
- `tests/python/test_ssp4simd.py`: daemon end-to-end tests against a live
  `ssp4simd` process and its Unix-domain socket.
- `resources/reference_ssp/`: unpacked reference SSP fixtures used by the high-level
  workflow tests.
- `tests/resources/references/` and `tests/resources/`: small static fixtures for focused
  C++ tests.

Keep the C++ high-level layer to a single smoke path through the top-level
modules. Put reference sweeps and result-comparison workflow tests in pytest so
the suite can use Python-side fixture discovery and comparison tools.

## C++ Library Tests

The C++ tests under `tests/lib/` are split into two build shapes:

- **Per-test unit binaries** (`test_<name>`): kernel, parser, and analysis/graph
  tests are compiled into their own executables, built only from their own
  transitive include cone under `src/lib/include/**` (implementation files sit
  adjacent to their headers, so the cone is resolved mechanically). A broken
  implementation file anywhere else in `src/lib/` no longer blocks these tests from
  building; one unit binary = one test = one clear result.
- **Retained integration binary** (`ssp4sim_tests`): tests that legitimately
  depend on the full pipeline (`tests/lib/high_level/`, sim/graph model
  construction, recorders, resolver) stay linked against the aggregate
  `ssp4sim_lib` and are listed explicitly in `tests/lib/CMakeLists.txt`
  (`SSP4SIM_INTEGRATION_TESTS`).

CTest is the canonical runner:

```bash
ctest --test-dir build --output-on-failure -j
ctest --test-dir build -R <test-case-name>   # targeted run
```

For direct per-binary builds and runs:

```bash
ninja -C build test_ring_buffer && ./build/tests/lib/test_ring_buffer
tests/run_unit.sh --tier T1                  # kernel/units
tests/run_unit.sh --filter test_ssp_node    # one binary
tests/run_unit.sh                           # every unit binary in the build tree
```

`tests/run_unit.sh` derives its default run set from the build tree, so a new
`test_<name>.cpp` is run as soon as it is built. The tier buckets (T1–T3) are a
curated Phase 0 grouping; a built binary that is not in any tier triggers a
warning rather than being silently dropped.

### Cone mechanics and configure-time semantics

Unit sources are computed at **configure** time as the transitive include
closure of each test file. Consequences:

- Adding a new `test_*.cpp` is picked up by `GLOB CONFIGURE_DEPENDS`; no
  cone list to maintain.
- Editing an `#include` inside an existing header does **not** retrigger a
  configure. After include edits to a cone source, re-run
  `cmake --preset=vcpkg` (or the build's incremental reconfigure) so cones
  reflect the new closure.
- A configure-time **cone audit** validates the machinery: it prints
  `[cone audit] OK: N unit cones, M lib sources ...` on success and a warning
  for any local include a cone cannot resolve (a missing directory in the
  include set, or a misspelled include). Watch configure output for it.

C++ tests that touch reference-SSP fixtures share one helper,
`tests/lib/reference_ssp_fixture.hpp` (`namespace ssp4sim::tests::reference_ssp`):
`fixture_root(name)`, `fixture_resource(name, res)`, `fixture_fmu_dir(name)`, and
`project_root()`. It is the single source of the `<analysis>/<build>` scan that
locates the runnable SSP root under `resources/reference_ssp/`, so upstream
layout changes land in one place. `tests/lib` is added to
`SSP4SIM_TEST_INCLUDE_DIRS` in `tests/lib/cmake/AddUnitTargets.cmake` so the
helper resolves inside unit cones.

Prefer small, focused C++ cases named `test_*.cpp` under `tests/lib/core/`,
`tests/lib/utils/`, or `tests/lib/analysis/`. New files are picked up by the
build automatically (`GLOB CONFIGURE_DEPENDS`); they become standalone per-test
binaries unless listed in `SSP4SIM_INTEGRATION_TESTS`. Keep
`tests/lib/high_level/` to one top-level C++ smoke path and add the file to the
integration list. Put reference sweeps and detailed result comparisons in pytest
under `tests/python/`.

### Isolation tiers

The include cones of all unit tests were computed and bucketed (Phase 0).
Membership decides only the `tests/run_unit.sh` grouping; every tier builds the
same way.

| Tier | Directory | Test files |
|------|-----------|------------|
| T1 kernel/units | `tests/lib/core/`, `tests/lib/utils/`, `tests/lib/control/` | `test_mpsc_event_queue`, `test_node`, `test_node_iterator`, `test_ring_buffer`, `test_config`, `test_numeric`, `test_thread_pool`, `test_control_channel` |
| T2 parser | `tests/lib/core/` | `test_parameter_binding`, `test_schema_extensions`, `test_signal_storage`, `test_ssp_elements`, `test_start_value` |
| T3 analysis/graph | `tests/lib/analysis/`, `tests/lib/core/` | `test_graph_builder`, `test_ssp_node`, `test_tree_builder`, `test_parameter_binding_integration` |
| T4 integration | `tests/lib/high_level/`, `tests/lib/core/`, `tests/lib/graph/`, `tests/lib/model/`, `tests/lib/simulation/` | retained in `ssp4sim_tests` or standalone (`test_snapshot`, `test_simulator_core_c_api`); includes `test_c_api_control.cpp` and `test_simulator_core_c_api.cpp` |

`src/public/ssp4sim_server/test_ndjson.cpp` is a separate CTest target
(`ssp4simd_ndjson`) built with `SSP4SIM_BUILD_TEST`; it is not part of the
`tests/lib` unit tiers.

Note: `test_sim_graph_builder.cpp` exists in both `tests/lib/graph/` and
`tests/lib/simulation/`; both are integration tests (no target-name clash). The
Cone resolution is **soft**: an include that does not resolve within the include
set is treated as external/system. A wrong guess surfaces as a per-binary
link-time undefined reference, which is loud, not silent.

`tests/lib/graph/test_graph.cpp` covers the reusable
`ssp4sim::utils::graph::Graph` graph-analysis utility (SCC detection, per-SCC
loop classification, component topological sort, `verify_placement()`, and the
`component_dag()` accessor) built on the `utils/graph/` tarjan, rewire and
topological_sort building blocks, plus the connection-mutation primitives
`disconnect()` and `redirect()`.

`tests/lib/simulation/graph_executor/execution/{loop_aware,substep}/` holds
executor scheduling tests: `test_executor_builder_variants.cpp` (variant registry resolution),
`test_la2_config_compat.cpp` (config contract), `test_la2_scheduling.cpp`
(loop-only sub-stepping, outer-Gauss-Seidel ordering, the `la2.parallel` seam),
and `test_substep_executor.cpp` (`LinearSubstepExecutor` /
`GeometricSubstepExecutor` schedules). These depend on the full pipeline (the
resolver chain pulls in FMI), so they are retained in the `ssp4sim_tests`
integration binary via `SSP4SIM_INTEGRATION_TESTS`.

## High-Level SSP Tests

The high-level reference sweep lives in `tests/python/high_level/` so it can use
pytest parameterization and Python-side CSV/result comparison helpers. Pytest is
configured to collect only `tests/python`.

The test iterates the unpacked SSP fixtures under
`resources/reference_ssp/artifacts/models/<model>/<analysis>/<build>`
(glob `models/*/*/*`), simulates each co-simulation SSP, and checks that a
complete result CSV is produced. The runnable SSP root is the `<build>`
directory that directly contains `SystemStructure.ssd` (e.g.
`baseline/model/`); analysis names vary per fixture (`baseline`,
`test_baseline`, `fast`/`slow`, `one_stage`, ...) and the build dir is
`model/`.
Model-exchange fixtures are excluded because the current runtime only supports
co-simulation FMUs.

The sweep auto-isolates each reference model in a subprocess whenever pytest
collects more than one test item, so `pytest tests/python` is safe; CI still
runs each model in its own process. The root cause remains external: prebuilt
FMUs from different vendors are not safe to load in one interpreter across
models, and a later sweep model crashes in its `libstdc++` locale path after an
earlier FMU has been loaded. The `CsvSource.so` vendor FMU in
`pyfmi_csv_source_sink` statically links libstdc++ and pollutes the process
locale state before a later Hopsan FMU loads.

The four initialization fixtures (`signal_init_chain`, `signal_init_chain_guard`,
`signal_init_loop`, `signal_init_loop_guard`) only initialize correctly when
connected inputs are fed from committed upstream outputs and cycles are iterated.
`simulation.initialization.method=dependency` is the engine default, so the
reference sweep runs them without per-fixture configuration. There are no
`xfail` markers left for them, and `test_dependency_initialization.py` pins the
start-time frontier values: `signal_init_loop` is the convergence fixture
(algebraic fixed point), while the two guard fixtures are crash guards (the
loop-guard case only requires that initialization completes with a nonzero
guard input). The same file also pins the opt-out contract: with
`initialization_method="independent"` the guard fixtures still fail because each
FMU exits initialization with its own start values, so `guard.u` and `div.u`
remain `0.0` and the FMUs reject initialization. The stored comparison artifacts
are dependency-mode evidence from the current build; the independent-mode
aborts are pinned by the Python test. See
`resources/reference_ssp/models/ssp/signal_init_loop_guard/FIXTURE.md` and
[`docs/configuration.md`](../docs/configuration.md#simulationinitialization).

The Python tests import `pyssp4sim` from `build/src/public/python_api` when that
build artifact exists. This prevents high-level tests from accidentally passing
against an unrelated installed wheel.

`tests/python/gui/` covers the standalone GUI package: CSV/SQLite readers,
daemon and offline control backends, the `--run` launcher (daemon spawn and
cleanup), engine override and snapshot/restore controls, static assets, the
HTTP API, and the
`session_id`/`artifacts` snapshot pass-through and auto-open source contract.
Those tests import the package from `src/public/ssp4sim_gui`; the API tests
skip when FastAPI/HTTPX are absent. See [GUI](../docs/gui.md).

A separate smoke test exercises the packaged CLI through `venv/bin/pyssp4sim`
against the local `resources/embrace/embrace.json` fixture with temporary
output paths.

The `la2` executor is regression-tested against the algebraic-loop
reference fixtures in `test_loop_aware_nested.py`: `signal_nested_algebraic_loop`
(loop within loop) and `signal_algebraic_loop` (single loop). Each fixture is run
with both loop sub-step scheduling modes (`linear`, `factor`) and the
steady-state result is compared to the analytic
fixed point. Nested loop SCCs need more internal sub-iterations than the default
SCC node count to converge; the test pins that with
`simulation.executor.la2.iterations`. The legacy `loop_aware.*` config key
namespace is no longer honored.

See [dependency policy](../docs/breakdown/03-implementation/dependency-policy.md) for the fmi4c mode-bit issue and recommended fixture handling.

The reference sweep uses a `0.001` second simulation timestep. The `embrace`
SSP needs this smaller communication step; with a coarse `0.1` second step,
`ECS_HW` returns `fmi2Error` on the first step.

The recorder tests now cover the CSV and SQLite sinks separately.

The high-level parameter-set coverage is grouped in one parametrized test that
checks the emitted `start_values.csv` for inline system-level parameter sets,
the internal parameter-set fixture in `signal_sine_gain_add`, external `.ssv`
bindings, `.ssv + .ssm` mappings, and representative mapped fixtures with
multiple value types, including the hierarchical `dcmotor` fixture.

All recorded regression fixtures are resolved, including the initialization
guards under the default dependency-ordered initialization (see above). See
[regressions](../docs/breakdown/04-verification/regressions.md) for history.

`test_smoke_simulator.cpp` also covers the FMU-archive extraction lifecycle from
[the v0.3.0 FMU-extraction bug report](../docs/archive/deprecated/bug-report-ssp4sim-v030-fmu-extraction.md):
it runs the simulator against `tests/resources/scenario_fmu_archive.ssp` (the
`scenario` fixture packaged as a `.ssp` archive with the FMU re-zipped as a
`.fmu`) and asserts that `init()`/`simulate()` run to completion and produce a
`result.csv`. The extracted FMU temp dir is kept alive by the model's `FmuInfo`
ownership until the FMU handle is freed.

After an FMU reaches `fmi2Error` or `fmi2Fatal`, cleanup frees the instance
without calling `fmi2Terminate` so logs keep the original step failure as the
root cause.

## Runtime Control And Daemon Tests

Runtime control is covered at four levels:

- `tests/lib/control/` exercises the `ControlChannel` queue without a full
  simulation, including terminal monotonicity, pre-run teardown, and `RunInfo`
  coherence.
- `tests/lib/high_level/test_c_api_control.cpp` drives lifecycle, speed,
  coherent `info`, and the result-returning `wait` through the C ABI (retained in
  `ssp4sim_tests`).
- `tests/lib/high_level/test_simulator_core_c_api.cpp` drives the synchronous SimulatorCore
  C ABI (`create`, `init`, `start`, `step`, exact `advance_to`, `get_info`,
  `finish`, `destroy`), including invalid arguments, pre-init transitions, and a
  zero timestep (standalone `test_simulator_core_c_api`).
- `tests/python/high_level/test_runtime_control.py` drives the Python
  `Simulator` control surface, including the blocking `start()`, the `wait()`
  result string, and the coherent `info()` read-back, and
  `tests/python/test_ssp4simd.py` runs a live `ssp4simd` process and speaks the
  NDJSON protocol over its Unix-domain socket, including `reset` (also while
  running, with terminal-event ordering), `shutdown`, a failed run, and the
  stable per-run `session_id` plus absolute artifact paths in `state`/`done`.

The same file covers variable overrides end to end: immediate
`set_override`/`clear_override` with `list_overrides`, scheduled set and clear
(including the paused-run listing), the input side, and the `unknown_variable`
and `bad_value` error paths.

## Reference Fixtures

Reference SSP fixtures under `resources/reference_ssp/` may contain a nested Git
repository and generated `build/` content. Do not edit generated outputs unless
the task is explicitly about fixture generation or expected reference data.
When editing this tree, follow `resources/reference_ssp/AGENTS.md`.

Use focused Catch2 tests, focused pytest tests, or one reference SSP simulation
as the smallest validation that proves a change before running broader suites.
