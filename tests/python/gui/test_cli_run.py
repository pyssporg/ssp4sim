"""Tests for the one-command ``--run`` launcher path.

No real daemon is started: ``subprocess.Popen``, the backend, and uvicorn are
replaced with small fakes so the spawn/start/cleanup contract is observable.
"""

import json
import subprocess
import sys
import types

import pytest

from ssp4sim_gui import cli


@pytest.fixture(autouse=True)
def _clean_daemon_env(monkeypatch):
    monkeypatch.delenv("SSP4SIM_SOCKET", raising=False)
    monkeypatch.delenv("SSP4SIM_DAEMON", raising=False)


def _fake_app(*args, **kwargs):
    return types.SimpleNamespace(add_event_handler=lambda *a, **k: None)


class FakeProcess:
    def __init__(self):
        self.terminated = False
        self.killed = False
        self.waits = []
        self.returncode = None

    def poll(self):
        return self.returncode

    def terminate(self):
        self.terminated = True

    def wait(self, timeout=None):
        self.waits.append(timeout)
        return 0

    def kill(self):
        self.killed = True


class FakeBackend:
    def __init__(self, statuses):
        self._statuses = list(statuses)
        self._status_calls = 0
        self.sent = []
        self.closed = False

    def status(self):
        index = min(self._status_calls, len(self._statuses) - 1)
        self._status_calls += 1
        return {"connected": self._statuses[index]}

    def send(self, request, timeout=10.0):
        self.sent.append((request, timeout))
        return {"ok": True}

    def close(self):
        self.closed = True


# ----------------------------------------------------------------- parser


def test_parser_accepts_run_and_daemon(tmp_path):
    config = tmp_path / "embrace.json"
    daemon = tmp_path / "ssp4simd"

    args = cli.build_parser().parse_args(
        ["--run", str(config), "--daemon", str(daemon)]
    )

    assert args.run == config
    assert args.daemon == daemon


def test_parser_run_uses_config_metavar():
    help_text = cli.build_parser().format_help()
    assert "--run CONFIG" in help_text
    assert "--daemon PATH" in help_text


# ------------------------------------------------------- daemon resolution


def test_resolve_daemon_prefers_explicit(monkeypatch, tmp_path):
    monkeypatch.setenv("SSP4SIM_DAEMON", "/env/ssp4simd")
    monkeypatch.setattr(cli.shutil, "which", lambda name: "/path/ssp4simd")

    explicit = tmp_path / "explicit-ssp4simd"
    assert cli.resolve_daemon(explicit) == str(explicit)


def test_resolve_daemon_uses_environment(monkeypatch):
    monkeypatch.setenv("SSP4SIM_DAEMON", "/env/ssp4simd")
    monkeypatch.setattr(cli.shutil, "which", lambda name: "/path/ssp4simd")

    assert cli.resolve_daemon(None) == "/env/ssp4simd"


def test_resolve_daemon_falls_back_to_path(monkeypatch):
    monkeypatch.setattr(
        cli.shutil,
        "which",
        lambda name: "/path/ssp4simd" if name == "ssp4simd" else None,
    )

    assert cli.resolve_daemon(None) == "/path/ssp4simd"


def test_resolve_daemon_falls_back_to_in_tree_build(monkeypatch):
    monkeypatch.setattr(cli.shutil, "which", lambda name: None)
    monkeypatch.setattr(cli, "_in_tree_daemon", lambda: "/build/ssp4simd")

    assert cli.resolve_daemon(None) == "/build/ssp4simd"


def test_resolve_daemon_returns_none_when_missing(monkeypatch):
    monkeypatch.setattr(cli.shutil, "which", lambda name: None)
    monkeypatch.setattr(cli, "_in_tree_daemon", lambda: None)

    assert cli.resolve_daemon(None) is None


# --------------------------------------------------------------- spawning


