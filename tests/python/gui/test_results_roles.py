from __future__ import annotations

from pathlib import Path

from ssp4sim_gui.results.roles import load_roles, parameter_signals


def test_load_roles_parses_fmi_causality_and_ignores_value_noise(
    tmp_path: Path,
) -> None:
    artifact = tmp_path / "run.csv"
    (tmp_path / "start_values.csv").write_text(
        "0, Plant.kp, 1.0\n"
        "1, Plant.calc, 2\n"
        "2, Plant.u, 3\n"
        "3, Plant.y, \"a, b\"\n"
        "3, Plant.multiline, first,\n"
        "continued text\n"
        "4, Plant.local, 4\n"
        "5, bare, 5\n"
        "9, Plant.unknown, 6\n"
        "not a record\n",
        encoding="utf-8",
    )

    roles = load_roles(artifact)

    assert roles["Plant.kp"] == "parameter"
    assert roles["Plant.calc"] == "calculatedParameter"
    assert roles["Plant.u"] == "input"
    assert roles["Plant.y"] == "output"
    assert roles["Plant.multiline"] == "output"
    assert "continued text" not in roles
    assert roles["Plant.local"] == "local"
    assert roles["bare"] == "independent"
    assert "Plant.unknown" not in roles


def test_load_roles_missing_file_is_empty(tmp_path: Path) -> None:
    assert load_roles(tmp_path / "run.csv") == {}


def test_parameter_signals_builds_metadata_only_rows_without_duplicates() -> None:
    roles = {
        "Plant.kp": "parameter",
        "Plant.calc": "calculatedParameter",
        "Plant.y": "output",
        "bare": "parameter",
        "Plant.recorded": "parameter",
        "ECS_HW.AirToL_HEX.Kst": "parameter",
    }

    rows = parameter_signals(roles, ["Plant.recorded", "param:Plant.calc"])
    by_name = {row.name: row for row in rows}

    assert set(by_name) == {
        "param:Plant.kp",
        "param:bare",
        "param:ECS_HW.AirToL_HEX.Kst",
    }
    kp = by_name["param:Plant.kp"]
    assert kp.label == "Plant.kp"
    assert kp.kind == "unknown"
    assert kp.group == "Plant.parameters"
    assert kp.plottable is False
    assert kp.path == ["Plant", "parameters", "kp"]
    assert kp.recorded is False
    assert kp.causality == "parameter"

    bare = by_name["param:bare"]
    assert bare.label == "bare"
    assert bare.group == "signals.parameters"
    assert bare.path == ["signals", "parameters", "bare"]
    assert bare.recorded is False

    kst = by_name["param:ECS_HW.AirToL_HEX.Kst"]
    assert kst.group == "ECS_HW.parameters"
    assert kst.path == ["ECS_HW", "parameters", "AirToL_HEX.Kst"]
    assert kst.recorded is False
