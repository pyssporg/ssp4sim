# ssp4sim-gui

Standalone local web GUI for the SSP4SIM daemon and result artifacts. It
controls a simulation through an `EngineBackend` and visualises CSV/SQLite
results read from disk; it does not link the engine. The engine build and the
`pyssp4sim` package do not include this GUI; install this package (or run it from
source with `PYTHONPATH`) and provide FastAPI/uvicorn.

```bash
pip install -e .
ssp4sim-gui --run /path/to/config.json            # private daemon; press Start
ssp4sim-gui --daemon-socket /tmp/ssp4sim.sock --results-dir ./wd
ssp4sim-gui --offline --results-dir ./wd          # view existing results
```

See [docs/gui.md](../../../docs/gui.md) for architecture, live-data caveats,
security, and tests. For external integration, use the daemon control channel in
[docs/daemon-interface.md](../../../docs/daemon-interface.md) and the core-owned
artifact contract in
[docs/result-artifacts.md](../../../docs/result-artifacts.md); the GUI's HTTP/SSE
routes are adapter-specific.