def test_spawn_daemon_argv_cwd_and_temp_socket(monkeypatch, tmp_path):
    config = tmp_path / "case" / "embrace.json"
    config.parent.mkdir()
    config.write_text("{}", encoding="utf-8")
    socket_dir = tmp_path / "socket"
    process = FakeProcess()
    captured = {}

    monkeypatch.setattr(
        cli.tempfile, "mkdtemp", lambda *, prefix=None: str(socket_dir)
    )

    def fake_popen(command, cwd=None):
        captured["command"] = command
        captured["cwd"] = cwd
        return process

    monkeypatch.setattr(cli.subprocess, "Popen", fake_popen)

    spawned, directory = cli._spawn_daemon("/opt/ssp4simd", config)

    assert spawned is process
    assert directory == socket_dir
    assert socket_dir.is_dir()
    assert captured["command"] == [
        "/opt/ssp4simd",
        "--config",
        str(config),
        "--socket",
        str(socket_dir / "daemon.sock"),
    ]
    assert captured["cwd"] is None


def test_spawn_daemon_forwards_working_dir(monkeypatch, tmp_path):
    config = tmp_path / "embrace.json"
    config.write_text("{}", encoding="utf-8")
    socket_dir = tmp_path / "socket"
    working = tmp_path / "working"
    captured = {}

    monkeypatch.setattr(
        cli.tempfile, "mkdtemp", lambda *, prefix=None: str(socket_dir)
    )

    def fake_popen(command, cwd=None):
        captured["command"] = command
        return FakeProcess()

    monkeypatch.setattr(cli.subprocess, "Popen", fake_popen)

    cli._spawn_daemon("/opt/ssp4simd", config, working_dir=working)

    assert captured["command"] == [
        "/opt/ssp4simd",
        "--config",
        str(config),
        "--working-dir",
        str(working),
        "--socket",
        str(socket_dir / "daemon.sock"),
    ]


def test_live_flush_warning():
    missing = {"recording": {"csv": {"enable": True}}}
    disabled_flush = {"recording": {"csv": {"enable": True, "flush_interval": 0}}}
    paced = {"recording": {"csv": {"enable": True, "flush_interval": 0.2}}}
    disabled = {"recording": {"csv": {"enable": False}}}

    assert cli._live_flush_warning(missing) is None
    assert "explicitly 0" in cli._live_flush_warning(disabled_flush)
    assert cli._live_flush_warning(paced) is None
    assert cli._live_flush_warning(disabled) is None


def test_config_roots_resolve_relative_to_process_cwd(monkeypatch, tmp_path):
    monkeypatch.chdir(tmp_path)
    config = tmp_path / "elsewhere" / "config.json"
    simulation = {
        "run_dir": "./wd",
        "recording": {"csv": {"file": "./out/result.csv"}},
    }

    roots = cli._config_roots(config, simulation)

    assert tmp_path / "wd" in roots
    assert tmp_path / "out" in roots


# --------------------------------------------------------------- cleanup


def test_stop_daemon_terminates_then_kills_on_timeout():
    class StubbornProcess(FakeProcess):
        def wait(self, timeout=None):
            self.waits.append(timeout)
            if not self.killed:
                raise subprocess.TimeoutExpired("ssp4simd", timeout)
            return 0

    process = StubbornProcess()

    cli._stop_daemon(process)

    assert process.terminated is True
    assert process.killed is True
    assert process.waits == [cli._DAEMON_STOP_TIMEOUT, cli._DAEMON_STOP_TIMEOUT]


def test_stop_daemon_is_safe_without_a_process():
    cli._stop_daemon(None)


# ------------------------------------------------------- main wiring/guards


def test_main_rejects_run_with_daemon_socket(tmp_path, capsys):
    config = tmp_path / "embrace.json"
    config.write_text("{}", encoding="utf-8")

    with pytest.raises(SystemExit) as caught:
        cli.main(
            ["--run", str(config), "--daemon-socket", str(tmp_path / "sock")]
        )

    assert caught.value.code == 2
    assert "--daemon-socket" in capsys.readouterr().err


