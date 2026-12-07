# GUI
<!-- Layer: 01-product, 02-architecture, 05-operation -->

`ssp4sim-gui` is a separate local web frontend for controlling a simulation and
inspecting results. It is not part of the simulation engine: it talks to the
control daemon for commands and reads the CSV/SQLite result artifacts for data.
The engine keeps no GUI, no network listener, and no result-streaming path.

The boundary is recorded in the breakdown as
[INFO-044](breakdown/02-architecture/gui-frontend-view.md).

For other applications that integrate with the daemon instead of using the
browser, the supported surfaces are the daemon control channel and the result
artifacts; see [Daemon Interface](daemon-interface.md). The GUI's own HTTP/SSE
API is an adapter for its browser frontend, not the external contract.

The visual language follows
[sequence_extensions](https://github.com/pyssporg/sequence_extensions) (MIT,
Copyright (c) 2024 jkCXf9X4): a compact dark panel grid, cyan accent, a streamed
event console, and dependency-free ES-module JavaScript.

## Architecture

```text
browser ──HTTP + SSE──> ssp4sim_gui (FastAPI, 127.0.0.1)
                           ├── EngineBackend ── NDJSON / AF_UNIX ──> ssp4simd
                           └── ResultStore ──── read-only ────────> *.csv / *.sqlite
```

- **Control** crosses the `EngineBackend` protocol only
  (`status`, `send`, `subscribe`, `unsubscribe`, `close`). The daemon backend
  speaks newline-delimited JSON over an `AF_UNIX` socket; the offline backend
  disables control and leaves result viewing usable.
- **Values** never cross the daemon socket. The GUI server parses result files
  and serves bounded windows to the browser; live mode fetches only samples
  after the last seen time.
- **Swapping engines** means writing another `EngineBackend`. The result readers,
  HTTP API, and frontend do not change.

The browser talks to the GUI's own `/api/*` and `/api/events` routes; the running
server publishes that adapter-specific schema at `/api/docs`. External
applications should use the [Daemon Interface](daemon-interface.md) instead.

The daemon ships on `main` and is built by default; its protocol is
newline-delimited JSON over an `AF_UNIX` stream (see
[Daemon Interface](daemon-interface.md)).

## Install And Run

The GUI is a standalone Python package; it is not built by CMake and does not
import `pyssp4sim` at runtime. Each release tag publishes
`ssp4sim_gui-X.Y.Z-py3-none-any.whl`, whose install-time dependency is the exact
main wheel for that tag, so one command installs the GUI, `pyssp4sim`, and
`ssp4simd`:

```bash
pip install \
  https://github.com/pyssporg/ssp4sim/releases/download/vX.Y.Z/ssp4sim_gui-X.Y.Z-py3-none-any.whl
```

The GUI release version matches the engine tag. The direct-URL dependency needs
network access to fetch the engine wheel from GitHub Releases; offline or
air-gapped users install both downloaded wheels locally, or use the tarball.

From a source checkout, install the package in editable mode instead; this
stays valid and needs no released wheels. Do not `pip install` the repository
root:

```bash
python3 -m venv .venv-gui
. .venv-gui/bin/activate
pip install -e src/public/ssp4sim_gui
```

The editable install provides the `ssp4sim-gui` command and its dependencies.
Without installing the package, run it from the source tree as a module;
FastAPI and uvicorn must already be available:

```bash
PYTHONPATH=src/public/ssp4sim_gui python -m ssp4sim_gui \
  --run ./resources/embrace/embrace.json
```

When running from source, build the engine first (`cmake --build build`) so
`ssp4simd` exists; the released wheels install it on `PATH`. `--run` finds
`build/src/public/ssp4sim_server/ssp4simd` automatically; otherwise it uses
`--daemon`, `$SSP4SIM_DAEMON`, or `ssp4simd` on `PATH`. The private daemon
inherits the GUI's working directory (or receives `--working-dir`), so a relative
`--run` config path and every relative path in that config resolve from there.

From source, start the daemon, then the GUI:

```bash
./build/src/public/ssp4sim_server/ssp4simd \
  --config ./resources/embrace/embrace.json \
  --socket /tmp/ssp4sim.sock

ssp4sim-gui \
  --daemon-socket /tmp/ssp4sim.sock \
  --results-dir ./wd \
  --port 8765
```

Open <http://127.0.0.1:8765/>. Use `--no-browser` to suppress the automatic
browser launch. `--config ./resources/embrace/embrace.json` additionally adds the
configured `run_dir` (resolved against the working directory) to the result
roots and shows the configured start/stop/timestep.

