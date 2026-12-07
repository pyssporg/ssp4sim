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
`--daemon-socket`
defaults to `$SSP4SIM_SOCKET`, and the GUI runs offline automatically when
neither it nor `--offline` is given. `--results-dir` is repeatable and defaults
to the current working directory; `.csv`, `.sqlite`, and `.db` artifacts are
accepted. The server binds `127.0.0.1:8765`; `--host` changes the address and a
non-loopback bind requires `--allow-remote` (there is no authentication).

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

## SQLite Naming Convention

When `simulation.recording.sqlite.file` is not set, the SQLite WAL sink
auto-generates one database file per simulation run:

- **Filename**: `{epoch_seconds}_{session_uuid}.sqlite`
  - `epoch_seconds`: Unix epoch timestamp at database open time.
  - `session_uuid`: RFC 4122 UUIDv4 generated once per `Simulator` lifetime.
- **Table names**: `I{run_id}_{model}_{storage_name}`
  - `run_id`: auto-incrementing counter persisted in the `ssp4sim_run_counter` table. Starts at 1 for fresh files, increments for appends to shared files.
  - `model` and `storage_name`: sanitized alphanumeric components from the signal storage name.
- **Example**: `1748739201_a1b2c3d4-e5f6-4789-abcd-ef0123456789.sqlite` containing tables like `I1_Consumer_output`, `I1_Aux_output`.

