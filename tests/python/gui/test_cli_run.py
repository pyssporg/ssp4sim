"""Tests for the one-command ``--run`` launcher path.

No real daemon is started: ``subprocess.Popen``, the backend, and uvicorn are
replaced with small fakes so the spawn/start/cleanup contract is observable.
"""

import subprocess
import sys
import types

import pytest

from ssp4sim_gui import cli
from ssp4sim_gui.backends.base import BackendError


@pytest.fixture(autouse=True)
def _clean_daemon_env(monkeypatch):
    monkeypatch.delenv("SSP4SIM_SOCKET", raising=False)
    monkeypatch.delenv("SSP4SIM_DAEMON", raising=False)


class FakeProcess:
    def __init__(self):
        self.terminated = False
        self.killed = False
        self.waits = []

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


class FailingBackend(FakeBackend):
    def send(self, request, timeout=10.0):
        raise BackendError("timeout", "start took too long")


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
    assert captured["cwd"] == str(config.parent)


# ------------------------------------------------------------- auto-start


def test_auto_start_waits_for_connection_then_sends_start(monkeypatch):
    backend = FakeBackend([False, False, True])
    monkeypatch.setattr(cli, "_DAEMON_POLL_INTERVAL", 0.0)

    cli._auto_start(backend, connect_timeout=5.0, start_timeout=120.0)

    assert backend.sent == [({"cmd": "start"}, 120.0)]


def test_auto_start_warns_and_skips_send_on_timeout(capsys):
    backend = FakeBackend([False])

    cli._auto_start(backend, connect_timeout=0.0)

    assert backend.sent == []
    assert "did not become ready" in capsys.readouterr().err


def test_auto_start_warns_and_keeps_going_on_send_failure(monkeypatch, capsys):
    backend = FailingBackend([True])
    monkeypatch.setattr(cli, "_DAEMON_POLL_INTERVAL", 0.0)

    cli._auto_start(backend, connect_timeout=1.0)

    assert "automatic start failed" in capsys.readouterr().err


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
    monkeypatch.setattr(cli, "_auto_start", lambda backend: None)
    monkeypatch.setattr(cli, "create_app", lambda *args, **kwargs: object())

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
    assert captured["cwd"] == str(config.resolve().parent)
    assert captured["socket"] == str(socket_dir / "daemon.sock")
    assert "ran" in captured
    assert backend.closed is True
    assert process.terminated is True
    assert not socket_dir.exists()


def test_main_uses_socket_env_without_run(monkeypatch, tmp_path):
    env_socket = tmp_path / "env.sock"
    monkeypatch.setenv("SSP4SIM_SOCKET", str(env_socket))
    captured = {}

    def fake_backend(socket_path):
        captured["socket"] = socket_path
        return FakeBackend([True])

    monkeypatch.setattr(cli, "DaemonBackend", fake_backend)
    monkeypatch.setattr(cli, "create_app", lambda *args, **kwargs: object())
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
    monkeypatch.setattr(cli, "_auto_start", lambda backend: None)
    monkeypatch.setattr(cli, "create_app", lambda *args, **kwargs: object())
    monkeypatch.setitem(sys.modules, "uvicorn", types.SimpleNamespace(run=lambda app, **kw: None))

    cli.main(["--run", str(config), "--no-browser"])

    assert captured["socket"] == str(socket_dir / "daemon.sock")