def test_main_rejects_mismatched_config_and_run(tmp_path, capsys):
    run_config = tmp_path / "run.json"
    other_config = tmp_path / "other.json"
    run_config.write_text("{}", encoding="utf-8")
    other_config.write_text("{}", encoding="utf-8")

    with pytest.raises(SystemExit) as caught:
        cli.main(
            [
                "--run",
                str(run_config),
                "--config",
                str(other_config),
            ]
        )

    assert caught.value.code == 2
    assert "--config" in capsys.readouterr().err


def test_main_errors_when_no_daemon_is_found(monkeypatch, tmp_path, capsys):
    config = tmp_path / "embrace.json"
    config.write_text("{}", encoding="utf-8")
    monkeypatch.setattr(cli.shutil, "which", lambda name: None)
    monkeypatch.setattr(cli, "_in_tree_daemon", lambda: None)

    with pytest.raises(SystemExit) as caught:
        cli.main(["--run", str(config)])

    assert caught.value.code == 2
    assert "ssp4simd" in capsys.readouterr().err


def test_main_run_spawns_starts_and_cleans_up(monkeypatch, tmp_path):
    config = tmp_path / "embrace.json"
    config.write_text("{}", encoding="utf-8")
    daemon = tmp_path / "ssp4simd"
    socket_dir = tmp_path / "socket"
    process = FakeProcess()
    backend = FakeBackend([True])
    captured = {}

    monkeypatch.setattr(
        cli.tempfile, "mkdtemp", lambda *, prefix=None: str(socket_dir)
    )

    def fake_popen(command, cwd=None):
        captured["command"] = command
        captured["cwd"] = cwd
        return process

    monkeypatch.setattr(cli.subprocess, "Popen", fake_popen)

    def fake_backend(socket_path):
        captured["socket"] = socket_path
        return backend

    monkeypatch.setattr(cli, "DaemonBackend", fake_backend)
    monkeypatch.setattr(cli, "create_app", _fake_app)

    def fake_run(app, **kwargs):
        captured["ran"] = (app, kwargs)

    monkeypatch.setitem(sys.modules, "uvicorn", types.SimpleNamespace(run=fake_run))

    cli.main(
        [
            "--run",
            str(config),
            "--config",
            str(config),
            "--daemon",
            str(daemon),
            "--no-browser",
        ]
    )

    assert captured["command"] == [
        str(daemon),
        "--config",
        str(config.resolve()),
        "--socket",
        str(socket_dir / "daemon.sock"),
    ]
    assert captured["cwd"] is None
    assert captured["socket"] == str(socket_dir / "daemon.sock")
    assert "ran" in captured
    assert backend.closed is True
    assert process.terminated is True
    assert not socket_dir.exists()


def test_main_working_dir_forwarded_and_used_for_roots(monkeypatch, tmp_path):
    working = tmp_path / "working"
    working.mkdir()
    config = tmp_path / "embrace.json"
    config.write_text(
        json.dumps(
            {
                "simulation": {
                    "run_dir": "wd",
                    "recording": {"csv": {"file": "out/result.csv"}},
                }
            }
        ),
        encoding="utf-8",
    )
    daemon = tmp_path / "ssp4simd"
    socket_dir = tmp_path / "socket"
    process = FakeProcess()
    captured = {}

    monkeypatch.setattr(
        cli.tempfile, "mkdtemp", lambda *, prefix=None: str(socket_dir)
    )

    def fake_popen(command, cwd=None):
        captured["command"] = command
        captured["cwd"] = cwd
        return process

    monkeypatch.setattr(cli.subprocess, "Popen", fake_popen)
    monkeypatch.setattr(cli, "DaemonBackend", lambda socket_path: FakeBackend([True]))

    def fake_create_app(*args, **kwargs):
        captured["app_args"] = args
        captured["app_kwargs"] = kwargs
        return _fake_app()

    monkeypatch.setattr(cli, "create_app", fake_create_app)
    monkeypatch.setitem(
        sys.modules, "uvicorn", types.SimpleNamespace(run=lambda app, **kw: None)
    )

    cli.main(
        [
            "--run",
            str(config),
            "--working-dir",
            str(working),
            "--daemon",
            str(daemon),
            "--no-browser",
        ]
    )

    assert captured["command"] == [
        str(daemon),
        "--config",
        str(config.resolve()),
        "--working-dir",
        str(working),
        "--socket",
        str(socket_dir / "daemon.sock"),
    ]
    assert captured["cwd"] is None
    assert captured["app_kwargs"]["working_dir"] == str(working)
    assert captured["app_kwargs"]["config_path"] == str(config)
    roots = captured["app_args"][1].roots()
    assert str((working / "wd").resolve()) in roots
    assert str((working / "out").resolve()) in roots


