# Usage
<!-- Layer: 05-operation, 01-product -->


This page covers running simulations after SSP4SIM is installed or built. For
installation steps, see [Installation](installation.md). For source builds, see
[Build From Source](build_from_source.md).

## CLI

Run `sim_app` with one JSON configuration file (the example config is in a
source checkout):

```bash
sim_app ./resources/embrace/embrace.json
```

From a source checkout, use the built executable:

```bash
./build/src/public/ssp4sim_app/sim_app ./resources/embrace/embrace.json
```

`sim_app CONFIG [--working-dir D]` uses `D` as the single base: a relative
`CONFIG` and every relative path inside it resolve against `D` (default: the
process CWD). `simulation.run_dir` (default `./wd/default` under `D`) is the
per-run output and scratch directory.

Show the embedded CLI version:

```bash
sim_app --version
```

Show usage and options:

```bash
sim_app --help
```

Simulation input is controlled by the JSON file passed to `sim_app`. The full
configuration key reference is in [Configuration](configuration.md).

## Graphical Interface

`ssp4sim-gui` is a separate local web frontend for the control daemon and for
CSV/SQLite result files. It does not replace `sim_app` and is not built by
CMake. Each release publishes a GUI wheel that depends on the exact matching
engine wheel, so one install provides the GUI, `pyssp4sim`, and `ssp4simd`:

```bash
pip install \
  https://github.com/pyssporg/ssp4sim/releases/download/vX.Y.Z/ssp4sim_gui-X.Y.Z-py3-none-any.whl
ssp4sim-gui --run ./resources/embrace/embrace.json   # private daemon, one run
ssp4sim-gui --daemon-socket /tmp/ssp4sim.sock --results-dir ./wd
ssp4sim-gui --offline --results-dir ./wd        # existing results only
```