`--working-dir D` is the single base for a relative config path and every
relative path in that config, and for the default result roots (default: the
current directory). It is forwarded to a `--run` daemon; an
attached daemon keeps its own base, which the GUI reads from `state` for the
snapshot default and after Open. Without `--results-dir`, the GUI initially
scans the GUI working directory.

For a one-off run, the GUI can own the daemon:

```bash
ssp4sim-gui --run ./resources/embrace/embrace.json
```

The daemon loads the config and stays `initialized`; press **Start** in the GUI
to run it. The GUI keeps the daemon alive and shows its results until you exit.

View existing artifacts without a daemon:

```bash
ssp4sim-gui --offline --results-dir ./wd
```

`--results-dir` is repeatable and defaults to the working directory
(`--working-dir`, default cwd); the store accepts `.csv`, `.sqlite`, and `.db`
artifacts. Every path the GUI opens must resolve inside one of these roots.

`--daemon-socket` defaults to `$SSP4SIM_SOCKET`; with neither `--offline` nor a
daemon socket the GUI starts offline automatically. The server binds to
`127.0.0.1:8765`; `--host` changes the bind address, and a non-loopback address
is refused unless `--allow-remote` is given because the GUI has no
authentication.

## What The UI Does

| Area | Capability |
|---|---|
| Control | Start, pause, resume, stop, reset, set speed, save/restore a snapshot, and live state/time read-out |
| Config | Open a JSON config through the daemon (`load_config`), updating result roots, snapshot default, and run settings; rejected while running or paused |
| Runs | Discover result files under the roots, open a path, keep several runs open, close them |
| Signals | Lazy run → model → storage → signal tree, full-path search, selected-only, expand/collapse; checking a signal adds it to the active plot; string signals are value-only |
| Plots | Canvas time-series with several signals per plot, several plot tabs, fit/zoom/pan, normalize; Follow fits all history by default, and a positive numeric Window (s) rolls that many seconds |
| Compare | The same signal from two runs is two distinct series; legend labels include the run |
| Values | Latest value and timestamp per selected signal, larger read-out, inline `k`/`m` Apply/Clear for an engine override, and a `×` remove action |
| Overrides | Engine-side per-row Apply/Clear with an explicit signal target (`input` for parameter/input rows, `output` for output rows); the Overrides dock tab lists the `list_overrides` timeline; no manual target form or local plot transform |
| Console | On-demand dock tab for daemon events, command responses, and fetch errors; unread dot while hidden |

Live plotting polls the active run every second and appends only new samples;
adding a plotted signal loads all history from its first sample. Follow is
enabled by default and fits all history; a positive Window (s) rolls the view
over that many seconds of the newest data and fetches only that window.
Returning Window to 0 backfills full history. Panning, zooming, or using Fit
cancels follow until you press Follow.
On every state poll, the GUI consumes the daemon's optional `session_id` and
absolute `artifacts`, opens the active CSV/SQLite artifact immediately, and
tails it while the run is `running` or `paused`. It does not wait for `done`,
so a GUI that connects mid-run still lands on the right file. The `done` event
reuses the same snapshot for a final fetch and marks the run finished. Repeated
polls never reopen the same session; a new `session_id` on the same path resets
that run's samples. Older daemons without the snapshot keep the scan/refresh
fallback.

## Layout

The control strip sits under the top bar, the signal tree fills the left column,
and the runs ribbon is on the right. The plot legend/toggle strip sits above the
canvas, so it never covers the axes; the centre stacks the plot over a dock with
`Values`, `Overrides`, and `Console` tabs. `Values` is the default tab, so the
table gets the dock's full width and height; `Overrides` lists the active
override timeline and fills the panel area, and `Console` is opened on demand
and shows an unread dot for new events. Per-tick `time` events are not written
to the console.

Legend rows and Values rows use the source's human-readable `label`; for SQLite
a recorded column such as `I1_Consumer_output.y` displays as `Consumer.y`, so
the `I<run_id>_` table prefix does not consume the strip's 220 px ellipsis. The
full table-qualified name stays available as the Values row title and signal
key/name. A single plotted run shows only the signal `label` in the legend; when
two or more distinct runs are plotted, the visible text adds the run label
(`${runLabel} — ${label}`) so same-named signals stay distinguishable. Each
legend row keeps the full `run — label` text in its `title` and `aria` state.

## Variable Selection And Overrides