def test_main_relative_run_resolves_against_working_dir(monkeypatch, tmp_path):
    working = tmp_path / "working"
    working.mkdir()
    config = working / "embrace.json"
    config.write_text(
        json.dumps({"simulation": {"run_dir": "wd"}}), encoding="utf-8"
    )
    daemon = tmp_path / "ssp4simd"
    socket_dir = tmp_path / "socket"
    captured = {}

    monkeypatch.setattr(
        cli.tempfile, "mkdtemp", lambda *, prefix=None: str(socket_dir)
    )

    def fake_popen(command, cwd=None):
        captured["command"] = command
        return FakeProcess()

    monkeypatch.setattr(cli.subprocess, "Popen", fake_popen)
    monkeypatch.setattr(cli, "DaemonBackend", lambda socket_path: FakeBackend([True]))

    def fake_create_app(*args, **kwargs):
        captured["app_args"] = args
        captured["app_kwargs"] = kwargs
        return _fake_app()

    monkeypatch.setattr(cli, "create_app", fake_create_app)
    monkeypatch.setitem(
        sys.modules, "uvicorn", types.SimpleNamespace(run=lambda app, **kw: None)
    )

    cli.main(
        [
            "--run",
            "embrace.json",
            "--working-dir",
            str(working),
            "--daemon",
            str(daemon),
            "--no-browser",
        ]
    )

    assert captured["command"][:3] == [str(daemon), "--config", str(config.resolve())]
    assert captured["app_kwargs"]["working_dir"] == str(working)
    assert captured["app_kwargs"]["config_path"] == "embrace.json"
    roots = captured["app_args"][1].roots()
    assert str((working / "wd").resolve()) in roots


def test_main_uses_socket_env_without_run(monkeypatch, tmp_path):
    env_socket = tmp_path / "env.sock"
    monkeypatch.setenv("SSP4SIM_SOCKET", str(env_socket))
    captured = {}

    def fake_backend(socket_path):
        captured["socket"] = socket_path
        return FakeBackend([True])

    monkeypatch.setattr(cli, "DaemonBackend", fake_backend)
    monkeypatch.setattr(cli, "create_app", _fake_app)
    monkeypatch.setitem(sys.modules, "uvicorn", types.SimpleNamespace(run=lambda app, **kw: None))

    cli.main(["--no-browser"])

    assert captured["socket"] == env_socket


def test_main_run_ignores_socket_env(monkeypatch, tmp_path):
    config = tmp_path / "embrace.json"
    config.write_text("{}", encoding="utf-8")
    socket_dir = tmp_path / "socket"
    monkeypatch.setenv("SSP4SIM_SOCKET", str(tmp_path / "env.sock"))
    monkeypatch.setenv("SSP4SIM_DAEMON", "/bin/true")
    captured = {}

    monkeypatch.setattr(cli.tempfile, "mkdtemp", lambda *, prefix=None: str(socket_dir))
    monkeypatch.setattr(
        cli.subprocess, "Popen", lambda command, cwd=None: FakeProcess()
    )

    def fake_backend(socket_path):
        captured["socket"] = socket_path
        return FakeBackend([True])

    monkeypatch.setattr(cli, "DaemonBackend", fake_backend)
    monkeypatch.setattr(cli, "create_app", _fake_app)
    monkeypatch.setitem(sys.modules, "uvicorn", types.SimpleNamespace(run=lambda app, **kw: None))

    cli.main(["--run", str(config), "--no-browser"])

    assert captured["socket"] == str(socket_dir / "daemon.sock")
