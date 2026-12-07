# Daemon Interface
<!-- Layer: 02-architecture, 03-implementation, 05-operation -->

`ssp4simd` is the control integration point for external applications. It drives
one simulation and exposes its state. Any client — command-line tool, Python or
C++ program, test harness, metrics bridge, web backend, or GUI — uses:

1. **Control channel:** newline-delimited JSON over an `AF_UNIX` socket.
2. **Artifact references:** the daemon reports `session_id` and an `artifacts`
   list for result artifacts written by the core application. Artifact formats
   and schemas are owned by the core, not by the daemon; see
   [Result Artifacts](result-artifacts.md).

The GUI is one adapter over this contract, not the contract itself. Its HTTP
routes, browser state, and Python modules are GUI-specific; see
[GUI](gui.md). The in-process C/C++/Python API is a separate surface documented
in [Usage](usage.md#python-api).

An external interface may present any transport it needs — HTTP, REST, SSE,
WebSocket, gRPC, CLI, or a language binding — but it should wrap the daemon
protocol below and reference the core artifact contract rather than invent a
second control contract.

## Compatibility

The daemon protocol is versioned `"v": 1`. Command names, response fields, and
event names are the contract. Additive fields and events may appear in any
release; clients must ignore fields they do not use and tolerate unknown event
names. Removing or renaming a documented field or command is a breaking change.

Artifact schema and compatibility rules are core-owned and specified in
[Result Artifacts](result-artifacts.md).

## Control channel

### Transport and security

- `AF_UNIX`, `SOCK_STREAM`; the socket path comes from `--socket PATH`.
- One NDJSON object per line, UTF-8, maximum 1 MiB per line.
- One single-threaded poll loop serves all clients; at most eight clients are
  accepted.
- One active simulation per daemon.
- The socket is created with mode `0600`. A stale socket path is replaced, a
  live server at the path refuses startup, and the socket is unlinked on clean
  shutdown and on `SIGTERM`/`SIGINT`.
- `--config PATH` and `--socket PATH` are required. `--working-dir PATH` is the
  single base for the session: a relative `--config` path and every relative path
  inside the config resolve against it (default: the process CWD). `-h`/`--help`
  and `-v`/`--version` are also available.
- There is no network listener, authentication, authorization, or TLS. Every
  connected client may issue every command. Protect the socket path with
  filesystem permissions and process isolation.
- A networked or multi-user adapter is responsible for its own authentication,
  TLS, origin checks, rate limits, and command allow-list. Do not expose the
  Unix socket directly to an untrusted network.

Start the daemon with both required arguments:

```bash
ssp4simd --config ./resources/embrace/embrace.json --socket /tmp/ssp4sim.sock
```

Add `--working-dir ./runs` to resolve a relative `--config` and every relative
path inside the config there instead of the process CWD.

### Envelope

Request:

```json
{"v": 1, "id": 7, "cmd": "state"}
```

- `v` is required and must be `1`.
- `id` is optional and echoed in the response.
- `cmd` is a string naming the command.

Success response:

```json
{"v": 1, "id": 7, "ok": true, "state": "initialized", "sim_time": 0.0,
 "speed": 0.0, "session_id": "...", "artifacts": [],
 "working_dir": "/abs/base", "config_path": "/abs/config.json"}
```

Failure response:

```json
{"v": 1, "id": 7, "ok": false,
 "error": {"code": "bad_state", "message": "..."}}
```

Typical error codes are `bad_json`, `bad_version`, `bad_request`,
`bad_speed`, `bad_value`, `bad_state`, `unknown_variable`,
`unsupported_type`, `unknown_command`, and `server_busy`. A lifecycle rebuild
failure is reported in the `lifecycle` event as `reset_failed` or
`restore_failed`.

A response echoes the request `id`. A `snapshot` event also carries the `id`
of the request that produced it; other events carry no `id`.

### Commands

| `cmd` | Request fields | Success response |
|---|---|---|
| `start` | — | `ok: true` |
| `pause` | optional `at` (seconds) | `ok: true` |
| `resume` | — | `ok: true` |
| `stop` | optional `at` (seconds) | `ok: true` |
| `state` | — | `ok`, `state`, `sim_time`, `speed`, `session_id`, `artifacts`, `working_dir`, `config_path` |
| `load_config` | `path` (non-empty string) | `ok`, `config_path`, `working_dir`, `state` |
| `set_working_dir` | `path` (non-empty string, existing directory) | `ok`, `working_dir`, `config_path`, `state` |
| `set_speed` | `speed` (finite, `>= 0`), optional `at` | `ok: true` |
| `set_override` | `side` (`input`/`output`), `model`, `name`, `k`, `m` (finite), optional `at` | `ok: true` |
| `clear_override` | `side`, `model`, `name`, optional `at` | `ok: true` |
| `list_overrides` | — | `ok`, `overrides` (active `{side, model, name, k, m}` records sorted by side, model, name) |
| `reset` | — | `ok`, `accepted: true`; completion arrives as a `lifecycle` event |
| `snapshot` | `path` (non-empty string) | `ok`, `accepted: true`; completion arrives as a `snapshot` event |
| `restore` | `path` (non-empty string), optional `start` (default `true`) | `ok`, `accepted: true`; completion arrives as a `lifecycle` event |
| `shutdown` | — | `ok: true`, then the daemon exits |

`at` and `sim_time` are simulation seconds. A scheduled command activates at
the first macro-step boundary at or after `at`. `resume` is not schedulable.

Override targets are validated against the initialized graph:
`set_override`/`clear_override` return `unknown_variable` for an unknown model
or variable, and `set_override` returns `unsupported_type` for a type it cannot
scale. An override applies `y = k*x + m` to that side's current value at the
macro-step boundary; past samples are unchanged, and the transformed value is
recorded and propagated after the transform. `list_overrides` is daemon-owned
and reports only overrides active at the current simulation time, so a scheduled
change appears only after its `at` is reached. `reset`, `restore`, terminal
state, and `shutdown` discard the timeline.

`reset` and `restore` reply `accepted` and finish on a background thread. While
that job runs, `state` is served from the run captured when the job began and
`shutdown` still works, but every mutating command, including `snapshot`,
returns `server_busy`. `shutdown` joins any lifecycle job, stops and waits for a
live run, closes clients, unlinks the socket, and exits.

### Loading config and changing the base

`load_config` replaces the simulation configuration. `path` is a non-empty
string resolved against the daemon working directory when relative. The daemon
builds and initializes the replacement before swapping it in, so a parse or init
failure returns an error and leaves the current runner, `config_path`, and
`working_dir` unchanged. Success returns the resolved `config_path`, the
`working_dir`, and the resulting `state` (`initialized`). Use it to pick up file
edits; `reset` and `restore` rebuild from the in-memory config and do not re-read
the file.

`set_working_dir` changes the base that relative config and request paths
resolve against. `path` must be an existing directory. The daemon rebuilds the
runner from the current `config_path` against the new base before committing, and
returns `working_dir`, `config_path`, and `state`.

Both commands return `bad_value` for a missing, empty, or invalid `path`,
`bad_state` while the run is `running` or `paused`, and `server_busy` while a
`reset`/`restore` lifecycle operation is in progress. The `state` response
reports the active `working_dir` and `config_path`; `state` events do not carry
them.

### Reset, snapshot, and restore

`reset` replaces the session in place with a freshly built initialized session
from the in-memory config loaded at construction or by `load_config`; it does not
re-read the file. No in-memory simulation state (FMUs, rings,
resolver frontiers, time, or pending snapshot requests) survives. The poll
thread emits the old run's terminal `state` and `done` before the fresh
`initialized` state. Configured output destinations are reused rather than
deleted: CSV truncates when the new sink opens, and an explicitly configured
SQLite database is retained with a new run id. Completion is reported by a
`lifecycle` event with `operation: "reset"`.

`snapshot` requires `Running` or `Paused` and works identically in both states.
The daemon owns an async snapshot worker and a request queue, so several
requests may be queued; each one immediately replies `accepted`. The worker
calls the blocking `Simulator::snapshot(path)`, which posts one `Snapshot`
action through `ControlChannel`; the run loop consumes it at the next
macro-step boundary. Success or failure always arrives as one `snapshot` event
carrying the request `id` and a `code`. There are no snapshot progress events.

A checkpoint is a version-4 `SSP4SNAP` container: a checksummed 28-byte header,
a JSON manifest, and a payload made of self-serialized sections listed in the
manifest (one per live FMU model plus one resolver-frontier section). The
manifest carries the SSP content hash and `sim_time_ns`. The sections hold FMU
state and resolver frontiers only, never the active override set, so a restored
run starts without overrides. The checksum covers the manifest and payload as a
whole. String-valued signal storage is carried inside the model sections with
zeroed binary ranges; invalid UTF-8 or an embedded NUL is `unsupported`. A save
writes a `<target>.part-<uuid>` temp sibling, fsyncs the temp file strictly,
renames it atomically, and attempts a best-effort parent-directory fsync, so a
partially written file never replaces a good checkpoint. A snapshot request
still pending when a reset, restore, or shutdown tears down the run is settled
as `run_ended`; to discard a completed checkpoint, delete the file manually.

When `simulation.snapshot.directory` is set, `snapshot` and `restore` first
resolve a relative `path` against the daemon working directory, then reject it
with `bad_value` when the result falls outside that directory; paths are
canonicalized first, so `..` and symlinks that resolve outside are rejected too.
When the key is absent, any path is accepted.

`restore` is asynchronous like `reset`: it replies `accepted`, stops and joins
any live run on a background thread and calls the public
`Simulator::restore(path, false)`, which replaces the session in place from the
same config and loads the snapshot; the poll thread emits the old run's terminal
`state` and `done` before the fresh state. It requires the same SSP
(content hash); experiment timing (start, timestep, and end) comes from the live
config. On completion the `lifecycle` event with `operation: "restore"` reports
`ok: true` and the resulting `state`/`sim_time`, or `ok: false` with
`restore_failed`. With `start: false` the new run is `Initialized` and remains
stopped (`state` confirms it, and `start` works once the lifecycle event has
cleared the busy state); with the default `start: true` the poll thread starts it
once the fresh session is installed, keeping the prior run's speed (the pace is
carried into the fresh control before start, not reapplied after). All FMUs in
the SSP must declare `canGetAndSetFMUstate` and `canSerializeFMUstate`
(all-or-nothing), or restore fails. Snapshot files are build/version specific
and are not portable across FMU builds. When CSV recording is enabled, restore
writes to a new segment named `<stem>.restored-<uuid><ext>` in the same
directory, so the prior run's recorder output is preserved.

