from __future__ import annotations

import sqlite3
from pathlib import Path

import pytest

from ssp4sim_gui.results.sqlite_source import SqliteResultError, SqliteResultSource


CONSUMER_COLUMNS = (
    '"timestamp_ns" INTEGER NOT NULL, '
    '"simulation_time_s" REAL NOT NULL, '
    '"y" REAL NOT NULL, '
    '"count" INTEGER NOT NULL, '
    '"name" TEXT NOT NULL'
)
AUX_COLUMNS = (
    '"timestamp_ns" INTEGER NOT NULL, '
    '"simulation_time_s" REAL NOT NULL, '
    '"temperature" REAL NOT NULL'
)


def _shared_database(tmp_path: Path) -> Path:
    path = tmp_path / "shared.sqlite"
    connection = sqlite3.connect(path)
    try:
        connection.execute("PRAGMA journal_mode=WAL")
        connection.execute(
            "CREATE TABLE ssp4sim_run_counter (run_id INTEGER PRIMARY KEY)"
        )
        connection.execute("INSERT INTO ssp4sim_run_counter (run_id) VALUES (1)")
        connection.execute("INSERT INTO ssp4sim_run_counter (run_id) VALUES (2)")
        connection.execute(
            'CREATE TABLE "I1_Consumer_output" ({})'.format(CONSUMER_COLUMNS)
        )
        connection.execute('CREATE TABLE "I1_Aux_output" ({})'.format(AUX_COLUMNS))
        connection.execute(
            'CREATE TABLE "I2_Consumer_output" ({})'.format(CONSUMER_COLUMNS)
        )
        connection.executemany(
            'INSERT INTO "I1_Consumer_output" VALUES (?, ?, ?, ?, ?)',
            [
                (1, 0.0, 1.0, 10, "a"),
                (2, 1.0, 2.0, 11, "b"),
                (3, 2.0, 3.0, 12, "c"),
            ],
        )
        connection.executemany(
            'INSERT INTO "I1_Aux_output" VALUES (?, ?, ?)',
            [
                (1, 0.0, 100.0),
                (2, 1.0, 200.0),
                (3, 2.0, 300.0),
            ],
        )
        connection.executemany(
            'INSERT INTO "I2_Consumer_output" VALUES (?, ?, ?, ?, ?)',
            [
                (4, 0.0, 4.0, 20, "d"),
                (5, 0.5, 5.0, 21, "e"),
            ],
        )
        connection.commit()
    finally:
        connection.close()
    return path


def test_default_run_uses_counter_max(tmp_path: Path) -> None:
    path = _shared_database(tmp_path)
    source = SqliteResultSource(path)

    assert source.db_run_id == 2
    assert source.run_id == source.info().run_id
    assert [signal.name for signal in source.signals()] == [
        "I2_Consumer_output.y",
        "I2_Consumer_output.count",
        "I2_Consumer_output.name",
    ]
    info = source.info()
    assert info.kind == "sqlite"
    assert info.row_count == 2
    assert info.time_start == 0.0
    assert info.time_end == 0.5
    assert info.live is False
    signals = {signal.name: signal for signal in source.signals()}
    assert signals["I2_Consumer_output.y"].path == ["Consumer", "output", "y"]
    assert signals["I2_Consumer_output.name"].path == ["Consumer", "output", "name"]
    source.close()