The direct-URL dependency needs network access; install both downloaded wheels
locally when offline. From a source checkout, install the package editable with
`pip install -e src/public/ssp4sim_gui`, or run it with
`PYTHONPATH=src/public/ssp4sim_gui python -m ssp4sim_gui`. See
[GUI install and run](gui.md#install-and-run).

`--run` spawns a private `ssp4simd` and stops it on exit. The daemon loads the
config and stays `initialized`; press **Start** in the GUI to run it.
`--working-dir D` is the single base for a relative config path and every
relative path in that config (default cwd); it is forwarded to a `--run` daemon.
`--daemon-socket` defaults to `$SSP4SIM_SOCKET`, and the GUI runs offline
automatically when neither it nor `--offline` is given. `--results-dir` is
repeatable and defaults to the working directory (`--working-dir`, default cwd);
`.csv`, `.sqlite`, and `.db` artifacts are accepted. The server binds
`127.0.0.1:8765`; `--host` changes the address and a non-loopback bind requires
`--allow-remote` (there is no authentication).

See [GUI](gui.md) for the architecture, live-data caveats, security, and tests.

Example configs:

- [`resources/embrace/embrace.json`](../resources/embrace/embrace.json)
- [`resources/generic_config.json`](../resources/generic_config.json)

## Result Artifacts

SSP4SIM treats simulation results as artifacts that should be useful at three
access levels:

| Category | Current support | Main use case |
|---|---|---|
| Local database | Primary result artifact category. Supported today through SQLite WAL | Queryable local storage for viewers, bounded time-window plots, and run-to-run comparison without repeatedly parsing CSV. |
| CSV | Portable export path via `simulation.recording.csv.*` | Lowest-friction access for scripts, spreadsheets, regression fixtures, and quick inspection. |
| Remote database | Not implemented; the remote ingest interface is decided as InfluxDB Line Protocol ([result artifact strategy](breakdown/01-product/result-artifact-strategy.md)) | Central ingestion from multiple simulation sources for shared dashboards, fleet-scale comparison, and long-lived history. |

The local database is the primary result artifact because it gives the viewer a
typed, indexed query layer for recent windows and run-to-run comparison.
CSV remains the lowest-friction export for scripts and archival handoff. For
concurrent-simulation workflows with a live viewer, SQLite WAL with
per-simulation files is the correct choice because each simulation gets an
independent file, enabling parallel writes without lock contention. Remote
database output remains outside the current configuration surface.

CSV, SQLite, and future telemetry are core-owned artifact kinds; their schemas
and read rules are in [Result Artifacts](result-artifacts.md).

## SQLite Naming Convention

SQLite file naming, the `ssp4sim_run_counter` table, table naming and
sanitisation, column layout, and read-only rules are specified in
[Result Artifacts](result-artifacts.md#sqlite-artifacts).

## Concurrent Execution and Local Database Safety

**No local output format supports safe concurrent multi-writer access except
per-simulation-file SQLite WAL.** This is a fundamental constraint, not a
transient limitation:

| Backend | Concurrent-writer safe? | Reason |
|---|---|---|
| SQLite WAL (per-sim files, default when `sqlite.file` absent) | **Yes** | Each simulation gets an independent `.sqlite` file. No write-lock contention. |
| SQLite WAL (single shared file, opt-in via `sqlite.file`) | **No** | SQLite write lock is per database file, not per table. Writers serialize. Must never be used with concurrent writers. |
| CSV | **No** | File-level append race. Concurrent writes produce corrupted output. |

If you need to run multiple simulations concurrently (e.g., parameter sweeps,
Monte Carlo runs), you **must** use the SQLite WAL sink without setting
`simulation.recording.sqlite.file` — the per-simulation auto-naming is the
safe default. If you set `sqlite.file` to use a shared file, the concurrent
safety guarantee is lost and the runs must be strictly sequential. CSV and
SQLite sinks can run alongside for post-run analysis but must not be
the sole recorder in concurrent workflows.

Recording details live in [Configuration](configuration.md).

## C++ API

`Simulator` accepts either a config path (the unchanged convenience form) or a
prepared `SharedConfig` built by `from_file`, `from_string`, or `from_json`:

```cpp
#include "shared_config.hpp"
#include "cpp_api/simulator.hpp"

ssp4sim::Simulator from_file("./resources/embrace/embrace.json");

auto config = ssp4sim::SharedConfig::from_string(R"({
  "simulation": {
    "ssp": "./resources/embrace/embrace_scen.ssp",
    "start_time": 0.0,
    "stop_time": 2000,
    "timestep": 0.01,
    "tolerance": 1e-4,
    "run_dir": "./wd/from_string",
    "executor": {"method": "jacobi"}
  }
})");
ssp4sim::Simulator from_object(std::move(config));

from_file.init();
from_file.simulate();
from_object.init();
from_object.simulate();
```

Each `Simulator` owns its configuration, so several instances in one process can
run with different configurations. Two limits remain process-wide: logging sinks
are configured globally, and the SSP is still loaded from the path in
`simulation.ssp`, not from in-memory bytes.

### Synchronous C++ API

`cpp_api/simulator_core.hpp` exposes `SimulatorCore` directly. It has no worker
thread, pacing, pause, or speed: callers drive time with `step()` or
`advance_to(target_ns)`, read `sim_time_ns()`/`end_time_ns()`, and call
`finish()` to flush recording. This is the C++ counterpart of the synchronous
C ABI and the intended core for future FMU/embedded wrappers.

```cpp
#include "cpp_api/simulator_core.hpp"

ssp4sim::SimulatorCore core(std::move(config));
core.init();
core.start();
while (!core.step()) {
}
core.finish();
```

## Python API

Install the release wheel or build the Python API from source before importing
`pyssp4sim`.

```python
import pyssp4sim

sim = pyssp4sim.Simulator("./resources/embrace/embrace.json")
sim.init()
sim.simulate()
```

The wheel also installs a `pyssp4sim` command that wraps the same flow:

```bash
pyssp4sim ./resources/embrace/embrace.json
```

Show the installed Python API version:

```bash
pyssp4sim --version
```

(`-v` is an alias for `--version`.) Run `pyssp4sim --help` for usage and
options.

## Runtime Control

The C++ `Simulator`, the C API, and the Python `Simulator` expose the same
runtime control in addition to the one-shot `init()` / `simulate()` flow.
`simulate()` is exactly `start()` followed by `wait()`; its blocking behaviour
and exception mapping are unchanged.

| Operation | C++ | C ABI (`c_api/simulator_c_api.h`) | Python |
|---|---|---|---|
| Initialize | `init()` | `ssp4sim_simulator_init` | `init()` |
| Start | `start()` (blocks until running or terminal) | `ssp4sim_simulator_start` | `start()` |
| Pause / resume | `pause(at_sim_time_ns = nullopt)` / `resume()` | `ssp4sim_simulator_pause` / `..._resume` | `pause(at=None)` / `resume()` |
| Stop | `stop(at_sim_time_ns = nullopt)` | `ssp4sim_simulator_stop` | `stop(at=None)` |
| Reset | `reset()` | `ssp4sim_simulator_reset` | `reset()` |
| Snapshot | `snapshot(path)` → `bool` | `ssp4sim_simulator_snapshot` | `snapshot(path)` (raises on failure) |
| Restore | `restore(path, start = true)` | `ssp4sim_simulator_restore` | `restore(path, start = true)` |
| Set speed | `set_speed(double, at_sim_time_ns = nullopt)` | `ssp4sim_simulator_set_speed` | `set_speed(speed, at=None)` |
| Read coherent run info | `info()` → `RunInfo` | `ssp4sim_simulator_get_info` → `ssp4sim_run_info` | `info()` → `dict` |
| Wait for finish | `wait()` → `RunResult` | `ssp4sim_simulator_wait(handle, &result)` | `wait()` → `str` |
| One-shot run | `simulate()` | `ssp4sim_simulator_simulate` | `simulate()` |

**States.** The lifecycle is `created`, `initialized`, `running`, `paused`,
`stopping`, `completed`, `stopped`, `failed`. Only one run is allowed per
simulator instance (`Simulator`); a second `start()` throws, and `start()`
blocks until the run is running or terminal. A terminal outcome is monotonic:
no later `stop()` changes it. `stop()` is idempotent once `stopping` or
terminal, preserves results up to the last completed macro step, and is an
error before the run starts; stopping an unstarted run through teardown yields
`stopped`. A completed run reports the configured end time.

**Reset.** `reset()` is blocking: it stops and joins any current run, discards
per-run state, and rebuilds a fresh initialized run from the creation config.
On success the simulator is `initialized` at the configured start time, so a
later `init()` is invalid; a subsequent `start()` runs the config from the
beginning.

**Snapshot.** `snapshot(path)` is blocking and legal only while `running` or
`paused`: it returns `true` when the checkpoint is written and `false` outside
those states or when the save fails. The C ABI maps `false` to
`SSP4SIM_STATUS_RUNTIME_ERROR`; Python raises `RuntimeError`.
`restore(path, start = true)` is a blocking rebuild that loads a checkpoint into
a fresh run. A checkpoint stores FMU state, simulation time, and the resolver
frontier, but not the active overrides: after `restore` they are gone, so
re-apply any override you still need (see **Overrides**).

**Speed.** `set_speed()` takes a finite factor `>= 0`: `0` runs as fast as
possible, `1` is realtime, values above `1` run faster, and values between `0`
and `1` run slower. Speed changes only wall-clock pacing, never simulation
results.

**Read-back.** `info()` is the sole public read-back and returns one coherent
`RunInfo` with `state`, `sim_time_ns`, `speed`, `session_id`, and `artifacts`.
`session_id` is a stable per-run id, new after `reset`/`restore`; `artifacts`
lists absolute CSV/SQLite paths with the SQLite `run_id` and is empty before
`init()` or when recording is off. The C `ssp4sim_run_info` and the Python
`dict` are projections of `RunInfo` and carry only `state`, `sim_time_ns`, and
`speed` (Python: `state` as a string, `sim_time_ns` as an int, and `speed` as a
float). A null C handle returns the zero/default record and sets
`ssp4sim_last_error()`. `sim_time_ns` is the current simulation time in
nanoseconds; before the first step it is the configured `simulation.start_time`,
which can be non-zero. `speed` is the current wall-clock pace (`0` = as fast as
possible).

**Overrides.** The C++ `Simulator` exposes `set_override` and `clear_override`; the daemon adds `list_overrides`. `y = k*x + m` applies to the configured `input` or `output` side of a Real, Integer, or Boolean variable, where `x` is that side's current value. Integer results round half away from zero and saturate to int32; a Boolean result is true when nonzero. The value is overridden before it is recorded or passed on, with no promise for the opposite side. Tunable parameters are placed on the input side, so an absolute parameter set uses `side=input, k=0, m=value`; Clear restores the parameter's start value. Fixed parameters remain startup-only. Overrides require a Running or Paused run, accept an optional `at_sim_time_ns`, and are discarded by `reset`/`restore` and at terminal state. The C and Python embedding surfaces do not expose overrides yet.

**Scheduling.** `pause`, `stop`, and `set_speed` accept an optional simulation time (`at_sim_time_ns` in C++ and the C ABI, `at` in Python and the daemon). Without it the command applies at the next macro-step boundary; with it the command is deferred to the first macro-step boundary at or after that time, so activation granularity is one macro step. The C ABI adds `has_at_sim_time` and `at_sim_time_ns` to each schedulable call; C++ takes nanoseconds and Python takes seconds. `resume()` has no scheduled form. `set_override` and `clear_override` accept the same optional `at`.

**Waiting and results.** `wait()` is idempotent. In C++ it returns `RunResult`
(`Completed` or `Stopped`) and throws on failure. The C ABI
`ssp4sim_simulator_wait` returns `SSP4SIM_OK` for Completed or Stopped and
writes the `ssp4sim_run_result`; a failed run returns
`SSP4SIM_RUNTIME_ERROR` and leaves the message in `ssp4sim_last_error()`, never
a failed result with `SSP4SIM_OK`. Python returns `"completed"` or `"stopped"`
and raises `RuntimeError` on failure.

```python
import pyssp4sim

sim = pyssp4sim.Simulator("./resources/embrace/embrace.json")
sim.init()

sim.set_speed(2.0)

sim.start()  # returns when running or terminal
sim.pause()
sim.set_speed(0.5)
sim.resume()
print(sim.info())  # dict: state, sim_time_ns, speed
print(sim.wait())  # "completed" or "stopped"; raises on failure
```

The C wrapper symbols are declared in
[`c_api/simulator_c_api.h`](../src/lib/public_include/c_api/simulator_c_api.h);
`ssp4sim_simulator_destroy` releases the handle and
`ssp4sim_last_error` returns the last error message.

### Synchronous C API

[`c_api/simulator_core_c_api.h`](../src/lib/public_include/c_api/simulator_core_c_api.h) exposes the
internal `SimulatorCore` directly as `ssp4sim_simulator_core_*`. It has no worker
thread, wall-clock pacing, pause, or speed: callers drive time with `step()`
(one configured macro step) or `advance_to(target_ns)` (an exact target,
clamped to the end time), read `sim_time_ns`/`end_time_ns` with `get_info()`,
and call `finish()` to stop and flush the recorder. `destroy()` does not call
`finish()`, so callers must call `finish()` first to flush recording. Both C
ABIs share `c_api/c_api_common.h` (`ssp4sim_status` and `ssp4sim_last_error`).

```c
#include "c_api/simulator_core_c_api.h"

ssp4sim_simulator_core_handle *core = NULL;
if (ssp4sim_simulator_core_create("./config.json", &core) == SSP4SIM_STATUS_OK) {
    ssp4sim_simulator_core_init(core);
    ssp4sim_simulator_core_start(core);
    ssp4sim_step_status status;
    while (ssp4sim_simulator_core_step(core, &status) == SSP4SIM_STATUS_OK &&
           status == SSP4SIM_STEP_ADVANCED) {
    }
    ssp4sim_simulator_core_finish(core);
    ssp4sim_simulator_core_destroy(core);
}
```

## Control Daemon

`ssp4simd` is a local frontend that drives the simulation runtime
(`Simulator`) over a Unix domain socket and records results. It is always built;
see [Build From Source](build_from_source.md#control-daemon).

```bash
ssp4simd --config ./resources/embrace/embrace.json --socket /tmp/ssp4sim.sock
```

`--config` and `--socket` are both required; `--working-dir <path>` is optional
and is the single base for a relative `--config` path and every relative path
inside the config (default: the process CWD). Only the
separated `--config <path>` / `--socket <path>` forms are accepted. `-h`/`--help`
and `-v`/`--version` are also available. The socket is created with mode `0600`, a
stale socket path is replaced, a live server at the path refuses startup, and
the socket is unlinked on clean shutdown and on SIGTERM/SIGINT. One
single-threaded poll loop serves all clients, with at most eight clients
connected.

The daemon control protocol and the core result-artifact schema are the public
interfaces for external applications. See [Daemon Interface](daemon-interface.md)
for control and [Result Artifacts](result-artifacts.md) for the CSV, SQLite, and
future telemetry contract. The in-process C, C++, and Python APIs are described
above.

## Result Artifact Policy

The result artifact policy and supporting tradeoffs are documented in the
[result artifact strategy](breakdown/01-product/result-artifact-strategy.md)
and the [capabilities page](breakdown/01-product/capabilities.md).

## Logging Artifact Strategy

The logging output tiers and their intended uses are documented in the
[logging output artifact strategy](breakdown/01-product/logging-output-artifact-strategy.md).