When `sqlite.file` is set explicitly (shared-file mode), the run counter persists
across runs: run 1 gets `I1_Consumer_output`, run 2 gets `I2_Consumer_output`, etc.
The `ssp4sim_run_counter` table enables table discovery without a metadata side-table.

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
    "working_dir": "./wd/from_string",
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
(`Simulator`) directly over a Unix domain socket; external clients use the
C and Python APIs. It is always built; see
[Build From Source](build_from_source.md#control-daemon).

```bash
ssp4simd --config ./resources/embrace/embrace.json --socket /tmp/ssp4sim.sock
```

`--config` and `--socket` are both required, and only the separated
`--config <path>` / `--socket <path>` forms are accepted. `-h`/`--help` and
`-v`/`--version` are also available. The socket is created with mode `0600`, a
stale socket path is replaced, a live server at the path refuses startup, and
the socket is unlinked on clean shutdown and on SIGTERM/SIGINT. One
single-threaded poll loop serves all clients.

The protocol is newline-delimited JSON (one object per line, maximum 1 MiB).
Every request carries `"v":1`, an optional `id`, and a string `cmd`. A response
echoes the request `id`; a `snapshot` event carries the `id` of the request that
produced it, and other events carry none. Any connected client may issue
commands; the daemon accepts at most eight clients.

**Commands.**

| `cmd` | Request fields | Success response |
|---|---|---|
| `start` | — | `ok:true` |
| `pause` | optional `at` (seconds) | `ok:true` |
| `resume` | — | `ok:true` |
| `stop` | optional `at` (seconds) | `ok:true` |
| `state` | — | `ok:true`, `state`, `sim_time` (seconds), `speed`, `session_id`, `artifacts` |
| `set_speed` | `speed` (finite, `>= 0`), optional `at` (seconds) | `ok:true` |
| `set_override` | `side` (`input` or `output`), `model`, `name`, `k`, `m` (finite), optional `at` (seconds) | `ok:true` |
| `clear_override` | `side`, `model`, `name`, optional `at` (seconds) | `ok:true` |
| `list_overrides` | — | `ok:true`, `overrides` (active `{side, model, name, k, m}` records sorted by side, model, name) |
| `reset` | — | `ok:true`, `accepted:true`; completion arrives as a `lifecycle` event |
| `snapshot` | `path` (non-empty string) | `ok:true`, `accepted:true`; completion arrives as a `snapshot` event |
| `restore` | `path` (non-empty string), optional `start` (default `true`) | `ok:true`, `accepted:true`; completion arrives as a `lifecycle` event |
| `shutdown` | — | `ok:true`, then the daemon exits |

`at` and `sim_time` are seconds.
A scheduled command activates at the first macro-step boundary at or after
`at`. Override targets are validated against the initialized graph:
`set_override`/`clear_override` return `unknown_variable` for an unknown model or
variable, and `set_override` returns `unsupported_type` for a type it cannot
scale. `list_overrides` is daemon-owned: it reports only overrides active at the
current simulation time from the daemon's timeline, so a scheduled change
appears only after its `at` is reached. `reset`, `restore`, terminal state, and
`shutdown` discard the timeline.

A response is `{"v":1,"id":<id>,"ok":true,...}` on success or
`{"v":1,"id":<id>,"ok":false,"error":{"code":"...","message":"..."}}` on
failure. Typical response error codes include `bad_json`, `bad_version`,
`bad_request`, `bad_speed`, `bad_value`, `bad_state`, `unknown_variable`,
`unsupported_type`, `unknown_command`, and `server_busy`. A lifecycle rebuild failure is reported in the `lifecycle` event
with code `reset_failed` or `restore_failed`.

**Events.** Events are pushed to every client; only `snapshot` events carry an `id`:

| `event` | Fields | Meaning |
|---|---|---|
| `state` | `state`, `sim_time`, `speed`, `session_id`, `artifacts` | A lifecycle state change. |
| `time` | `sim_time`, `speed` | Progress while running or paused, throttled to about 10 Hz. |
| `done` | `result`, `sim_time`, `session_id`, `artifacts` | Terminal outcome; `result` is `completed`, `stopped`, or `failed`. |
| `error` | `code`, `message` | A simulation failure, emitted before `done`. |
| `snapshot` | `id` (the request id, omitted when absent), `ok`, `code`, `path`, and either `bytes` (checkpoint file size) on success or `error` | A snapshot completed or failed (running or paused). `code` is `ok` on success, otherwise `run_ended` or the failure code. |
| `lifecycle` | `operation` (`reset` or `restore`), `ok`, and either `state` plus `sim_time` (seconds), or `code` plus `error` | A reset or restore finished. On failure `code` is `reset_failed` or `restore_failed` and the previous (stopped) session is kept. |

`session_id` is a per-run UUID, stable from initialization through the terminal
`done` event and different after `reset`. `artifacts` lists the files this run
records, CSV first, as absolute paths:

```json
{"kind":"csv","path":"/abs/wd/embrace/result.csv","run_id":-1}
```

`kind` is `csv` or `sqlite`; `run_id` is the SQLite internal run id and `-1`
for CSV. The fields are present in the `state` response and `state` event
while the run is live, so a late client can open the active artifact without
scanning or waiting for `done`. `time` events stay lean and carry no identity.

`time` events are droppable: a slow client can miss them and may be
disconnected. `state`, `done`, `error`, `snapshot`, and
`lifecycle` events are not droppable.

**`reset` and `shutdown`.** `reset` is asynchronous: it replies `accepted` and
runs on a background thread. While that job runs, `state` is served from the
`RunInfo` captured when the job began and `shutdown` still works, but every
mutating command (including `snapshot`) returns `server_busy`. The background
thread stops and joins any live run and calls the public `Simulator::reset()`;
the poll thread emits the old run's terminal `state` and `done` before the fresh
`initialized` state. `Simulator::reset()` replaces the session in place with a
freshly built initialized one from
the original parsed config, so no in-memory simulation state (FMUs, rings,
resolver frontiers, time, or pending snapshot requests) survives. Configured output
destinations are reused rather than deleted: CSV truncates when the new sink
opens, and an explicitly configured SQLite database is retained with a new run
id. Completion is reported by a `lifecycle` event with `operation:"reset"`.
There is one active simulation per daemon. `shutdown` joins any lifecycle job,
stops and waits for a live run, closes clients, unlinks the socket, and exits.

**`snapshot` and `restore`.** `snapshot` requires
`Running` or `Paused` and works identically in both states. The daemon owns an
async snapshot worker and a request queue, so several requests may be queued;
each one immediately replies `accepted`. The worker calls the blocking
`Simulator::snapshot(path)`, which posts one `Snapshot` action through
`ControlChannel`; the run loop consumes it at the next
macro-step boundary. Success or failure always arrives as one `snapshot` event
carrying the request `id` and a `code`. There are no snapshot progress events.
A checkpoint is a version-4 `SSP4SNAP` container: a checksummed 28-byte header,
a JSON manifest, and a payload made of self-serialized sections listed in the
manifest (one per live FMU model plus one resolver-frontier section). The
manifest carries the SSP content hash and `sim_time_ns`. The sections hold FMU
state and resolver frontiers only, never the active override set, so a restored
run starts without overrides. The checksum covers
the manifest and payload as a whole. String-valued signal
storage is carried inside the model sections with zeroed binary ranges; invalid
UTF-8 or an embedded NUL is `unsupported`. A save
writes a `<target>.part-<uuid>` temp sibling, fsyncs the temp file strictly,
renames it atomically, and attempts a best-effort parent-directory fsync, so a
partially written file never replaces a good checkpoint. A snapshot request still pending when a reset, restore, or shutdown tears down
the run is settled as `run_ended`; to discard a
completed checkpoint, delete the file manually.

When `simulation.snapshot.directory` is set, `snapshot` and `restore` reject a
`path` outside that directory with `bad_value`; paths are canonicalized first,
so `..` and symlinks that resolve outside are rejected too. When the key is
absent, any path is accepted.

`restore` is asynchronous like `reset`: it replies `accepted`, stops and joins
any live run on a background thread and calls the public
`Simulator::restore(path, false)`, which replaces the session in place from the
same config and loads the snapshot; the poll thread emits the old run's terminal
`state` and `done` before the fresh state. It requires the same SSP
(content hash); experiment timing (start, timestep, and end) comes from the live
config. On completion the `lifecycle` event with `operation:"restore"` reports
`ok:true` and the resulting `state`/`sim_time`, or `ok:false` with
`restore_failed`. With `start:false` the new run is `Initialized` and remains
stopped (`state` confirms it, and `start` works once the lifecycle event has
cleared the busy state); with the default `start:true` the poll thread starts it
once the fresh session is installed, keeping the prior run's speed (the pace is
carried into the fresh control before start, not reapplied after). All FMUs in
the SSP must declare `canGetAndSetFMUstate` and `canSerializeFMUstate`
(all-or-nothing), or restore fails. Snapshot files are build/version specific
and are not portable across FMU builds. When CSV recording is enabled, restore
writes to a new segment named `<stem>.restored-<uuid><ext>` in the same
directory, so the prior run's recorder output is preserved.