Signals are grouped as **run → model → storage → signal**. SQLite runs also show
a compact role badge (`input`, `output`, or `parameter`; `calculatedParameter` is
shown as `parameter`) read from `start_values.csv`. CSV runs stay role-neutral
because their artifact does not carry role metadata.
Opening a run fetches its signal metadata once; the two-second discovery poll
omits it, so a large run list does not resend every signal name. The tree is
lazy: models and storages collapse, a deep group renders at most 200 leaves and
offers "Show more", and the search box filters across the full path, name,
label, group, kind, and causality while auto-expanding matches. **Selected only**
narrows the tree to the current selection. Checking a signal adds it to the
active plot immediately and to the values table. Unchecking it in the tree
removes it from
every plot tab and the Values panel. The legend × removes it from the active tab
only and leaves it selected while another tab still plots it; the Values row ×
removes it everywhere. Clear selection clears every plot and the whole
selection. The plot status shows the active tab's series count and
follow/window state after each change.

Every numeric Values row has inline `k` and `m` inputs plus Apply and Clear.
Apply sends `set_override` for the row's explicit target from its signal
metadata: parameter rows use `side: "input"` with `k` defaulting to `0` and `m`
to the current value; recorded input rows also use `side: "input"` with
`1`/`0` defaults, while output rows keep `side: "output"` with `1`/`0`
defaults. Clear sends `clear_override` for the same `(side, model, name)`
target. The engine applies `y = k x + m` at the next macro-step boundary, so
past samples and already-plotted history are unchanged; only new simulated
values reflect the override. This requires a running or paused run. After a
successful Apply or Clear, keyboard focus moves to the opposite button. A row
whose explicit target appears in `list_overrides` shows Clear as the primary
button and Apply as the secondary style, so every active row is marked at once
without relying on focus. The engine also accepts `at` for deterministic
time-specific overrides; the per-row controls do not set it.

When overrides are active, the **Overrides** dock tab lists the daemon's
`list_overrides` timeline (`side model.name: y = kx + m`) and refreshes after
each row Apply or Clear. The GUI uses the target fields supplied by the
result source, including the input-side target of recorded parameter rows; there
is no target-discovery call or manual target form. Row overrides still require
an initialized scalar target, and `unknown_variable`, `unsupported_type`,
`bad_state`, and `bad_value` surface as toasts.

The control card's state row saves and restores whole-simulation checkpoints:
Save sends `snapshot(path)` and Restore sends `restore(path, start=true)`.
The path field is pre-filled with a timestamped checkpoint under
`/api/config`'s `snapshot_default_dir`, which is the configured
`simulation.snapshot.directory` when set, otherwise the system temporary
directory; a relative configured directory resolves against the daemon working
directory, and a blank field falls back to the same default when Save is pressed.
A relative Save/Restore path resolves against the daemon working directory before
the daemon checks it against that snapshot directory.
Save waits for the correlated `snapshot` event, and Stop/Reset stay disabled
until it arrives, so a checkpoint cannot be silently cancelled by retiring the
run.
Snapshot is accepted only while running or paused, and only for FMUs that
support get/set and serialization of FMU state; a failed snapshot arrives as a
`snapshot` event. Restore rebuilds the run from the checkpoint and requires the
same SSP content. Reset and Restore wait for any in-progress lifecycle event,
and all mutating controls stay disabled while one is pending, so a Restore
issued after Reset does not race the daemon into `server_busy`. A checkpoint
does not store active Values/Overrides Apply entries, so Restore starts with no
overrides; re-apply them afterward.

The Config row's status span shows one line, `working dir: <path>`, for the
daemon's active working directory; the loaded config path stays in the Open
input, not in that span.

The control card's **Config** row opens a JSON config through the daemon
(`POST /api/config {path}` → `load_config`). A relative `path` resolves against
the daemon working directory. The daemon builds and initializes
the replacement before swapping it in, so a bad config leaves the current runner
unchanged. On success the GUI re-reads the config, replaces its result roots with
that config's `run_dir`/CSV paths under the daemon working directory, and
updates the snapshot default and run settings. Open is rejected while the run is
running or paused, or during reset/restore.

## Result Artifacts And Live Data

The GUI reads what the recorder writes; it does not add a result API to the
engine:

- **CSV** (`CsvRecorderSink`): wide table `time,<signal>,...`, comma-space
  separators, empty cell = not recorded. The source tails complete lines only,
  so a partially written final line stays buffered.
- **SQLite** (`SqliteWALRecorderSink`): one table per storage area named
  `I<run_id>_<model>_<storage>`, with `timestamp_ns` and `simulation_time_s`.
  Tables have no indexes; time-window queries scan.
- **`start_values.csv`** beside a SQLite artifact supplies each connector's FMI
  causality; when it is absent, SQLite falls back to the `input`/`output` storage
  suffix. Tunable parameters are recorded as time series when
  `simulation.recording.record_inputs` is enabled and appear under
  `model > parameters`; fixed parameters without a series keep metadata-only
  rows read from this file. CSV sources do not read the sidecar.

