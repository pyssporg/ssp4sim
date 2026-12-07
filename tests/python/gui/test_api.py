import json
import queue
import tempfile

import pytest

pytest.importorskip("fastapi")
pytest.importorskip("httpx")

from fastapi.testclient import TestClient  # noqa: E402

from ssp4sim_gui.app import create_app  # noqa: E402
from ssp4sim_gui.results.store import ResultStore  # noqa: E402

CSV_TEXT = """time,gain.y,sine.y
0, 0.000000, 0.000000
0.5, 1.000000, 0.500000
1.0, 2.000000, 1.000000
"""


class StubBackend:
    name = "stub"

    def __init__(self):
        self.requests = []
        self.subscriptions = []
        self.timeouts = []
        self.state_response = {
            "v": 1,
            "ok": True,
            "state": "paused",
            "sim_time": 1.0,
            "speed": 2.0,
        }
        self.load_config_response = {"v": 1, "ok": True}

    def status(self):
        return {"backend": "stub", "connected": True, "detail": "in-memory"}

    def send(self, request, timeout=10.0):
        self.requests.append(dict(request))
        self.timeouts.append(timeout)
        command = request.get("cmd")
        if command == "state":
            return dict(self.state_response)
        if command == "load_config":
            return dict(self.load_config_response)
        return {"v": 1, "ok": True}

    def subscribe(self):
        subscription = queue.Queue()
        self.subscriptions.append(subscription)
        return subscription

    def unsubscribe(self, subscription):
        self.subscriptions.remove(subscription)

    def close(self):
        pass


@pytest.fixture()
def client(tmp_path):
    (tmp_path / "run.csv").write_text(CSV_TEXT, encoding="utf-8")
    backend = StubBackend()
    app = create_app(backend, ResultStore([tmp_path]))
    with TestClient(app) as test_client:
        test_client.backend = backend
        yield test_client


def _only_run(client):
    runs = client.get("/api/runs").json()["runs"]
    assert len(runs) == 1
    return runs[0]


def test_health_and_config(client):
    health = client.get("/api/health").json()
    assert health["ok"] is True
    assert health["backend"]["backend"] == "stub"
    assert health["results_roots"]

    config = client.get("/api/config").json()
    assert config["offline"] is False
    assert config["simulation"] == {}
    assert config["snapshot_default_dir"] == tempfile.gettempdir()


def test_config_defaults_snapshot_dir_to_configured_root(tmp_path, monkeypatch):
    monkeypatch.chdir(tmp_path)
    backend = StubBackend()
    simulation = {
        "run_dir": "wd",
        "snapshot": {"directory": "checkpoints"},
    }
    app = create_app(
        backend,
        ResultStore([tmp_path]),
        simulation=simulation,
    )
    with TestClient(app) as test_client:
        config = test_client.get("/api/config").json()

    assert config["simulation"] == simulation
    assert config["snapshot_default_dir"] == str(tmp_path / "checkpoints")


def test_config_defaults_snapshot_dir_to_temp_dir(tmp_path, monkeypatch):
    monkeypatch.chdir(tmp_path)
    backend = StubBackend()
    app = create_app(
        backend,
        ResultStore([tmp_path]),
        simulation={"run_dir": "wd"},
    )
    with TestClient(app) as test_client:
        config = test_client.get("/api/config").json()

    assert config["snapshot_default_dir"] == tempfile.gettempdir()


def test_config_prefers_connected_daemon_working_dir(tmp_path):
    class DaemonStub(StubBackend):
        def status(self):
            return {
                "backend": "daemon",
                "connected": True,
                "socket": str(tmp_path / "daemon.sock"),
            }

    backend = DaemonStub()
    backend.state_response = {
        "v": 1,
        "ok": True,
        "state": "paused",
        "working_dir": str(tmp_path / "daemon-wd"),
    }
    app = create_app(backend, ResultStore([tmp_path]), working_dir=str(tmp_path))
    with TestClient(app) as test_client:
        config = test_client.get("/api/config").json()

    assert config["working_dir"] == str(tmp_path / "daemon-wd")


def test_post_config_loads_and_updates_state(tmp_path):
    working = tmp_path / "work"
    working.mkdir()
    config_file = tmp_path / "sim.json"
    simulation = {
        "run_dir": "run",
        "recording": {"csv": {"file": "logs/result.csv"}},
        "snapshot": {"directory": "snaps"},
    }
    config_file.write_text(json.dumps({"simulation": simulation}), encoding="utf-8")

    backend = StubBackend()
    backend.load_config_response = {
        "v": 1,
        "ok": True,
        "config_path": str(config_file),
        "working_dir": str(working),
        "state": {"state": "paused"},
    }
    app = create_app(backend, ResultStore([tmp_path]), working_dir=str(tmp_path))
    with TestClient(app) as test_client:
        response = test_client.post("/api/config", json={"path": str(config_file)})
        config = test_client.get("/api/config").json()

    assert response.status_code == 200
    body = response.json()
    assert body["ok"] is True
    assert body["config_path"] == str(config_file)
    assert body["working_dir"] == str(working)
    assert body["simulation"] == simulation
    assert body["results_roots"] == [
        str((working / "run").resolve()),
        str((working / "logs").resolve()),
    ]
    assert body["snapshot_default_dir"] == str((working / "snaps").resolve())
    assert {"cmd": "load_config", "path": str(config_file)} in backend.requests
    assert config["config_path"] == str(config_file)
    assert config["working_dir"] == str(working)
    assert config["simulation"] == simulation


