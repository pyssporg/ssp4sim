"""Launcher: ``ssp4sim-gui`` or ``python -m ssp4sim_gui``."""

from __future__ import annotations

import argparse
import ipaddress
import json
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time
import webbrowser
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

from .backends.daemon import DaemonBackend
from .backends.offline import OfflineBackend
from .results.store import ResultStore

DEFAULT_HOST = "127.0.0.1"
DEFAULT_PORT = 8765
_DAEMON_STOP_TIMEOUT = 5.0


def _is_loopback(host: str) -> bool:
    if host in ("localhost",):
        return True
    try:
        return ipaddress.ip_address(host).is_loopback
    except ValueError:
        return False


def _read_simulation(config: Path) -> Dict[str, Any]:
    try:
        document = json.loads(config.read_text(encoding="utf-8"))
    except (OSError, ValueError) as exc:
        print(f"ssp4sim-gui: cannot read config {config}: {exc}", file=sys.stderr)
        return {}
    simulation = document.get("simulation", {}) if isinstance(document, dict) else {}
    if not isinstance(simulation, dict):
        return {}
    keys = (
        "ssp",
        "start_time",
        "stop_time",
        "timestep",
        "run_dir",
        "speed",
        "recording",
        "snapshot",
    )
    return {key: simulation[key] for key in keys if key in simulation}


def _live_flush_warning(simulation: Dict[str, Any]) -> Optional[str]:
    recording = simulation.get("recording")
    csv = recording.get("csv") if isinstance(recording, dict) else None
    if not isinstance(csv, dict) or csv.get("enable", True) is False:
        return None
    if "flush_interval" not in csv or csv.get("flush_interval"):
        return None
    return (
        "recording.csv.flush_interval is explicitly 0; live CSV plots may "
        "stall until about 500 rows are buffered."
    )


def _config_roots(
    config: Path,
    simulation: Dict[str, Any],
    base: Optional[Path] = None,
) -> List[Path]:
    """Best-effort result directories implied by a simulation config.

    Relative paths resolve against ``base`` (the GUI working directory, or the
    daemon's when a ``--run`` daemon is given ``--working-dir``). Absolute paths
    are used as-is. ``base`` defaults to the process cwd for callers that do not
    have one.
    """

    roots: List[Path] = []
    base = Path(base) if base is not None else Path.cwd()
    working = simulation.get("run_dir")
    if isinstance(working, str) and working:
        candidate = Path(working)
        roots.append(candidate if candidate.is_absolute() else base / candidate)
    recording = simulation.get("recording")
    if isinstance(recording, dict):
        csv = recording.get("csv")
        if isinstance(csv, dict) and isinstance(csv.get("file"), str) and csv["file"]:
            candidate = Path(str(csv["file"]).replace("[TIME]", ""))
            if candidate.suffix.lower() == ".csv":
                roots.append(candidate.parent if candidate.is_absolute() else base / candidate.parent)
    return roots


def _in_tree_daemon() -> Optional[str]:
    # Editable/source runs: the package lives at src/public/ssp4sim_gui/ssp4sim_gui.
    candidate = (
        Path(__file__).resolve().parents[4]
        / "build/src/public/ssp4sim_server/ssp4simd"
    )
    return str(candidate) if candidate.is_file() else None


def resolve_daemon(explicit: Optional[Path]) -> Optional[str]:
    """Resolve the daemon executable: explicit, env var, PATH, in-tree build."""

    if explicit is not None:
        return str(explicit)
    configured = os.environ.get("SSP4SIM_DAEMON")
    if configured:
        return configured
    found = shutil.which("ssp4simd")
    if found:
        return found
    return _in_tree_daemon()


def _spawn_daemon(
    daemon: str,
    config: Path,
    working_dir: Optional[Path] = None,
) -> Tuple[subprocess.Popen, Path]:
    socket_dir = Path(tempfile.mkdtemp(prefix="ssp4sim-gui-"))
    socket_dir.mkdir(parents=True, exist_ok=True)
    socket_path = socket_dir / "daemon.sock"
    command = [daemon, "--config", str(config)]
    if working_dir is not None:
        command.extend(["--working-dir", str(working_dir)])
    command.extend(["--socket", str(socket_path)])
    try:
        process = subprocess.Popen(command)
    except BaseException:
        shutil.rmtree(socket_dir, ignore_errors=True)
        raise
    return process, socket_dir


def _stop_daemon(process: Optional[subprocess.Popen]) -> None:
    if process is None:
        return
    process.terminate()
    try:
        process.wait(timeout=_DAEMON_STOP_TIMEOUT)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait(timeout=_DAEMON_STOP_TIMEOUT)


def create_app(*args: Any, **kwargs: Any) -> Any:
    """Import the FastAPI app lazily so the launcher imports without web deps."""

    from .app import create_app as factory

    return factory(*args, **kwargs)


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="ssp4sim-gui",
        description="Local web GUI for ssp4sim daemon control and result files.",
    )
    parser.add_argument(
        "--daemon-socket",
        type=Path,
        default=None,
        help="AF_UNIX socket of ssp4simd (default: $SSP4SIM_SOCKET)",
    )
    parser.add_argument(
        "--results-dir",
        type=Path,
        action="append",
        default=[],
        help="directory to scan for .csv/.sqlite result files (repeatable)",
    )
    parser.add_argument(
        "--config",
        type=Path,
        help="simulation JSON config, used to pre-fill result directories and run settings",
    )
    parser.add_argument(
        "--working-dir",
        type=Path,
        default=None,
        metavar="PATH",
        help="base directory for relative config paths (default: current directory)",
    )
    parser.add_argument(
        "--run",
        type=Path,
        metavar="CONFIG",
        help="spawn a private ssp4simd for this config, start it, and stop it on exit",
    )
    parser.add_argument(
        "--daemon",
        type=Path,
        metavar="PATH",
        help="ssp4simd executable to spawn with --run (default: $SSP4SIM_DAEMON, PATH, or in-tree build)",
    )
    parser.add_argument("--host", default=DEFAULT_HOST, help="bind address (default 127.0.0.1)")
    parser.add_argument("--port", type=int, default=DEFAULT_PORT, help="bind port (default 8765)")
    parser.add_argument(
        "--offline",
        action="store_true",
        help="no control channel; only open and plot existing result files",
    )
    parser.add_argument(
        "--allow-remote",
        action="store_true",
        help="permit binding to a non-loopback address (the GUI has no authentication)",
    )
    parser.add_argument("--no-browser", action="store_true", help="do not open a browser")
    return parser


