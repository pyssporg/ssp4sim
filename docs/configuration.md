# Configuration Reference
<!-- Layer: 03-implementation, 05-operation -->


This document describes how `ssp4sim` builds and consumes the input JSON configuration file passed to `sim_app` (or `Simulator(config_path)`).

For CLI and Python invocation examples, see [Usage](usage.md). The `ssp4simd`
daemon consumes the same JSON file; its `--config` and `--socket` flags are
documented in [Control Daemon](usage.md#control-daemon), and its protocol and
artifact contract in [Daemon Interface](daemon-interface.md). `simulation.speed`
is the startup pace and can be changed at runtime with `set_speed()`.

## How Configuration Is Built Up

1. The application takes one argument: a path to a JSON config file.
2. `SharedConfig::from_file()` reads that file and parses JSON (comments are allowed).
3. Runtime code reads values using dotted keys, for example:
   - `simulation.ssp`
   - `simulation.executor.method`
   - `some_array.0` (array index access)
4. Missing keys are either:
   - rejected (for required keys, using `get*`), or
   - replaced by defaults (for optional keys, using `getOr`).
   - `getOr` does not hide type errors; it only handles missing keys.
5. All string reads support `[TIME]` substitution, replaced with the current timestamp string.
6. `simulation.run_dir` is the per-run output and scratch directory (default
   `./wd/default` under the working directory); it supplies the default CSV,
   SQLite, log, and start-value paths. An explicit relative override resolves
   against the working directory, not `run_dir`; see [Path resolution](#path-resolution).

### Path resolution

There is one base: the **working directory**. `sim_app`, `ssp4simd`, and a `--run`
GUI daemon take it from `--working-dir`; otherwise it is the process CWD
(`SharedConfig::from_file(path, base_dir)` stores it as `base_dir` and
`SharedConfig::resolve` applies it). Every relative path — including the config
file's own path — resolves against that base; absolute paths pass through
unchanged.

- Config file: `sim_app <config>`, `ssp4simd --config <config>`, the daemon
  `load_config` request, and a GUI `--run` config resolve a relative path
  against the working directory.
- Config values: relative `simulation.ssp`, `simulation.run_dir`,
  `simulation.recording.csv.file`, `simulation.recording.sqlite.file`,
  `simulation.log.file`, `simulation.log.start_values`, and
  `simulation.snapshot.directory` all resolve against the working directory.
- Defaults are per-run: `simulation.run_dir/result.csv` (`recording.csv.file`
  omitted), `simulation.run_dir/sim.log` (`log.file` omitted),
  `simulation.run_dir/start_values.csv` (`log.start_values` omitted), and the
  auto-named SQLite database under `simulation.run_dir` (`recording.sqlite.file`
  omitted). `simulation.run_dir` itself defaults to `./wd/default` under the
  working directory.
- Consequence: an explicit relative `simulation.recording.sqlite.file` or
  `simulation.log.start_values` resolves against the working directory, **not**
  against `simulation.run_dir`.
- Exception: `simulation.ssd` and an FMU `component.source` referenced inside the
  SSP are archive-relative and are not rebased against the working directory.

The in-process API uses the process CWD unless a `SharedConfig` is built with an
explicit base.

## Expected JSON Shape

The example below is an override example, not the defaults: it enables SQLite
recording (`sqlite.enable` defaults to `false`), records CSV every 0.25 s
(default `0.0`), runs parallel Jacobi (default serial), and sets `info`
terminal/file logging (defaults `debug`/`disable`).

```json
{
  "simulation": {
    "ssp": "./resources/embrace/embrace_scen.ssp",
    "ssd": "SystemStructure.ssd",
    "start_time": 0.0,
    "stop_time": 10.0,
    "timestep": 0.1,
    "tolerance": 1e-4,
    "speed": 0.0,
    "run_dir": "./wd/embrace",
    "executor": {
      "method": "jacobi",
      "thread_pool_workers": 5,
      "forward_derivatives": true,
      "sub_step": 0.1,
      "jacobi": { "parallel": true, "method": 1 },
      "seidel": { "parallel": false }
    },
    "recording": {
      "wait_for": false,
      "csv": {
        "enable": true,
        "interval": 0.25
      },
      "sqlite": {
        "enable": true
      }
    },
    "log": {
      "fmu": false,
      "level_terminal": "info",
      "level_file": "info",
      "level_json": "disable",
      "level_cutelog": "disable"
    }
  }
}
```

## Keys, Types, Defaults, and Values

### `simulation.*`

| Key | Type | Required | Default | Notes |
|---|---|---|---|---|
| `simulation.ssp` | `string` | Yes | - | Path to SSP archive or unpacked SSP directory. If the literal path is missing and has an extension, the loader and checkpoint fingerprinting retry without it, so `model.ssp` may name an unpacked `model` directory. |
| `simulation.ssd` | `string` | No | `SystemStructure.ssd` | System structure file inside SSP context. |
| `simulation.start_time` | `double` | Yes | - | Seconds. |
| `simulation.stop_time` | `double` | Yes | - | Seconds. |
| `simulation.timestep` | `double` | Yes | - | Seconds. |
| `simulation.tolerance` | `double` | Yes | - | FMU experiment tolerance. |
| `simulation.speed` | `double` | No | `0.0` | Wall-clock pace for the outer macro steps: `0` runs as fast as possible; a value `> 0` advances simulation time `speed` times faster than wall time (`1` = realtime). Must be finite and `>= 0`. Timing only; simulation results do not change. |
| `simulation.run_dir` | `string` | No | `./wd/default` | Per-run output and scratch directory for default CSV, SQLite, log, and start-value files. A relative value resolves against the working directory; see [Path resolution](#path-resolution). |

### `simulation.executor.*`

| Key | Type | Required | Default | Supported values / behavior |
|---|---|---|---|---|
| `simulation.executor.forward_derivatives` | `bool` | No | `true` | Enables derivative forwarding on model connections. |
| `simulation.executor.method` | `string` | No | `jacobi` | `jacobi`, `seidel`, `custom_delay`, `custom_delay_partial`, `la2` (legacy alias `loop_aware`). `parallel_seidel` is **not** implemented and throws at config selection. |
| `simulation.executor.thread_pool_workers` | `int` | No | `5` | Used by some parallel Jacobi modes. |
| `simulation.executor.sub_step` | `double` | No | - | Reserved; currently no executor reads this key. `la2` sub-stepping is controlled by `simulation.executor.la2.*` (mode, iterations, factor, threshold) instead. |
| `simulation.executor.jacobi.parallel` | `bool` | No | `false` | If `true`, uses a parallel Jacobi implementation. |
| `simulation.executor.jacobi.method` | `int` | No | `1` | `1` = TBB, `2` = spin pool, `3` = futures. |
| `simulation.executor.seidel.parallel` | `bool` | No | `false` | If `true`, selects `ParallelSeidel`; **not implemented** — throws at config selection. Else `SerialSeidel`. |
| `simulation.executor.la2.iterations` | `int` | No | SCC node count | Number of equal sub-steps the `la2` executor takes per macro step inside each loop SCC when `mode` is `linear`. Defaults to the SCC size (`1` = no sub-step relaxation). Nested (loop-within-loop) SCCs need a higher count because their feedback path passes through the inner loop nodes as well; the relaxation rate (Jacobi spectral radius) tightens with more iterations. Ignored in `factor` mode. |
| `simulation.executor.la2.mode` | `string` | No | `linear` | How the macro step is subdivided for a loop SCC: `linear` = `iterations` equal sub-steps; `factor` = sub-steps shrink by `simulation.executor.la2.factor` until the remaining time is at or below `simulation.executor.la2.threshold`, then the remaining step is taken whole. Both modes only advance time (models cannot be reset), so the loop relaxes as a moving wavefront toward the macro-step boundary. The scheduling guarantees the macro interval `[0, end]` is fully covered (the last sub-step covers the tail). Legacy mode aliases: `fixed` → `linear`, `geometric` → `factor`. |
| `simulation.executor.la2.factor` | `double` | No | `0.8` | Sub-step decay factor in `(0, 1)` used when `mode` is `factor`: each sub-step covers `factor` of the remaining time. Smaller values concentrate relaxation closer to the macro-step end; zero-length sub-steps are dropped. |
| `simulation.executor.la2.threshold` | `double` | No | `0.0` | Seconds; used when `mode` is `factor`. Shrinking sub-steps stop once the remaining time is at or below this cutoff, and the rest of the macro step is simulated as one final sub-step. `0` (default) shrinks until the rounded sub-step ends stop advancing. |
| `simulation.executor.la2.parallel` | `bool` | No | `false` | If `true`, the `la2` outer Gauss-Seidel executor is `ParallelSeidel` instead of `SerialSeidel`. `ParallelSeidel` is **not implemented** yet, so this throws during `ExecutorBuilder` assembly until the stub lands. |

Notes:
- All `simulation.executor.*` keys are parsed exactly once, centrally, by
  `ssp4sim::ExecutorOptions::from_json()` (called from `SharedConfig::load` in
  `src/lib/public_include/shared_config.cpp`); `simulation.tolerance`,
  `simulation.executor.forward_derivatives`, `simulation.log.fmu` and the
  experiment times (`simulation.start_time` / `simulation.timestep` /
  `simulation.stop_time`, owned by `ssp4sim::FmuModelConfig`) are parsed in the
  same `SharedConfig::load`. Options are nested and passed through
  directly: `SharedConfig::executor.la2` is forwarded unchanged to the
  config-free `make_la2_stack(nodes, La2Options)` factory
  (`executor/loop_aware/la2_builder.hpp`) for the `la2` (and legacy
  `loop_aware`) method, and `SharedConfig::fmu` is forwarded unchanged to the
  model layer via `GraphBuilder`. Executors and models are constructed from
  these typed values (constructor injection) and never parse configuration
  themselves; `ExecutorBuilder` resolves the single matching registered
  variant from the whole config set (`options.method` plus the per-family
  flags) — no per-family branching.
- Unknown `simulation.executor.method` throws runtime error.
- Unknown `simulation.executor.jacobi.method` throws runtime error.

### `simulation.initialization.*`

| Key | Type | Required | Default | Supported values / behavior |
|---|---|---|---|---|
| `simulation.initialization.method` | `string` | No | `dependency` | `dependency` initializes by the connection graph: acyclic models exit initialization only after their committed upstream outputs are written into their inputs, and cyclic components are iterated before exit. `independent` initializes every FMU in isolation (historical behavior, kept byte-identical). Other registered strategies may be selected by name. Unknown values throw at `init()` with the available methods. |
| `simulation.initialization.iterations` | `int` | No | `100` | Maximum Gauss-Seidel turns for each cyclic component under `method=dependency`. A component that does not reach a stable published value within `tolerance` logs a warning and keeps the last frontier. Must be `>= 1`. |
| `simulation.initialization.tolerance` | `number` | No | `1e-6` | Convergence floor for cyclic iteration: a real output is stable when it changes by at most `tolerance * max(1, |previous|, |current|)`; non-real outputs must be byte-identical. Must be positive and finite. |

Notes:
- All of these keys are parsed once by `ssp4sim::InitializationOptions::from_json()`
  (`src/lib/public_include/shared_config.cpp`); the method name is carried
  through unchanged and validated by the strategy factory.
- `dependency` is the engine default. It fixes initialization of SSPs whose
  downstream FMUs need connected inputs at `fmi2ExitInitializationMode` (for
  example `signal_init_chain_guard`) and cyclic loops (`signal_init_loop`,
  `signal_init_loop_guard`). It uses the model edges from the connection graph;
  no reload-and-retry is performed.
- `independent` remains selectable and keeps the historical per-FMU path; the
  guard fixtures still fail under it because each FMU exits initialization with
  its own start values.
- Strategies are registered in
  `src/lib/include/pre/initialization/initialization_strategy.cpp` behind the
  `InitializationStrategy` interface. Adding an iterative or reload-retry
  strategy requires no change to `SimulatorCore` (see
  [Development](development.md#initialization-strategies)).

### `simulation.recording.*`

| Key | Type | Required | Default | Notes |
|---|---|---|---|---|
| `simulation.recording.csv.enable` | `bool` | No | `true` | Enables the CSV export recorder. CSV is the portable export path for the primary local database artifact. |
| `simulation.recording.csv.file` | `string` | No | `simulation.run_dir/result.csv` | Output CSV path (`[TIME]` supported). When omitted, the recorder writes to `simulation.run_dir/result.csv`; an explicit relative value resolves against the working directory. |
| `simulation.recording.csv.interval` | `double` | No | `0.0` | Seconds between recorded CSV samples; `0.0` records every timestep. |
| `simulation.recording.csv.flush_interval` | `double` | No | `1.0` | Wall-clock seconds between incremental CSV flushes. The recorder writes buffered rows to disk periodically during the run (once rows are complete), so a run interrupted before a clean shutdown still keeps its recorded data and live readers see recent rows. `0.0` disables periodic flushing: rows wait in a 500-row ring and are written only when it wraps, with the tail buffered until stop. |
| `simulation.recording.sqlite.enable` | `bool` | No | `false` | Enables the SQLite WAL recorder for live-concurrent-reader access. When `simulation.recording.sqlite.file` is absent (default), SQLite WAL writes one database file per simulation run, named `{epoch_seconds}_{session_uuid}.sqlite`, in `simulation.run_dir` — this is the safe default for concurrent simulations. When `sqlite.file` is set, the sink writes to that specific path instead (sequential-only — see safety table below). Within each file, every signal storage creates a separate table named `{run_id}_{model}_{storage_name}` storing `timestamp_ns`, `simulation_time_s`, and the storage variables. WAL journal mode allows concurrent readers during writes. The writer commits periodically (`simulation.recording.sqlite.flush_interval`, default 1 s) and whenever 10,000 inserted rows accumulate, uses `PRAGMA synchronous=NORMAL`, and defers WAL checkpointing until shutdown to reduce commit overhead; transactions remain atomic, but the last committed transactions can be less durable than SQLite `FULL` synchronous mode if the host loses power. |
| `simulation.recording.sqlite.file` | `string` | No | *auto-generated* | Output SQLite database path (`[TIME]` supported); a relative value resolves against the working directory (not `simulation.run_dir`), an absolute value is used as given. When **absent** (the default), the sink auto-generates one `.sqlite` file per run as `{epoch_seconds}_{session_uuid}.sqlite` in `simulation.run_dir`. When **set**, the sink writes to the specified path — this is an opt-in for sequential-only workflows that need a stable known path. The shared-file mode (`sqlite.file` set) **must never** be used with concurrent writers. |
| `simulation.recording.sqlite.flush_interval` | `double` | No | `1.0` | Wall-clock seconds between periodic commits. The sink commits the open transaction when at least this much wall time has elapsed since the previous flush, so live readers see rows without waiting for a batch boundary. `0.0` disables periodic commits: rows are committed only at the 10,000-row batch boundary and at stop. |
| `simulation.recording.wait_for` | `bool` | No | `false` | If `true`, simulation producer threads wait when recorder buffers are full. If `false`, recorder events can be dropped under backpressure. |
| `simulation.recording.record_inputs` | `bool` | No | `false` | When `true`, input signal values are recorded alongside output signals in CSV and SQLite artifacts, including tunable parameters (which `start_values.csv` still identifies with FMI causality `parameter`). Fixed parameters without a time series remain metadata-only startup values. Input storage has 10 slots. With `wait_for: false`, input events can be dropped if recorder buffers fill; `wait_for: true` makes the producer wait instead. The bundled embrace config records inputs with `wait_for: true`. Overriding a recorded tunable parameter uses the existing daemon `set_override`/`clear_override` commands with an input target and `k=0, m=<absolute value>`; `at` supports deterministic time-specific overrides. |
| `simulation.recording.record_derivatives` | `bool` | No | `false` | When `true`, exported signals gain one column per reserved derivative order (`.d1`, `.d2`, …) alongside the value, for both CSV and SQLite sinks. Derivative slots are only reserved for models declaring `maxOutputDerivativeOrder > 0`; signals without them produce no extra columns. Useful for verifying that forward-derivative values are anchored to the correct timestep. |

### `simulation.snapshot.*`

| Key | Type | Required | Default | Notes |
|---|---|---|---|---|
| `simulation.snapshot.directory` | `string` | No | *unset* | Optional checkpoint root for the control daemon; a relative value resolves against the working directory. When set, `snapshot` and `restore` paths must resolve inside it; the daemon rejects a path outside with `bad_value`. Paths are canonicalized first, so `..` and symlinks that escape the directory are rejected. An empty or absent value permits any path; the GUI then pre-fills Save paths under the system temporary directory. |

### `simulation.log.*`

| Key | Type | Required | Default | Notes |
|---|---|---|---|---|
| `simulation.log.file` | `string` | No | `simulation.run_dir/sim.log` | Base log file path (`[TIME]` supported). When omitted, log sinks write under `simulation.run_dir`; an explicit relative value resolves against the working directory. |
| `simulation.log.fmu` | `bool` | No | `false` | Enables FMU-level logging during instantiate/setup/step/terminate. Long multi-line FMU log messages are supported. |
| `simulation.log.level_terminal` | `string` | No | `debug` | Overview tier console sink. Use for immediate human-readable progress while the simulation runs. |
| `simulation.log.level_file` | `string` | No | `disable` | Overview tier plain text file sink. Uses `simulation.log.file` for the durable local summary log. |
| `simulation.log.level_json` | `string` | No | `disable` | Deep-analysis tier JSON file sink. Uses `simulation.log.file + ".json"` for the full structured archive. |
| `simulation.log.level_cutelog` | `string` | No | `disable` | Live navigation tier TCP sink. Uses `127.0.0.1:19996`. `disable` skips the sink. If the endpoint is unavailable, SSP4SIM logs a warning and continues without this sink. |
| `simulation.log.start_values` | `string` | No | `simulation.run_dir/start_values.csv` | Start-value log file. An explicit relative value resolves against the working directory (not `simulation.run_dir`); an absolute value is used as given. |

Logging level values are passed through Quill's `loglevel_from_string()`.
OpenTelemetry is the distributed observability tier and is documented in
[05-operation/monitoring.md](breakdown/05-operation/monitoring.md); it is not yet
part of the current JSON config surface.
Supported values are case-insensitive:

- `tracel3` or `trace_l3`
- `tracel2` or `trace_l2`
- `tracel1` or `trace_l1`
- `debug`
- `info`
- `notice`
- `warning`
- `error`
- `critical`
- `none`

`disable` is an SSP4SIM configuration value, not a Quill log level. Use it to
avoid creating a sink. Any other unknown value throws during simulator
construction.

Logging is initialized after the JSON config is loaded. `Simulator` creates
only the sinks whose `simulation.log.level_*` value is not `disable`, then
constructs project loggers using that sink set. If all sinks are disabled,
logger construction will fail.

The plain file and JSON sinks are independent. Enabling both writes a text log
based on `simulation.log.file` and a JSON log based on
`simulation.log.file + ".json"`. The cutelog sink expects a listener on
`127.0.0.1:19996`; if connection setup fails, only that sink is disabled.

## Validation Behavior

- Missing required keys throw configuration errors before simulation can run.
- Type mismatch (for example string where number is expected) throws type errors.
- JSON comments are accepted in config files.

## Reference Examples

- [`resources/embrace/embrace.json`](../resources/embrace/embrace.json)
- [`resources/generic_config.json`](../resources/generic_config.json)

## Minimal Example

```json
{
  "simulation": {
    "ssp": "./resources/embrace/embrace_scen.ssp",
    "start_time": 0.0,
    "stop_time": 1.0,
    "timestep": 0.01,
    "tolerance": 1e-4,
    "run_dir": "./wd/embrace",
    "recording": {
      "csv": {
        "enable": true
      },
      "sqlite": {
        "enable": true
      },
      "wait_for": true
    },
    "log": {
      "level_terminal": "info",
      "level_file": "info"
    }
  }
}
```
