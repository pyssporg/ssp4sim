from __future__ import annotations

import csv
from pathlib import Path

import pytest

from ._helpers import REFERENCE_SSP_ROOT, find_runnable_ssp, run_reference_ssp

DEPENDENCY_FIXTURES = [
    "signal_init_chain",
    "signal_init_chain_guard",
    "signal_init_loop",
    "signal_init_loop_guard",
]


def _first_row(workdir: Path) -> dict[str, float]:
    with (workdir / "result.csv").open(newline="") as input_file:
        rows = list(csv.DictReader(input_file))
    assert rows, "Result file does not contain any samples"
    return {name: float(value) for name, value in rows[0].items() if name != "time"}


@pytest.mark.parametrize("fixture", DEPENDENCY_FIXTURES)
def test_dependency_initialization_frontier(fixture: str, tmp_path: Path) -> None:
    """Dependency-ordered initialization commits the start-time frontier."""
    ssp_root = find_runnable_ssp(REFERENCE_SSP_ROOT / fixture)
    assert ssp_root is not None, f"No runnable SSP found for {fixture}"

    workdir = run_reference_ssp(
        ssp_root,
        tmp_path,
        initialization_method="dependency",
        record_inputs=True,
    )
    row = _first_row(workdir)

    if fixture == "signal_init_loop":
        assert row["gain_a.y"] == pytest.approx(13.333333, abs=1e-6)
        assert row["gain_b.y"] == pytest.approx(6.666667, abs=1e-6)
        assert row["gain_a.u"] == pytest.approx(6.666667, abs=1e-6)
        assert row["gain_b.u"] == pytest.approx(13.333333, abs=1e-6)
    elif fixture == "signal_init_loop_guard":
        assert row["div.u"] > 1e-6
        assert row["gain.y"] == pytest.approx(13.660254, abs=1e-6)
    elif fixture == "signal_init_chain_guard":
        assert row["guard.u"] == pytest.approx(10.0, abs=1e-6)
        assert row["guard.y"] == pytest.approx(10.0, abs=1e-6)
        assert row["add.y"] == pytest.approx(10.0, abs=1e-6)
    else:
        assert row["gain.y"] == pytest.approx(10.0, abs=1e-6)
        assert row["add.y"] == pytest.approx(10.0, abs=1e-6)


@pytest.mark.parametrize(
    ("fixture", "message"),
    [
        ("signal_init_chain_guard", "exit_initialization_mode failed for guard"),
        ("signal_init_loop_guard", "exit_initialization_mode failed for div"),
    ],
)
def test_independent_initialization_guard_fixtures_fail(
    fixture: str, message: str, tmp_path: Path
) -> None:
    """Independent init leaves guard inputs at default zero and the FMU rejects init."""
    ssp_root = find_runnable_ssp(REFERENCE_SSP_ROOT / fixture)
    assert ssp_root is not None, f"No runnable SSP found for {fixture}"

    with pytest.raises(RuntimeError, match=message):
        run_reference_ssp(ssp_root, tmp_path, initialization_method="independent")
