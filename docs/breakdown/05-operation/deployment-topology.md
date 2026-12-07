---
id: INFO-032
type: info
title: Deployment Topology
summary: Release tarball layout, engine and GUI wheel install paths, container image, and runtime environment for SSP4SIM
date: 2026-11-11
status: current
---

# Deployment Topology

The product ships as a Linux tarball plus an engine wheel and a GUI wheel and runs from a filesystem tree.

- **Release tarball layout** (`ssp4sim-linux-x86_64-<version>/`):
  - `bin/sim_app` — CLI binary.
  - `bin/ssp4simd` — local control daemon.
  - `lib/libssp4sim.a` — static library.
  - `include/ssp4sim/` — shared public types (runtime_control.hpp, shared_config.hpp), `include/ssp4sim/cpp_api/` (simulator.hpp, simulator_core.hpp), and `include/ssp4sim/c_api/` (simulator_c_api.h, simulator_core_c_api.h, c_api_common.h).
  - `python/pyssp4sim-*.whl` — Python wheel.
  - `resources/` — embrace.json under embrace/, generic_config.json.
  - `README.md`, `LICENSE`, `RELEASE.txt`.
- **Install paths:**
  - System-wide: extract tarball to `/opt/ssp4sim/` or `/usr/local/`.
  - User-local: extract to `~/.local/ssp4sim/`.
  - Python: install the engine wheel with pip; it installs `ssp4simd` on `PATH`. The GUI wheel pulls that exact engine wheel in the same command.
  - From source: build with CMake presets and use the build output directly.
- **Container image:** built from `containers/ubuntu22-gcc13/Containerfile`; container build commands are in the build docs.
- **Runtime environment:**
  - Linux x86_64, Ubuntu 22.04 primary.
  - No environment variables required; all configuration via JSON file.
  - The `run_dir` config key is the per-run output and scratch directory (default `./wd/default`). One base serves every relative path: the daemon working directory (`--working-dir`, default cwd) resolves a relative `--config`, `load_config`, and snapshot/restore request path, and every relative path inside a config.
  - Per-run defaults are `run_dir/result.csv`, `run_dir/sim.log`, and `run_dir/start_values.csv`, with the auto-named SQLite database under `run_dir`; an explicit relative `recording.sqlite.file` or `log.start_values` resolves against the working directory, not `run_dir`.
  - `ssp4simd` binds a Unix domain socket path supplied with `--socket` (mode 0600); it opens no listening network port (`INFO-010`).