Minimal client (responses and events are read from one persistent connection):

```python
import json
import socket

sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
sock.connect("/tmp/ssp4sim.sock")
stream = sock.makefile("rw")

def call(request):
    stream.write(json.dumps({"v": 1, **request}) + "\n")
    stream.flush()
    while True:
        message = json.loads(stream.readline())
        if message.get("id") == request.get("id"):
            return message
        print("event", message)

print(call({"id": 1, "cmd": "set_speed", "speed": 2.0}))
print(call({"id": 2, "cmd": "start"}))
while True:
    message = json.loads(stream.readline())
    print("event", message)
    if message.get("event") == "done":
        break
call({"id": 3, "cmd": "shutdown"})
```

An illustrative session:

```text
$ ssp4simd --config ./resources/embrace/embrace.json --socket /tmp/ssp4sim.sock &
$ python3 control_client.py
{'v': 1, 'id': 1, 'ok': True}
{'v': 1, 'id': 2, 'ok': True}
event {'v': 1, 'event': 'state', 'state': 'running', 'sim_time': 0.0, 'speed': 2.0,
       'session_id': 'b14ec63a-...', 'artifacts': [{'kind': 'csv', 'path': '/abs/wd/result.csv', 'run_id': -1}]}
event {'v': 1, 'event': 'time', 'sim_time': 0.1, 'speed': 2.0}
...
event {'v': 1, 'event': 'done', 'result': 'completed', 'sim_time': 10.0,
       'session_id': 'b14ec63a-...', 'artifacts': [{'kind': 'csv', 'path': '/abs/wd/result.csv', 'run_id': -1}]}
```

## Result Artifact Policy


The result artifact policy and supporting tradeoffs are documented in the
[result artifact strategy](breakdown/01-product/result-artifact-strategy.md)
and the [capabilities page](breakdown/01-product/capabilities.md).

## Logging Artifact Strategy

The logging output tiers and their intended uses are documented in the
[logging output artifact strategy](breakdown/01-product/logging-output-artifact-strategy.md).