def test_explicit_run_signal_names_groups_and_kinds(tmp_path: Path) -> None:
    path = _shared_database(tmp_path)
    source = SqliteResultSource(path, run_id=1)

    signals = {signal.name: signal for signal in source.signals()}
    assert set(signals) == {
        "I1_Consumer_output.y",
        "I1_Consumer_output.count",
        "I1_Consumer_output.name",
        "I1_Aux_output.temperature",
    }
    assert signals["I1_Consumer_output.y"].kind == "real"
    assert signals["I1_Consumer_output.count"].kind == "integer"
    assert signals["I1_Consumer_output.name"].kind == "string"
    assert signals["I1_Consumer_output.name"].plottable is False
    assert signals["I1_Consumer_output.y"].group == "I1_Consumer_output"
    assert signals["I1_Consumer_output.y"].label == "Consumer.y"
    assert "I1_" not in signals["I1_Consumer_output.y"].label
    assert signals["I1_Consumer_output.y"].name == "I1_Consumer_output.y"
    assert "I1_" in signals["I1_Consumer_output.y"].name

    info = source.info()
    assert info.row_count == 6
    assert info.time_start == 0.0
    assert info.time_end == 2.0
    source.close()


def test_read_groups_by_table_filters_and_keeps_requested_order(tmp_path: Path) -> None:
    path = _shared_database(tmp_path)
    source = SqliteResultSource(path, run_id=1)

    series = source.read(
        ["I1_Aux_output.temperature", "I1_Consumer_output.y"],
        after=0.0,
        until=2.0,
    )
    assert [item.signal for item in series] == [
        "I1_Aux_output.temperature",
        "I1_Consumer_output.y",
    ]
    assert series[0].t == [1.0, 2.0]
    assert series[0].y == [200.0, 300.0]
    assert series[1].t == [1.0, 2.0]
    assert series[1].y == [2.0, 3.0]
    assert series[0].label == "Aux.temperature"
    assert series[1].label == "Consumer.y"
    assert series[1].signal == "I1_Consumer_output.y"
    assert series[0].key == "{}:I1_Aux_output.temperature".format(source.run_id)

    decimated = source.read(["I1_Aux_output.temperature"], max_points=2)[0]
    assert decimated.t == [0.0, 2.0]
    assert decimated.y == [100.0, 300.0]
    source.close()


def test_latest_returns_newest_sample_per_signal(tmp_path: Path) -> None:
    path = _shared_database(tmp_path)
    source = SqliteResultSource(path, run_id=1)

    values = {
        value.signal: value
        for value in source.latest(
            ["I1_Aux_output.temperature", "I1_Consumer_output.name"]
        )
    }
    assert values["I1_Aux_output.temperature"].value == 300.0
    assert values["I1_Aux_output.temperature"].time == 2.0
    assert values["I1_Consumer_output.name"].value == "c"
    assert values["I1_Consumer_output.name"].time == 2.0
    assert values["I1_Consumer_output.name"].label == "Consumer.name"
    assert values["I1_Consumer_output.name"].signal == "I1_Consumer_output.name"
    source.close()


def test_latest_skips_trailing_nulls(tmp_path: Path) -> None:
    path = tmp_path / "nullable.sqlite"
    connection = sqlite3.connect(path)
    try:
        connection.execute("PRAGMA journal_mode=WAL")
        connection.execute(
            "CREATE TABLE ssp4sim_run_counter (run_id INTEGER PRIMARY KEY)"
        )
        connection.execute("INSERT INTO ssp4sim_run_counter (run_id) VALUES (1)")
        connection.execute(
            'CREATE TABLE "I1_Model_output" ('
            '"timestamp_ns" INTEGER NOT NULL, '
            '"simulation_time_s" REAL NOT NULL, '
            '"x" REAL)'
        )
        connection.execute(
            'INSERT INTO "I1_Model_output" VALUES (1, 0.0, 1.0), (2, 1.0, NULL)'
        )
        connection.commit()
    finally:
        connection.close()

    source = SqliteResultSource(path)
    value = source.latest(["I1_Model_output.x"])[0]
    assert value.value == 1.0
    assert value.time == 0.0
    source.close()


