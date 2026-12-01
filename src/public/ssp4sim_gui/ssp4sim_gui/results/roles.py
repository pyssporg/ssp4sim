"""Connector roles from the ``start_values.csv`` debug metadata.

The engine writes one record per connector in the run's working directory::

    causality_int, qualified.name, value

``value`` may contain commas or newlines, so a line is only treated as a record
when its prefix matches ``int, name,``. Causality integers follow FMI 2.0.
Parameters appear here but are not recorded as time series; callers use
:func:`parameter_signals` to add metadata-only rows for them.
"""

from __future__ import annotations

import re
from pathlib import Path
from typing import Dict, Iterable, List, Mapping, Tuple

from .base import SignalInfo

_CAUSALITY = {
    "0": "parameter",
    "1": "calculatedParameter",
    "2": "input",
    "3": "output",
    "4": "local",
    "5": "independent",
}

_RECORD = re.compile(r"^\s*(\d+)\s*,\s*([^,\r\n]+?)\s*,")


def load_roles(artifact: Path) -> Dict[str, str]:
    """Return qualified-name -> causality for the artifact's run.

    Reads ``<artifact parent>/start_values.csv`` without writing. A missing or
    unreadable file yields an empty mapping.
    """
    path = Path(artifact).parent / "start_values.csv"
    try:
        text = path.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return {}

    roles: Dict[str, str] = {}
    for line in text.splitlines():
        match = _RECORD.match(line)
        if not match:
            continue
        causality = _CAUSALITY.get(match.group(1))
        if causality is not None:
            roles[match.group(2)] = causality
    return roles


def _model_and_variable(qualified: str) -> Tuple[str, str]:
    model, separator, variable = qualified.partition(".")
    if not separator:
        # A bare connector name has no model; keep it under the same fallback
        # model the tree uses for flat signal paths.
        return "signals", qualified
    # Only the first segment is the model. Connector names may contain dots
    # (``ECS_HW.AirToL_HEX.Kst``), and those belong to the variable, just like
    # dotted column names of recorded signals.
    return model, variable or qualified


def parameter_signals(
    roles: Mapping[str, str], recorded: Iterable[str]
) -> List[SignalInfo]:
    """Build metadata-only rows for unrecorded parameters in ``roles``.

    ``recorded`` holds the qualified names already represented by a time
    series, so a parameter that is also recorded is not duplicated.
    """
    seen = set(recorded)
    rows: List[SignalInfo] = []
    for qualified, causality in roles.items():
        if causality not in ("parameter", "calculatedParameter"):
            continue
        if qualified in seen:
            continue
        name = "param:" + qualified
        if name in seen:
            continue
        seen.add(name)
        model, variable = _model_and_variable(qualified)
        rows.append(
            SignalInfo(
                name=name,
                label=qualified,
                kind="unknown",
                group="{}.parameters".format(model),
                plottable=False,
                path=[model, "parameters", variable],
                causality=causality,
                recorded=False,
                target_model=model,
                target_name=variable,
                target_side="input",
            )
        )
    return rows