def main(argv: Optional[List[str]] = None) -> None:
    args = build_parser().parse_args(argv)

    if not _is_loopback(args.host) and not args.allow_remote:
        print(
            "ssp4sim-gui: refusing to bind to a non-loopback address without "
            "--allow-remote; the GUI can command the engine and has no authentication.",
            file=sys.stderr,
        )
        raise SystemExit(2)

    if args.run is None and args.daemon_socket is None:
        configured_socket = os.environ.get("SSP4SIM_SOCKET")
        if configured_socket:
            args.daemon_socket = Path(configured_socket)

    if args.run is not None and args.daemon_socket is not None:
        print(
            "ssp4sim-gui: --run manages its own daemon socket; "
            "do not combine it with --daemon-socket.",
            file=sys.stderr,
        )
        raise SystemExit(2)

    working_dir = Path(args.working_dir) if args.working_dir is not None else Path.cwd()
    config_arg = args.run if args.run is not None else args.config
    config: Optional[Path] = None
    if config_arg is not None:
        config = config_arg if config_arg.is_absolute() else working_dir / config_arg
        config = config.resolve()
    daemon: Optional[str] = None
    if args.run is not None:
        other_config = args.config
        if other_config is not None:
            other_effective = (
                other_config if other_config.is_absolute() else working_dir / other_config
            ).resolve()
            if other_effective != config:
                print(
                    "ssp4sim-gui: --config and --run name different files; "
                    "use --run alone to select the config.",
                    file=sys.stderr,
                )
                raise SystemExit(2)
        daemon = resolve_daemon(args.daemon)
        if daemon is None:
            print(
                "ssp4sim-gui: cannot find ssp4simd; pass --daemon, set "
                "SSP4SIM_DAEMON, or put ssp4simd on PATH.",
                file=sys.stderr,
            )
            raise SystemExit(2)

    simulation: Dict[str, Any] = {}
    roots: List[Path] = list(args.results_dir)
    if config:
        simulation = _read_simulation(config)
        warning = _live_flush_warning(simulation)
        if warning:
            print(f"ssp4sim-gui: warning: {warning}", file=sys.stderr)
        roots.extend(_config_roots(config, simulation, base=working_dir))
    if not roots:
        roots = [working_dir]

    seen: set = set()
    unique_roots: List[Path] = []
    for root in roots:
        resolved = root.resolve()
        if resolved not in seen:
            seen.add(resolved)
            unique_roots.append(resolved)

    store = ResultStore(unique_roots)

    daemon_process: Optional[subprocess.Popen] = None
    socket_dir: Optional[Path] = None
    backend: Any = None

    def cleanup() -> None:
        if backend is not None:
            backend.close()
        if daemon_process is not None:
            _stop_daemon(daemon_process)
        if socket_dir is not None:
            shutil.rmtree(socket_dir, ignore_errors=True)

    def on_signal(_signum: int, _frame: Any) -> None:
        # uvicorn restores and re-raises the signal after a graceful shutdown.
        cleanup()
        raise SystemExit(0)

    previous_handlers: Dict[int, Any] = {}
    try:
        if args.run is not None:
            try:
                daemon_process, socket_dir = _spawn_daemon(
                    daemon,
                    config,
                    working_dir=working_dir if args.working_dir is not None else None,
                )
            except OSError as exc:
                print(f"ssp4sim-gui: cannot start {daemon}: {exc}", file=sys.stderr)
                raise SystemExit(2)
            backend = DaemonBackend(str(socket_dir / "daemon.sock"))
        elif args.offline or args.daemon_socket is None:
            detail = "started with --offline" if args.offline else "no --daemon-socket; control disabled"
            backend = OfflineBackend(detail=detail)
        else:
            backend = DaemonBackend(args.daemon_socket)

        app = create_app(
            backend,
            store,
            simulation=simulation,
            config_path=str(config_arg) if config_arg else None,
            working_dir=str(working_dir),
        )

        url = f"http://{args.host}:{args.port}/"
        print(f"ssp4sim-gui {url}")
        if args.run is not None:
            print("  backend : starting private ssp4simd")
        else:
            print(f"  backend : {backend.status()}")
        for root in unique_roots:
            print(f"  results : {root}")
        if not args.no_browser:
            threading.Thread(target=lambda: (time.sleep(0.8), webbrowser.open(url)), daemon=True).start()

        import uvicorn

        previous_handlers = {
            sig: signal.signal(sig, on_signal)
            for sig in (signal.SIGINT, signal.SIGTERM)
        }
        try:
            uvicorn.run(app, host=args.host, port=args.port, log_level="info")
        except KeyboardInterrupt:
            pass
    finally:
        cleanup()
        for sig, handler in previous_handlers.items():
            signal.signal(sig, handler)


if __name__ == "__main__":
    main()
