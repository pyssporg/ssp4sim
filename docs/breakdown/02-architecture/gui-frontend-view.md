---
id: INFO-044
type: info
title: GUI frontend view
summary: Boundary, components, and protocols of the separate ssp4sim-gui frontend consuming the daemon and result artifacts
date: 2026-11-26
status: current
---

# GUI frontend view

## Purpose

The architect or operator deciding whether a GUI belongs to the engine uses this node to place the separate frontend and its interfaces; without it the breakdown wrongly implies no frontend exists or that it lives inside libssp4sim.

---

`ssp4sim-gui` is a Python package (`src/public/ssp4sim_gui/`, distribution `ssp4sim-gui`) outside `libssp4sim`: not CMake-built, no `pyssp4sim` import, no C++ linkage; the engine opens no network listener (`CON-001`). It releases as `ssp4sim_gui-<tag>-py3-none-any.whl` in lockstep with the engine tag, with an install-time dependency on the exact `pyssp4sim` wheel that also installs `ssp4simd`; that dependency changes no runtime import.

Control: browser --HTTP+SSE--> FastAPI app (loopback only, no auth) --`EngineBackend`--> `ssp4simd` over NDJSON/AF_UNIX; backends are `daemon` and `offline`; the daemon is always built.

Data: browser <-- FastAPI <-- `ResultStore` (read-only) reading wide CSV (`CsvRecorderSink`) and SQLite WAL (`SqliteWALRecorderSink`); values never cross the control channel. `EngineBackend` is the protocol seam; `ResultStore` serves bounded windows; FastAPI/SSE serves HTTP and events. UI: top control ribbon, full-height signal tree, right runs ribbon, multi-signal canvas plots and plot tabs with optional rolling-window follow, values-row remove, tabbed values/overrides/console dock, and run comparison.

Live: `state`/`done` carry a per-run `session_id` and absolute `artifacts` (CSV first) from initialization onward; the GUI opens the active artifact on connect and tails it while running/paused, then marks it finished on terminal. Older daemons fall back to artifact recency. CSV flushes every 1 s by default (`simulation.recording.csv.flush_interval`), and an explicit `0` buffers up to the 500-row ring; SQLite commits every 1 s by default (`simulation.recording.sqlite.flush_interval`) and at 10 000-row batch boundaries, so a live run's rolling window tracks the current simulation time rather than a cached end. Selection is a lazy run → model → storage → signal tree with full-path search and selected-only; checking a signal loads its full history into the active plot, unchecking removes it from all tabs and Values, legend × is active-tab only, and Values-row × or Clear selection removes everywhere. Follow fits all data by default; a positive numeric window rolls and fetches only that many seconds, returning to 0 backfills, and pan/zoom cancels it. Apply/Clear move focus to the opposite button; a row whose target is active in `list_overrides` shows Clear as the primary button and Apply as the secondary style, so all active rows are marked at once. Numeric Values rows apply engine-side `y = kx + m` overrides (`set_override`/`clear_override`) to the signal's explicit target (`input` for tunable parameter rows, `output` for output rows) and refresh the Overrides dock tab from `list_overrides`; custom targets are not exposed, and the control card sends `snapshot`/`restore`. Tunable parameters ride the input area, are recorded when `simulation.recording.record_inputs` is enabled, and use the existing override commands with `k=0, m=value`; fixed parameters remain startup-only. No single step; `--run CONFIG` spawns a private daemon for a one-off run, otherwise the GUI attaches to a daemon or is view-only; one active run per daemon. Tests: 257 CTest cases; 24 daemon end-to-end; GUI tests via `pytest -q tests/python/gui` (the HTTP API subset needs FastAPI/HTTPX). Detail: `docs/gui.md`; placement: `INFO-011`; open work: `IMP-054` (protocol compatibility, historical run manifest, dedicated parameter mutation semantics).