def test_post_config_returns_daemon_failure_unchanged(client):
    failure = {
        "v": 1,
        "ok": False,
        "error": {"code": "bad_config", "message": "cannot parse"},
    }
    client.backend.load_config_response = failure

    response = client.post("/api/config", json={"path": "/tmp/bad.json"})

    assert response.status_code == 200
    assert response.json() == failure


@pytest.mark.parametrize("payload", [{}, {"path": ""}, {"path": "   "}, {"path": 5}])
def test_post_config_rejects_bad_path(client, payload):
    response = client.post("/api/config", json=payload)

    assert response.status_code == 400


def test_post_config_backend_failure_is_502(tmp_path):
    from ssp4sim_gui.backends.base import BackendError

    class BrokenBackend(StubBackend):
        def send(self, request, timeout=10.0):
            if request.get("cmd") == "load_config":
                raise BackendError("transport", "socket closed")
            return super().send(request, timeout=timeout)

    app = create_app(BrokenBackend(), ResultStore([tmp_path]))
    with TestClient(app) as test_client:
        response = test_client.post("/api/config", json={"path": str(tmp_path / "x.json")})

    assert response.status_code == 502
    assert response.json()["error"]["code"] == "transport"


def test_result_store_set_roots_replaces_and_dedupes(tmp_path):
    store = ResultStore([tmp_path / "first"])
    store.set_roots([tmp_path / "second", tmp_path / "second", str(tmp_path / "first")])

    assert store.roots() == [
        str((tmp_path / "second").resolve()),
        str((tmp_path / "first").resolve()),
    ]


def test_discovery_can_omit_signal_metadata(client):
    light = client.get("/api/runs", params={"include_signals": False}).json()["runs"]
    assert len(light) == 1
    assert light[0]["signals"] == []
    assert light[0]["row_count"] == 3


def test_run_open_series_and_latest(client):
    run = _only_run(client)
    assert run["row_count"] == 3
    assert [signal["name"] for signal in run["signals"]] == ["gain.y", "sine.y"]

    opened = client.post("/api/runs/open", json={"path": run["path"]})
    assert opened.status_code == 200
    assert opened.json()["run"]["run_id"] == run["run_id"]

    series = client.get(
        f"/api/runs/{run['run_id']}/series",
        params={"signals": ["gain.y"], "after": 0.0, "max_points": 10},
    ).json()
    assert series["ok"] is True
    assert series["series"][0]["t"] == [0.5, 1.0]
    assert series["last_time"] == 1.0

    latest = client.get(
        f"/api/runs/{run['run_id']}/latest",
        params={"signals": ["gain.y", "sine.y"]},
    ).json()
    values = {value["signal"]: value["value"] for value in latest["values"]}
    assert values == {"gain.y": 2.0, "sine.y": 1.0}


def test_command_proxy_strips_envelope_and_whitelists(client):
    response = client.post("/api/command", json={"cmd": "state", "id": 99, "v": 9})
    assert response.status_code == 200
    assert response.json()["state"] == "paused"
    assert client.backend.requests[-1] == {"cmd": "state"}

    override = client.post(
        "/api/command",
        json={
            "cmd": "set_override",
            "side": "output",
            "model": "step",
            "name": "y",
            "k": 0.0,
            "m": 1.0,
            "id": 100,
            "v": 9,
        },
    )
    assert override.status_code == 200
    assert client.backend.requests[-1] == {
        "cmd": "set_override",
        "side": "output",
        "model": "step",
        "name": "y",
        "k": 0.0,
        "m": 1.0,
    }

    snapshot = client.post(
        "/api/command",
        json={"cmd": "snapshot", "path": "/tmp/run.snap", "id": 7, "v": 9},
    )
    assert snapshot.status_code == 200
    assert client.backend.requests[-1] == {
        "cmd": "snapshot",
        "path": "/tmp/run.snap",
    }

    restore = client.post(
        "/api/command",
        json={"cmd": "restore", "path": "/tmp/run.snap", "start": False, "id": 8, "v": 9},
    )
    assert restore.status_code == 200
    assert client.backend.requests[-1] == {
        "cmd": "restore",
        "path": "/tmp/run.snap",
        "start": False,
    }

    rejected = client.post("/api/command", json={"cmd": "rm"})
    assert rejected.status_code == 400


def test_state_passes_through_optional_session_snapshot(client):
    snapshot = {
        "v": 1,
        "ok": True,
        "state": "running",
        "sim_time": 1.0,
        "speed": 1.0,
        "session_id": "session-1",
        "artifacts": [{"kind": "csv", "path": "/abs/result.csv", "run_id": -1}],
    }
    client.backend.state_response = snapshot

    response = client.get("/api/state")
    assert response.status_code == 200
    assert response.json() == snapshot


def test_path_outside_roots_is_rejected(client):
    response = client.post("/api/runs/open", json={"path": "/etc/passwd"})
    assert response.status_code == 400
    assert response.json()["error"]["code"]


def test_unknown_run_is_404(client):
    assert client.get("/api/runs/nope").status_code == 404
    assert client.get("/api/runs/nope/latest", params={"signals": ["x"]}).status_code == 404