def test_fallback_run_selection_from_table_prefix(tmp_path: Path) -> None:
    path = tmp_path / "prefix.sqlite"
    connection = sqlite3.connect(path)
    try:
        connection.execute(
            'CREATE TABLE "I3_Model_output" ({})'.format(AUX_COLUMNS)
        )
        connection.execute('INSERT INTO "I3_Model_output" VALUES (1, 0.0, 1.0)')
        connection.commit()
    finally:
        connection.close()

    source = SqliteResultSource(path)
    assert source.db_run_id == 3
    assert [signal.name for signal in source.signals()] == [
        "I3_Model_output.temperature"
    ]
    source.close()


def test_wal_sidecar_marks_run_live(tmp_path: Path) -> None:
    path = tmp_path / "live.sqlite"
    writer = sqlite3.connect(path)
    try:
        writer.execute("PRAGMA journal_mode=WAL")
        writer.execute("PRAGMA wal_autocheckpoint=0")
        writer.execute(
            "CREATE TABLE ssp4sim_run_counter (run_id INTEGER PRIMARY KEY)"
        )
        writer.execute("INSERT INTO ssp4sim_run_counter (run_id) VALUES (1)")
        writer.execute(
            'CREATE TABLE "I1_Model_output" ({})'.format(AUX_COLUMNS)
        )
        writer.execute('INSERT INTO "I1_Model_output" VALUES (1, 0.0, 1.0)')
        writer.commit()

        assert Path(str(path) + "-wal").exists()
        source = SqliteResultSource(path)
        try:
            assert source.info().live is True
            assert source.read(["I1_Model_output.temperature"])[0].y == [1.0]
        finally:
            source.close()
    finally:
        writer.close()


def test_missing_run_raises_clear_error(tmp_path: Path) -> None:
    path = tmp_path / "empty.sqlite"
    connection = sqlite3.connect(path)
    connection.close()

    with pytest.raises(SqliteResultError):
        SqliteResultSource(path)


def test_close_is_idempotent(tmp_path: Path) -> None:
    path = _shared_database(tmp_path)
    source = SqliteResultSource(path)
    source.close()
    source.close()


def test_roles_set_causality_and_append_parameter_only_rows(tmp_path: Path) -> None:
    path = _shared_database(tmp_path)
    (tmp_path / "start_values.csv").write_text(
        "3, Consumer.y, 0\n"
        "2, Consumer.count, 0\n"
        "0, Consumer.kP, 1\n"
        "1, Consumer.calc, 2\n"
        "2, Consumer.unrecorded, 3\n",
        encoding="utf-8",
    )
    source = SqliteResultSource(path, run_id=1)

    signals = {signal.name: signal for signal in source.signals()}

    assert signals["I1_Consumer_output.y"].causality == "output"
    assert signals["I1_Consumer_output.y"].recorded is True
    assert signals["I1_Consumer_output.y"].target_side == "output"
    assert signals["I1_Consumer_output.count"].causality == "input"
    assert signals["I1_Consumer_output.count"].target_side == "input"
    # No role entry: the storage suffix supplies the role.
    assert signals["I1_Consumer_output.name"].causality == "output"
    assert "Consumer.unrecorded" not in signals

    kp = signals["param:Consumer.kP"]
    assert kp.label == "Consumer.kP"
    assert kp.kind == "unknown"
    assert kp.group == "Consumer.parameters"
    assert kp.plottable is False
    assert kp.path == ["Consumer", "parameters", "kP"]
    assert kp.recorded is False
    assert kp.causality == "parameter"
    assert (kp.target_model, kp.target_name, kp.target_side) == (
        "Consumer",
        "kP",
        "input",
    )
    assert signals["param:Consumer.calc"].recorded is False
    source.close()


def test_parameter_rows_stay_under_their_model(tmp_path: Path) -> None:
    path = _shared_database(tmp_path)
    (tmp_path / "start_values.csv").write_text(
        "3, Consumer.y, 0\n"
        "0, Consumer.cd.gin[1], 1\n",
        encoding="utf-8",
    )
    source = SqliteResultSource(path, run_id=1)

    signals = {signal.name: signal for signal in source.signals()}
    model = signals["I1_Consumer_output.y"].path[0]

    gin = signals["param:Consumer.cd.gin[1]"]
    assert gin.path == [model, "parameters", "cd.gin[1]"]
    assert gin.group == "{}.parameters".format(model)
    source.close()