### Events

Events are pushed to every connected client. Only `snapshot` carries an `id`.

| `event` | Fields | Meaning |
|---|---|---|
| `state` | `state`, `sim_time`, `speed`, `session_id`, `artifacts` | Lifecycle state change. |
| `time` | `sim_time`, `speed` | Progress while running or paused, throttled to about 10 Hz. |
| `done` | `result`, `sim_time`, `session_id`, `artifacts` | Terminal outcome; `result` is `completed`, `stopped`, or `failed`. |
| `error` | `code`, `message` | Simulation failure, emitted before `done`. |
| `snapshot` | `id`, `ok`, `code`, `path`, and either `bytes` or `error` | Snapshot completed or failed. `code` is `ok`, `run_ended`, or a failure code. |
| `lifecycle` | `operation` (`reset`/`restore`), `ok`, and either `state` + `sim_time` or `code` + `error` | A reset or restore finished. |

`session_id` and `artifacts` are described under
[Artifact references](#artifact-references).

`time` events are droppable: a slow client can miss them and may be
disconnected. `state`, `done`, `error`, `snapshot`, and `lifecycle` events are
not droppable.

## Artifact references

The daemon does not define result formats. The core application writes CSV,
SQLite, and future telemetry through its recorder sinks; the daemon only
publishes references.

`session_id` is a per-run UUID, stable from initialization through the terminal
`done` event and different after `reset`. `artifacts` lists the run's artifact
references, CSV first. Today each entry is an absolute file path:

```json
[
  {"kind": "csv", "path": "/abs/wd/result.csv", "run_id": -1},
  {"kind": "sqlite", "path": "/abs/wd/run.sqlite", "run_id": 3}
]
```

`kind` identifies the core-owned artifact kind, `path` is an absolute reference,
and `run_id` is the SQLite internal run id (`-1` for CSV). The fields are
present in the `state` response and `state` event while the run is live, so a
late client can open the active artifact without scanning or waiting for `done`.

The list may contain several entries for one run; today CSV and SQLite can be
recorded together, and future core sinks may add more kinds. Consumers must
dispatch on `kind`, ignore unknown kinds and fields, and follow
[Result Artifacts](result-artifacts.md) for the schema and read rules of the
kinds they understand.

One active simulation per daemon is the current limit. Multiple simulations or
additional artifact kinds are separate evolutions: the daemon contract
advertises references, while the core artifact contract defines each kind. A
future multi-simulation daemon would need a run selector and per-run event
scoping in the control protocol; it would not change the core artifact contract.

## Client example

A minimal Python client that keeps one connection, correlates responses by
`id`, and prints events:

```python
import json
import socket

sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
sock.connect("/tmp/ssp4sim.sock")
stream = sock.makefile("rw")
next_id = 1


def event(message):
    print("event", message)


def request(cmd, **fields):
    global next_id
    request_id = next_id
    next_id += 1
    stream.write(json.dumps({"v": 1, "id": request_id, "cmd": cmd, **fields}) + "\n")
    stream.flush()
    while True:
        message = json.loads(stream.readline())
        if message.get("id") == request_id:
            return message
        event(message)


print(request("start"))
while True:
    message = json.loads(stream.readline())
    event(message)
    if message.get("event") == "done":
        break
print(request("shutdown"))
```

The core application writes artifacts while the run is live. An external reader
can use the `artifacts` path from `state` or `done` and apply the core contract
in [Result Artifacts](result-artifacts.md); it does not need the GUI or the
daemon connection to read recorded data.

## Building any external interface

The daemon deliberately offers one transport. To expose another interface,
write an adapter in a trusted process:

- Speak the NDJSON protocol above; keep request `id` correlation and separate
  events from responses.
- Reconnect with backoff when the socket is absent, and resubscribe by reading
  `state` after reconnect.
- Cache or forward `state`, `done`, `error`, `snapshot`, and `lifecycle`; treat
  `time` as advisory and droppable.
- If the adapter serves untrusted clients, add authentication, authorization,
  TLS, origin checks, a command allow-list, rate limits, and request-size
  limits.
- If the adapter exposes artifact data, enforce its own allowed result roots;
  the daemon reports absolute paths but does not sandbox reader access.
- Keep the adapter's own API versioned separately. Do not present the daemon's
  `v: 1` as the adapter's public version.

For a web interface, keep one daemon connection per backend process rather than
opening the socket per HTTP request. Multiplex request ids, stream daemon events
to browser clients over SSE or WebSocket, and serve artifact windows from disk.
The adapter owns fan-out when several clients share one daemon.

The GUI is a reference adapter: it wraps the daemon and serves an HTTP/SSE API
to its browser frontend. Those routes are GUI-specific, not the external
contract; the running GUI publishes them at `/api/docs`. Other adapters may
serve REST, GraphQL, WebSocket, Prometheus, or a message queue with different
routes and payloads.

## Limits

- One active simulation per daemon.
- At most eight clients per daemon.
- One NDJSON line is limited to 1 MiB.
- There is no authentication, TLS, or network listener in the daemon.
- No parameter mutation command; edit the configuration and `load_config`, or
  restart. `reset` rebuilds from the in-memory config, not the file.
- No single-step command.
- No event replay or history; read `state` after connecting.
- Snapshot files are build/version specific and are not portable across FMU
  builds.
- Artifact kinds, schemas, and migration rules are in
  [Result Artifacts](result-artifacts.md).

## Tests

Daemon behavior is covered by the end-to-end suite:

```bash
python -m pytest -q tests/python/test_ssp4simd.py
```

Artifact schema and reader tests are owned by
[Result Artifacts](result-artifacts.md#tests).
