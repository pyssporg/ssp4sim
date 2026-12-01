from __future__ import annotations

import csv
import math
from pathlib import Path

import pytest

from ._helpers import REFERENCE_SSP_ROOT, find_runnable_ssp, run_reference_ssp

DEPENDENCY_FIXTURES = [
    "signal_init_chain",
    "signal_init_chain_guard",
    "signal_init_loop",
    "signal_init_loop_guard",
]


def _rows(workdir: Path) -> list[dict[str, str]]:
    with (workdir / "result.csv").open(newline="") as input_file:
        rows = list(csv.DictReader(input_file))
    assert rows, "Result file does not contain any samples"
    return rows


def _first_row(workdir: Path) -> dict[str, float]:
    rows = _rows(workdir)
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
        # This is the convergence fixture: assert the algebraic fixed point.
        # The default 1e-6 run-time tolerance bounds the frontier, so allow
        # 1e-5 absolute here.
        assert row["gain_a.y"] == pytest.approx(13.333333, abs=1e-5)
        assert row["gain_b.y"] == pytest.approx(6.666667, abs=1e-5)
        assert row["gain_a.u"] == pytest.approx(6.666667, abs=1e-5)
        assert row["gain_b.u"] == pytest.approx(13.333333, abs=1e-5)
    elif fixture == "signal_init_loop_guard":
        # This fixture exists to prove c/u never divides by zero at a timestep:
        # the guard input must stay positive and every output finite for the
        # whole window, not only at the start-time frontier.
        rows = _rows(workdir)
        guard_inputs = [
            float(item["div.u"]) for item in rows if item["div.u"].strip()
        ]
        assert guard_inputs, "result.csv has no recorded div.u inputs"
        assert all(math.isfinite(value) for value in guard_inputs)
        assert min(guard_inputs) > 0.0, "div.u reached zero; c/u divides by zero"
        for column in ("div.y", "gain.y", "gain.u"):
            values = [float(item[column]) for item in rows if item[column].strip()]
            assert values, f"result.csv has no recorded {column}"
            assert all(math.isfinite(value) for value in values), (
                f"{column} is not finite; the loop divided by zero"
            )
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