def test_multi_segment_model_parameter_targets(tmp_path: Path) -> None:
    path = tmp_path / "params.sqlite"
    connection = sqlite3.connect(path)
    try:
        connection.execute(
            "CREATE TABLE ssp4sim_run_counter (run_id INTEGER PRIMARY KEY)"
        )
        connection.execute("INSERT INTO ssp4sim_run_counter (run_id) VALUES (1)")
        connection.execute(
            'CREATE TABLE "I1_ECS_HW_input" ('
            '"timestamp_ns" INTEGER NOT NULL, '
            '"simulation_time_s" REAL NOT NULL, '
            '"k" REAL NOT NULL, '
            '"u" REAL NOT NULL)'
        )
        connection.executemany(
            'INSERT INTO "I1_ECS_HW_input" VALUES (?, ?, ?, ?)',
            [(1, 0.0, 2.5, 10.0), (2, 1.0, 3.5, 20.0)],
        )
        connection.commit()
    finally:
        connection.close()
    (tmp_path / "start_values.csv").write_text(
        "0, ECS_HW.k, 2.5\n"
        "2, ECS_HW.u, 10\n",
        encoding="utf-8",
    )

    source = SqliteResultSource(path)
    signals = {signal.name: signal for signal in source.signals()}

    k = signals["I1_ECS_HW_input.k"]
    assert k.recorded is True
    assert k.causality == "parameter"
    assert k.path == ["ECS_HW", "parameters", "k"]
    assert k.group == "ECS_HW.parameters"
    assert (k.target_model, k.target_name, k.target_side) == ("ECS_HW", "k", "input")

    u = signals["I1_ECS_HW_input.u"]
    assert u.causality == "input"
    assert u.path == ["ECS_HW", "input", "u"]
    assert (u.target_model, u.target_name, u.target_side) == ("ECS_HW", "u", "input")

    series = source.read(["I1_ECS_HW_input.k"])[0]
    assert series.t == [0.0, 1.0]
    assert series.y == [2.5, 3.5]
    source.close()


def test_causality_falls_back_to_the_storage_suffix(tmp_path: Path) -> None:
    path = tmp_path / "suffix.sqlite"
    connection = sqlite3.connect(path)
    try:
        connection.execute(
            "CREATE TABLE ssp4sim_run_counter (run_id INTEGER PRIMARY KEY)"
        )
        connection.execute("INSERT INTO ssp4sim_run_counter (run_id) VALUES (1)")
        connection.execute(
            'CREATE TABLE "I1_Model_input" ('
            '"timestamp_ns" INTEGER NOT NULL, '
            '"simulation_time_s" REAL NOT NULL, '
            '"u" REAL NOT NULL)'
        )
        connection.execute(
            'CREATE TABLE "I1_Model_output" ('
            '"timestamp_ns" INTEGER NOT NULL, '
            '"simulation_time_s" REAL NOT NULL, '
            '"y" REAL NOT NULL)'
        )
        connection.execute('INSERT INTO "I1_Model_input" VALUES (1, 0.0, 1.0)')
        connection.execute('INSERT INTO "I1_Model_output" VALUES (1, 0.0, 2.0)')
        connection.commit()
    finally:
        connection.close()

    source = SqliteResultSource(path)
    signals = {signal.name: signal for signal in source.signals()}

    assert signals["I1_Model_input.u"].causality == "input"
    assert signals["I1_Model_output.y"].causality == "output"
    assert signals["I1_Model_input.u"].recorded is True
    assert signals["I1_Model_output.y"].recorded is True
    assert all(not signal.name.startswith("param:") for signal in source.signals())
    source.close()
