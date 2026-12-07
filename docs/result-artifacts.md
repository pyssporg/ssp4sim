# Result Artifacts
<!-- Layer: 01-product, 02-architecture, 03-implementation, 05-operation -->

Result artifacts are produced and owned by the core application: the simulator,
its data recorder, and the recorder sinks. They are not owned by `ssp4simd` or
by the GUI. The daemon only advertises per-run artifact references; the GUI and
external applications only read them.

CSV, SQLite, and future telemetry are separate artifact kinds with their own
data form, identity, and delivery semantics. One run may produce several kinds
at once, and the kinds need not share a schema or a transport.

## Ownership and boundaries

- **Core writes.** `DataRecorder` and its sinks create and append artifacts
  while the simulation runs. The daemon embeds the simulator and therefore
  causes writes, but it does not define artifact formats.
- **Daemon references.** The daemon reports `session_id` and an `artifacts` list
  in `state` and `done`; each entry is a reference, currently
  `{kind, path, run_id}`. The daemon does not parse, transform, or serve values
  from the artifact.
- **Clients read.** The GUI and external readers open artifacts read-only and
  dispatch on `kind`. They must not infer artifact semantics from the daemon
  protocol.
- **Extension point.** A new telemetry or storage backend is a recorder sink in
  the core application. It adds a `kind`, a data form (file, database, stream,
  or remote ingest), an identity, and a read contract to this page. The daemon
  control protocol does not need a new command for it.
- **Multiple artifacts.** One run can record CSV and SQLite at the same time,
  and future sinks may add more entries. The daemon's `artifacts` list is a
  list, not a single file; consumers must tolerate several entries and ignore
  kinds they do not understand.

## CSV artifacts

Written by `CsvRecorderSink`:

- One wide table: header `time,<signal>,...`.
- Fields are separated by `", "` (comma and space); parse with
  `skipinitialspace`.
- An empty field means the signal was not recorded at that time.
- `time` is simulation seconds, ascending.
- Rows are appended. A live writer may leave a partial final line; readers must
  ignore the tail after the last newline until the next refresh.
- There is no metadata row and no escaping of commas, quotes, or newlines inside
  signal names or string values.
- Default path is `simulation.run_dir/result.csv`. An explicit
  `simulation.recording.csv.file` overrides it; a relative value resolves against
  the daemon working directory and an absolute value is used as given.

## SQLite artifacts

Written by `SqliteWALRecorderSink`:

- The database uses WAL mode. A live writer leaves `-wal` and possibly `-shm`
  sidecars; readers must ignore them as artifacts and open the database itself.
- Open read-only, for example `file:/abs/run.sqlite?mode=ro` with
  `PRAGMA query_only = ON`.
- `ssp4sim_run_counter(run_id INTEGER PRIMARY KEY)` holds the run ids allocated
  in this file. Each open/reset that records to an explicitly configured file
  appends a new, larger `run_id`.
- One table per storage area, named:

  ```text
  I<run_id>_<sanitized_model>_<sanitized_storage>
  ```

  Every non-alphanumeric character in the model and storage names becomes `_`;
  an empty component becomes `default`. The storage part is split from the
  model on the first `.` before sanitisation, so the original separator is not
  recoverable from the table name.
- Fixed columns, in order:

  ```sql
  "timestamp_ns"      INTEGER NOT NULL,
  "simulation_time_s" REAL    NOT NULL
  ```

  `timestamp_ns` is raw nanoseconds; `simulation_time_s` is simulation seconds.
- One column per recorded variable, using the local variable name with the
  model prefix removed. Every variable column is `NOT NULL`:
  - `REAL` for real values;
  - `INTEGER` for integer, enumeration, and boolean values;
  - `TEXT` for strings.
- When derivative recording is enabled and the model declares interpolation
  orders, additional `<variable>.dN` columns of type `REAL NOT NULL` appear.
- There are no indexes, no primary key on data tables, and no metadata table
  beyond `ssp4sim_run_counter`. Time-window queries scan.
- The writer commits every 10,000 rows or at the configured
  `simulation.recording.sqlite.flush_interval`, whichever comes first, and
  checkpoints at stop. A reader therefore sees data at that cadence, not per
  simulation step.
- There is no schema migration, no `PRAGMA user_version`, and no upgrade path.
  Compatibility is by convention: readers must ignore unknown tables and
  columns, and writers only add new run ids and tables.

To select a run, read `MAX(run_id)` from `ssp4sim_run_counter` for the newest
run, or use the `run_id` advertised in the daemon's `artifacts` entry. Then
select the tables whose name starts with `I<run_id>_`.

Default file name is `<epoch_seconds>_<session_uuid>.sqlite` under
`simulation.run_dir` (default `./wd/default`).
`simulation.recording.sqlite.file` overrides it; an explicit relative value
resolves against the daemon working directory (not `simulation.run_dir`), and an
absolute value is used as given. Relative config paths, including
`simulation.run_dir` itself, resolve against the working directory
(`--working-dir`, default process CWD). With an explicit file name, consecutive
runs share one database and are distinguished by `run_id`.

### Roles sidecar

A SQLite artifact may have `start_values.csv` in the same directory. It records:

```text
causality_int, qualified.name, value
```

`causality_int` follows FMI 2.0: `0` parameter, `1` calculatedParameter,
`2` input, `3` output, `4` local, `5` independent. The sidecar supplies
connector causality and the metadata-only parameter rows. CSV artifacts do not
use it.

## Run identity

Three identifiers appear around artifacts:

- **SQLite `run_id`** is the integer in `ssp4sim_run_counter` and in table
  names. It identifies one run inside one database and is reported by the
  daemon as `run_id`.
- **`session_id`** is the daemon's per-run UUID. It is stable from
  initialization through the terminal `done` event and changes after `reset`.
  It identifies the run across all of its artifacts.
- **CSV has no database run id.** The daemon reports `run_id: -1` for a CSV
  artifact. Use `session_id` plus the file path to correlate CSV output.

A path is not durable identity: moving, copying, or rewriting an artifact
changes path-derived identity. Persist `session_id` and, for SQLite, the
integer `run_id` when identity must outlive the run.

## Future telemetry

Remote or streaming telemetry is a core-owned sink category, not a daemon
feature. It is not implemented today. The remote database direction is decided
as InfluxDB Line Protocol in the
[result artifact strategy](breakdown/01-product/result-artifact-strategy.md);
the current configuration surface has no remote output.

When such a sink is added, the core contract must define:

- its `kind` and identity fields in the daemon `artifacts` reference;
- whether it is a file reference, a network endpoint, or a stream;
- its delivery guarantees, backpressure behavior, and read/query interface;
- its versioning and failure reporting.

The daemon control protocol should remain unchanged: it forwards references,
and consumers dispatch on `kind`. A future non-file sink must therefore extend
the reference shape in a backward-compatible way, or provide a local descriptor
that existing clients can ignore.

## Reading rules

- Open artifacts read-only; never create, modify, or checkpoint them.
- Enforce your own allowed result roots when serving untrusted users; the core
  reports absolute paths but does not sandbox reader access.
- Tolerate unknown artifact kinds, tables, and columns.
- Do not assume a single artifact per run; iterate the daemon's `artifacts`
  list.

## Tests

The SQLite writer contract is in `tests/lib/core/test_sqlite_recorder.cpp` and
runs under the C++ test runner described in [Tests](../tests/README.md).

The Python readers are covered by:

```bash
python -m pytest -q tests/python/gui/test_results_sqlite.py \
  tests/python/gui/test_results_csv.py tests/python/gui/test_results_store.py
```