The bundled `resources/embrace/embrace.json` records SQLite so the signal tree
can show FMI roles and parameter rows; it sets a 0.2 s flush interval and records
inputs. SQLite is readable while a run is in progress (WAL): the sink commits
periodically (`simulation.recording.sqlite.flush_interval`, default 1 s) and
whenever 10,000 rows accumulate, so live plots advance at a bounded cadence.

For smooth realtime plots, prefer CSV with a wall-clock flush interval:

```json
{
  "simulation": {
    "recording": {
      "csv": { "enable": true, "interval": 0.0, "flush_interval": 0.2 }
    }
  }
}
```

The default `flush_interval` is 1 s. With an explicit `0`, CSV rows sit in a
500-row ring and only reach disk when the ring wraps (or the run stops), so a
live plot advances in ~500-row chunks and can look frozen even though the
simulation is still running. A paced `speed` (for example `1.0`) makes updates
observable in real time.

The daemon publishes a per-run `session_id` and absolute artifact paths in
`state` and `done`; this is identity for the active run, not a full run
manifest. Use `simulation.run_dir` per run or a `[TIME]` token in
`simulation.recording.csv.file`; otherwise each run overwrites
`run_dir/result.csv` and clients must use the new `session_id` to tell the
runs apart.

The complete read-only contract for these files, including the SQLite schema and
run identity rules, is in [Result Artifacts](result-artifacts.md).

## Security

- The server binds to `127.0.0.1` by default. A non-loopback bind requires
  `--allow-remote`; there is no authentication, so do not expose it.
- The daemon socket is owner-only (`0600`) and local.
- Result paths are confined to the configured roots after canonicalisation.
- Commands are whitelisted to `start`, `pause`, `resume`, `stop`, `reset`,
  `set_speed`, `set_override`, `clear_override`, `list_overrides`, `snapshot`,
  `restore`, `state`, and `shutdown`.

## Tests

```bash
python -m pytest -q tests/python/gui
```

The reader, backend, and static-asset tests use the standard library only. The
HTTP API tests skip unless FastAPI and HTTPX are importable; install the GUI
package (or its dependencies) to run them.

## Limits

- Configuration and fixed parameters are not set by a parameter command. Edit
  the JSON and use **Open** (`load_config`), or restart the daemon; `reset`
  rebuilds from the in-memory config and does not re-read the file.
- In SQLite runs, tunable parameters are recorded as time series when
  `simulation.recording.record_inputs` is enabled, so they are selectable and
  plottable under `model > parameters`. Fixed parameters that are not recorded
  are listed in the signal tree from `start_values.csv` as metadata-only rows:
  the row shows `not recorded`, its checkbox is disabled, and the Values panel
  never requests a series for it. CSV runs have no parameter rows.
- There is no single-step command over the daemon.
- Three run modes: `--run CONFIG` spawns a private `ssp4simd`, leaves the run
  `initialized` for the GUI Start button, and shuts the daemon down on exit (it
  cannot be combined with `--daemon-socket`,
  and `--config` may only repeat the same file); `--daemon-socket PATH` attaches
  to a running daemon; with neither, the GUI is view-only. The daemon executable
  is `--daemon PATH`, else `$SSP4SIM_DAEMON`, else `ssp4simd` on `PATH`, else
  the in-tree build path `build/src/public/ssp4sim_server/ssp4simd`; the
  private daemon inherits the GUI's working directory or receives
  `--working-dir`, so a relative config path and every relative path in that
  config resolve there.
- Engine speed `0` means as fast as possible and is shown as `unlimited`. The
  speed box suggests `1.0` (realtime) while the engine is unlimited; type a
  value and press Set or Enter to apply it. Entering `0` keeps unlimited.
- One active simulation per daemon.
- Engine overrides need an explicit `(side, model, name)` target; per-row Apply
  uses the target fields from the signal metadata (`input` for parameter rows,
  `output` for output rows). The GUI has no target-discovery call or manual
  target form, so custom targets are not exposed; `at` scheduling is available
  on the daemon/API for deterministic time-specific overrides, and
  `list_overrides` shows only the active daemon timeline.
- Snapshot/restore require a running or paused run and FMUs that can serialize
  state; the bundled `embrace` models do not, so a snapshot fails with an engine
  error. The configured `simulation.ssp` path must also exist exactly as
  written for the snapshot fingerprint.
- A snapshot stores FMU state, time, and resolver frontiers, not the active
  override set; overrides are not restored with the checkpoint.
- CSV does not escape commas, quotes, or newlines in signal names/string values.
