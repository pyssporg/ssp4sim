"""Static-asset contract for the ssp4sim web GUI shell."""

from __future__ import annotations

import re
from html.parser import HTMLParser
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
STATIC = ROOT / "src" / "public" / "ssp4sim_gui" / "ssp4sim_gui" / "static"
INDEX = STATIC / "index.html"
CSS = STATIC / "styles.css"
APP = STATIC / "app.js"
PLOTS = STATIC / "plots.js"
API = STATIC / "api.js"

ATTRIBUTION = "Visual language adapted from sequence_extensions (MIT, © 2024 jkCXf9X4)."


def test_live_follow_defaults_on():
    html = INDEX.read_text(encoding="utf-8")
    script = APP.read_text(encoding="utf-8")
    assert "follow: true," in script
    assert 'id="btn-follow"' in html
    assert 'aria-pressed="true"' in html


def test_plot_window_and_value_remove_contract():
    script = APP.read_text(encoding="utf-8")
    plots = PLOTS.read_text(encoding="utf-8")
    assert "windowSec: 0," in script
    assert "setWindow(" in plots
    assert "removeValueSignal(" in script
    assert "clearBtn.focus();" in script
    assert "applyBtn.focus();" in script


def test_speed_suggests_realtime_and_keeps_typed_input():
    html = INDEX.read_text(encoding="utf-8")
    script = APP.read_text(encoding="utf-8")
    assert 'id="speed-readout" class="speed-readout">unlimited<' in html
    assert 'id="speed-input"' in html and 'value="1.0"' in html
    assert "speed: 0," in script
    assert "speedDraft: '1.0'," in script
    assert "state.speedDirty = true;" in script
    assert "String(state.speedDraft ?? '').trim()" in script
    assert "'unlimited'" in script


def test_speed_control_has_gap_before_start_buttons():
    css = CSS.read_text(encoding="utf-8")
    block = css[
        css.index("#control-card .button-grid {") : css.index(
            "#control-card #btn-reset {"
        )
    ]
    assert "margin: 0 0 0 6px;" in block


EXPECTED_IDS = {
    "topbar",
    "backend-dot",
    "backend-text",
    "version-text",
    "control-ribbon",
    "control-card",
    "state-badge",
    "sim-time",
    "speed-readout",
    "speed-input",
    "btn-set-speed",
    "btn-start",
    "btn-pause",
    "btn-resume",
    "btn-stop",
    "btn-reset",
    "control-note",
    "state-path",
    "btn-save-state",
    "btn-restore-state",
    "config-path",
    "btn-open-config",
    "config-current",
    "active-overrides",
    "runs-ribbon",
    "runs-card",
    "btn-refresh-runs",
    "path-input",
    "btn-open-path",
    "runs-list",
    "open-runs",
    "signals-card",
    "signal-count",
    "signal-filter",
    "btn-expand-all",
    "btn-collapse-all",
    "chk-selected-only",
    "btn-plot-selected",
    "btn-clear-selection",
    "signal-tree",
    "plot-tabs",
    "btn-fit",
    "btn-follow",
    "plot-window",
    "btn-normalize",
    "btn-clear-plot",
    "plot-status",
    "plot-canvas",
    "plot-empty",
    "plot-tooltip",
    "plot-legend",
    "dock",
    "console",
    "btn-clear-log",
    "console-lines",
    "dock-tabs",
    "tab-values",
    "tab-overrides",
    "tab-console",
    "values-hint",
    "values",
    "overrides",
    "values-count",
    "values-body",
    "toast",
    "footer",
    "layout",
    "sidebar",
    "content",
    "plot-wrap",
}

EXPECTED_BUTTONS = {
    "btn-set-speed",
    "btn-start",
    "btn-pause",
    "btn-resume",
    "btn-stop",
    "btn-reset",
    "btn-save-state",
    "btn-restore-state",
    "btn-open-config",
    "btn-refresh-runs",
    "btn-open-path",
    "btn-expand-all",
    "btn-collapse-all",
    "btn-plot-selected",
    "btn-clear-selection",
    "btn-fit",
    "btn-follow",
    "btn-normalize",
    "btn-clear-plot",
    "btn-clear-log",
}

PALETTE = {
    "bg": "#0d1117",
    "panel": "#111820",
    "panel-2": "#161f2a",
    "line": "#22303f",
    "text": "#d7e2ee",
    "muted": "#8ba3b8",
    "accent": "#4fc1ff",
    "ok": "#3fb950",
    "warn": "#d29922",
    "err": "#f85149",
}


class _PageParser(HTMLParser):
    def __init__(self) -> None:
        super().__init__(convert_charrefs=True)
        self.tags: list[tuple[str, dict[str, str | None]]] = []
        self.ids: list[str] = []

    def _record(self, tag: str, attrs: list[tuple[str, str | None]]) -> None:
        attributes = dict(attrs)
        self.tags.append((tag, attributes))
        if "id" in attributes:
            self.ids.append(attributes["id"] or "")

    def handle_starttag(self, tag: str, attrs: list[tuple[str, str | None]]) -> None:
        self._record(tag, attrs)

    def handle_startendtag(self, tag: str, attrs: list[tuple[str, str | None]]) -> None:
        self._record(tag, attrs)


def _index_text() -> str:
    return INDEX.read_text(encoding="utf-8")


def _parse_index() -> _PageParser:
    parser = _PageParser()
    parser.feed(_index_text())
    parser.close()
    return parser


def test_static_files_exist() -> None:
    assert INDEX.is_file(), f"missing {INDEX}"
    assert CSS.is_file(), f"missing {CSS}"


def test_index_references_static_assets() -> None:
    text = _index_text()
    assert '<link rel="stylesheet" href="/static/styles.css">' in text
    assert re.search(
        r'<script type="module" src="/static/app\.js"></script>\s*</body>',
        text,
    ), "app.js module script must be the last element before </body>"


def test_index_emits_the_exact_id_contract() -> None:
    parser = _parse_index()
    assert len(parser.ids) == len(set(parser.ids)), "duplicate ids in index.html"
    assert set(parser.ids) == EXPECTED_IDS


def test_buttons_use_the_button_classes() -> None:
    parser = _parse_index()
    buttons = {
        attrs.get("id"): attrs for tag, attrs in parser.tags if tag == "button"
    }
    assert set(buttons) == EXPECTED_BUTTONS

    allowed = {"btn", "primary", "ghost", "warn", "small"}
    for button_id, attrs in buttons.items():
        classes = set((attrs.get("class") or "").split())
        assert "btn" in classes, f"{button_id} is missing the btn class"
        assert classes <= allowed, f"{button_id} has unexpected classes: {classes}"

    assert "primary" in buttons["btn-start"]["class"].split()
    assert "warn" in buttons["btn-stop"]["class"].split()


def test_toggle_buttons_start_unpressed() -> None:
    parser = _parse_index()
    buttons = {
        attrs.get("id"): attrs for tag, attrs in parser.tags if tag == "button"
    }
    assert buttons["btn-follow"].get("aria-pressed") == "true"
    assert buttons["btn-normalize"].get("aria-pressed") == "false"


def test_values_table_contract() -> None:
    text = _index_text()
    assert (
        "<thead><tr><th>Run</th><th>Signal</th><th>Value</th><th>Override</th><th>Time</th><th>Actions</th></tr></thead>"
        in text
    )
    parser = _parse_index()
    assert any(
        tag == "tbody" and attrs.get("id") == "values-body"
        for tag, attrs in parser.tags
    )


def test_no_external_assets_or_inline_handlers() -> None:
    text = _index_text()
    for scheme in ("http://", "https://"):
        assert scheme not in text
    assert "http://" not in CSS.read_text(encoding="utf-8")
    assert "https://" not in CSS.read_text(encoding="utf-8")

    for _tag, attrs in _parse_index().tags:
        assert not any(name.lower().startswith("on") for name in attrs)


def test_attribution_is_repeated_in_markup_and_css() -> None:
    assert ATTRIBUTION in _index_text()
    assert ATTRIBUTION in CSS.read_text(encoding="utf-8")


def test_css_defines_the_palette() -> None:
    css = CSS.read_text(encoding="utf-8")
    for name, value in PALETTE.items():
        assert re.search(rf"--{re.escape(name)}:\s*{re.escape(value)};", css), (
            f"missing palette property --{name}: {value}"
        )


def test_state_snapshot_handling_contract() -> None:
    text = APP.read_text(encoding="utf-8")
    assert "function applySnapshot(" in text
    assert "function scheduleSnapshot(" in text
    assert "void scheduleSnapshot(body);" in text
    assert "body.session_id" in text
    assert "body.artifacts" in text
    assert "state.snapshotHandled" in text
    assert "state.snapshotClosed" in text
    assert "state.snapshotClosed.add" in text
    # A new session on the same path must reset that run's cursors and samples.
    assert "pathSessions" in text
    assert "resetRunSamples(runId)" in text
    # Session ids, not sim-time regressions, drive resets when available.
    assert "state.sessionId" in text
    assert "!sessionId && Number.isFinite(state.simTime)" in text
    assert "ignoring done for a stale session" in text
    # A reset retires the old session. A delayed state/snapshot/done response
    # from it must not rewrite the fresh state or re-mark the run finished.
    assert "retiredSessions" in text
    assert "state.retiredSessions.add(state.sessionId)" in text
    assert "state.retiredSessions.has(sessionId)" in text
    assert "state.retiredSessions.has(doneSession)" in text
    apply_state = text[text.index("function applyState(") : text.index("function applyBackendStatus(")]
    assert apply_state.index("state.retiredSessions.has(sessionId)") < apply_state.index(
        "state.simState = body.state.toLowerCase()"
    ), "a stale session must be rejected before it mutates the controls"
    # Auto-open must not steal focus from a run the user already selected.
    assert "state.selectedRunId === null" in text
    assert "function selectSnapshotRun(" in text
    # The done handler consumes the snapshot before it marks runs finished.
    assert "scheduleSnapshot(data, { finished: true })" in text
    # A finished open run suppresses the discovery scan's mtime-based LIVE marker.
    assert "opened && opened.finished" in text
    assert "finishedRunIds" in text


def test_engine_override_and_snapshot_contract() -> None:
    script = APP.read_text(encoding="utf-8")
    api = API.read_text(encoding="utf-8")
    for command in (
        "set_override",
        "clear_override",
        "list_overrides",
        "snapshot",
        "restore",
    ):
        assert command in script, f"app.js must send {command}"
    for element_id in (
        "state-path",
        "btn-save-state",
        "btn-restore-state",
        "active-overrides",
    ):
        assert element_id in script, f"app.js must reference #{element_id}"
    named = re.search(r"const NAMED_EVENTS = \[([^\]]*)\]", api)
    assert named, "api.js must declare NAMED_EVENTS"
    for kind in ("snapshot", "lifecycle"):
        assert f"'{kind}'" in named.group(1), f"NAMED_EVENTS must include {kind}"
    # Per-row Apply/Clear must drive the engine directly, not a viewer-side
    # transform, and must not persist overrides locally.
    row_fn = script[
        script.index("function createValueRow("): script.index("function updateValueRow(")
    ]
    assert "sendCommand('set_override'" in row_fn, "row Apply must call set_override"
    assert "sendCommand('clear_override'" in row_fn, "row Clear must call clear_override"
    assert "OVERRIDE_STORAGE_KEY" not in script, "viewer override storage must be gone"


def test_dock_overrides_tab_owns_the_active_list() -> None:
    html = _index_text()
    assert (
        html.index('id="tab-values"')
        < html.index('id="tab-overrides"')
        < html.index('id="tab-console"')
    ), "Overrides tab must sit between Values and Console"
    assert 'id="tab-overrides" class="dock-tab"' in html
    assert 'id="overrides" class="dock-panel overrides-panel hidden"' in html

    values_panel = html[html.index('id="values"') : html.index('id="overrides"')]
    assert 'id="active-overrides"' not in values_panel
    overrides_panel = html[html.index('id="overrides"') : html.index('id="console"')]
    assert 'id="active-overrides"' in overrides_panel

    script = APP.read_text(encoding="utf-8")
    tab_fn = script[
        script.index("function setDockTab(") : script.index("function showToast(")
    ]
    assert "['tab-overrides', 'overrides', 'overrides']" in tab_fn
    assert "name === 'overrides'" in tab_fn

    wire_fn = script[script.index("function wireUi(") : script.index("async function boot(")]
    assert "['tab-overrides', 'overrides']" in wire_fn
    assert "setDockTab('values');" in wire_fn

    css = CSS.read_text(encoding="utf-8")
    assert '#dock:not([data-tab="console"]) #btn-clear-log' in css
    assert '#dock:not([data-tab="values"]) #values-hint' in css
    assert "#values,\n#overrides,\n#console" in css
    assert ".overrides-panel .override-list" in css


def test_active_overrides_swap_row_button_styles() -> None:
    script = APP.read_text(encoding="utf-8")

    assert "function overrideKey(side, model, name)" in script
    assert "activeOverrides: new Set()," in script

    sync_fn = script[
        script.index("function syncRowOverride(") : script.index(
            "function renderActiveOverrides("
        )
    ]
    assert "state.activeOverrides.has(overrideKey(side, model, name))" in sync_fn
    assert "applyBtn.classList.toggle('primary', !active);" in sync_fn
    assert "applyBtn.classList.toggle('ghost', active);" in sync_fn
    assert "clearBtn.classList.toggle('primary', active);" in sync_fn
    assert "clearBtn.classList.toggle('ghost', !active);" in sync_fn

    render_fn = script[
        script.index("function renderActiveOverrides(") : script.index(
            "async function refreshActiveOverrides("
        )
    ]
    assert "const side = typeof item.side === 'string' ? item.side : 'output';" in render_fn
    assert "state.activeOverrides.add(overrideKey(side, model, name));" in render_fn
    assert (
        "for (const rowState of state.valueRows.values()) syncRowOverride(rowState);"
        in render_fn
    ), "the active list must resync every existing Value row"

    row_fn = script[
        script.index("function createValueRow(") : script.index("function updateValueRow(")
    ]
    assert "targetValue = target();" in row_fn
    assert "applyBtn," in row_fn and "clearBtn," in row_fn
    assert "target: targetValue," in row_fn

    values_fn = script[
        script.index("function renderValues(") : script.index("function plottedByRun(")
    ]
    assert "syncRowOverride(rowState);" in values_fn, (
        "newly created Value rows must pick up the cached active overrides"
    )


def test_parameter_rows_use_explicit_override_targets() -> None:
    script = APP.read_text(encoding="utf-8")

    refresh_fn = script[
        script.index("async function refreshValues(") : script.index(
            "function createValueRow("
        )
    ]
    for field in ("target_model", "target_name", "target_side"):
        assert f"info.{field}" in refresh_fn, (
            f"Values rows must carry SignalInfo {field}"
        )

    row_fn = script[
        script.index("function createValueRow(") : script.index(
            "function updateValueRow("
        )
    ]
    for field in ("target_model", "target_name", "target_side"):
        assert f"row.{field}" in row_fn, (
            f"override target must prefer the row's explicit {field}"
        )
    assert "const isParameter =" in row_fn
    assert "row.causality === 'parameter'" in row_fn
    assert "row.causality === 'calculatedParameter'" in row_fn
    assert "kInput.value = isParameter ? '0' : '1';" in row_fn, (
        "parameter rows must default k=0 while output rows keep k=1"
    )
    assert "mInput.value = isParameter ? parameterM : '0';" in row_fn, (
        "parameter rows must default m to the current value"
    )
    assert "sendCommand('set_override'" in row_fn
    assert "sendCommand('clear_override'" in row_fn
    assert "OVERRIDE_STORAGE_KEY" not in script


def test_history_load_and_selection_sync_contract() -> None:
    script = APP.read_text(encoding="utf-8")

    add_fn = script[
        script.index("function addSignalToActiveTab(") : script.index(
            "function addSelectedToActiveTab("
        )
    ]
    assert "state.runs.get(info.run_id)?.cursors.delete(signal.name);" in add_fn, (
        "adding a series must drop its stale cursor so history reloads"
    )

    poll_fn = script[
        script.index("function runTimeEnd(") : script.index("function normalizeEvent(")
    ]
    assert "function runTimeEnd(entry)" in poll_fn
    assert poll_fn.index("entry.info.live && Number.isFinite(state.simTime)") < poll_fn.index(
        "Number.isFinite(entry.info.time_end)"
    ), "live runTimeEnd must prefer current state.simTime over cached info.time_end"
    assert "const rolling = state.follow && state.windowSec > 0;" in poll_fn
    assert "const end = runTimeEnd(entry);" in poll_fn
    assert "Math.max(after, minCursor)" in poll_fn, (
        "rolling fetch must not re-read data older than the cursor"
    )

    leaf_fn = script[
        script.index("function renderSignalLeaf(") : script.index(
            "function renderSignalTree("
        )
    ]
    assert "removeSignalFromAllTabs(entry.info.run_id, signal.name);" in leaf_fn, (
        "tree uncheck must remove the signal from every plot tab"
    )

    clear_fn = script[
        script.index("function clearSelection(") : script.index(
            "function hasPlottedSignal("
        )
    ]
    assert "for (const tab of state.tabs) tab.series.clear();" in clear_fn
    assert "entry.cursors.clear();" in clear_fn
    assert "renderValues([]);" in clear_fn

    legend_fn = script[
        script.index("function handleLegendRemove(") : script.index("function setFollow(")
    ]
    assert "unselectIfUnplotted(series.runId, series.signal);" in legend_fn, (
        "legend remove must unselect only when no other tab plots the signal"
    )

    window_fn = script[
        script.index("$('plot-window')?.addEventListener('input'") : script.index(
            "$('btn-normalize')?.addEventListener("
        )
    ]
    assert "previous > 0 && state.windowSec === 0" in window_fn
    assert "entry.cursors.clear();" in window_fn, (
        "returning Window to 0 must backfill full history"
    )
    assert "void pollLive(true);" in window_fn


def test_plot_legend_sits_above_the_canvas() -> None:
    html = _index_text()
    assert html.index('id="plot-legend"') < html.index('class="plot-stage"'), (
        "the legend must be a flow row above the canvas, not an overlay"
    )
    css = CSS.read_text(encoding="utf-8")
    legend = css[css.index(".legend {") : css.index(".legend:empty")]
    assert "position: absolute" not in legend, "legend must not overlay the plot"


def test_plot_legend_run_prefix_is_conditional() -> None:
    script = PLOTS.read_text(encoding="utf-8")
    legend_fn = script[script.index("  _rebuildLegend() {") :]

    assert "const runIds = new Set(this.series.map((series) => series.runId));" in legend_fn, (
        "legend must count distinct run ids"
    )
    assert "const multiRun = runIds.size > 1;" in legend_fn
    assert "const fullText = `${runLabel} \\u2014 ${label}`;" in legend_fn, (
        "legend must keep the full run-prefixed text"
    )
    assert "const text = multiRun ? fullText : label;" in legend_fn, (
        "single-run legends show only the signal label"
    )
    assert "name.textContent = text;" in legend_fn
    assert "row.title = fullText;" in legend_fn, (
        "the full run-prefixed text must remain in the row title"
    )
    assert "toggle.setAttribute('aria-label', `Toggle ${fullText}`);" in legend_fn
    assert "remove.setAttribute('aria-label', `Remove ${fullText}`);" in legend_fn
    assert "name.style.maxWidth = '220px';" in legend_fn
    assert "name.style.textOverflow = 'ellipsis';" in legend_fn


def test_signal_role_badge_and_metadata_only_contract() -> None:
    script = APP.read_text(encoding="utf-8")
    css = CSS.read_text(encoding="utf-8")

    assert "signal.causality" in script
    leaf = script[
        script.index("function renderSignalLeaf(") : script.index(
            "function renderSignalTree("
        )
    ]
    assert "entry.info.kind === 'sqlite'" in leaf, (
        "role badges must be scoped to SQLite runs"
    )
    assert "tree-role ${role}" in leaf, "the leaf must render a role badge"
    assert "box.disabled = true" in leaf, "a metadata-only row must be disabled"
    assert "metadata-only" in leaf
    assert "'not recorded'" in leaf

    add_fn = script[
        script.index("function addSelectedToActiveTab(") : script.index(
            "function renderSignalLeaf("
        )
    ]
    assert "signal.recorded === false" in add_fn, (
        "metadata-only rows must not be plotted"
    )

    refresh_fn = script[
        script.index("async function refreshValues(") : script.index(
            "function createValueRow("
        )
    ]
    assert "recorded.has(name)" in refresh_fn, (
        "values must request only recorded signals"
    )

    assert ".tree-role" in css
    assert ".tree-role.input" in css
    assert ".tree-role.output" in css
    assert ".tree-role.parameter" in css
    assert ".tree-signal.metadata-only" in css


def test_save_restore_waits_for_completion_and_gates_controls() -> None:
    script = APP.read_text(encoding="utf-8")

    # Buttons are disabled while a checkpoint or lifecycle operation is pending.
    assert "state.snapshotPending" in script
    assert "state.lifecycleBusy" in script
    assert "snapshotBusy" in script
    assert "communicationBlocked" in script

    save_fn = script[
        script.index("async function saveSnapshot(") : script.index(
            "async function restoreSnapshot("
        )
    ]
    # Save must wait for its snapshot event instead of reporting "requested".
    assert "waitForEvent(" in save_fn
    assert "await waiter" in save_fn
    assert "snapshot requested" not in save_fn

    restore_fn = script[
        script.index("async function restoreSnapshot(") : script.index(
            "async function resetSimulation("
        )
    ]
    # Restore waits out a reset lifecycle before sending, and then waits for
    # its own lifecycle event.
    assert "await lifecycleIdle()" in restore_fn
    assert "waitForEvent(" in restore_fn
    assert "restore requested" not in restore_fn

    # Reset goes through the same lifecycle-aware wrapper, not sendCommand.
    assert "$('btn-reset')?.addEventListener('click', () => void resetSimulation())" in script
    reset_fn = script[
        script.index("async function resetSimulation(") : script.index(
            "function signalPath("
        )
    ]
    assert "await lifecycleIdle()" in reset_fn
    assert "waitForEvent(" in reset_fn


def test_snapshot_default_path_contract() -> None:
    script = APP.read_text(encoding="utf-8")
    assert "snapshotDefaultDir" in script
    assert "defaultSnapshotPath" in script
    assert "fillDefaultSnapshotPath" in script
    assert "config.snapshot_default_dir" in script
    # A blank field is filled before Save errors out.
    save_fn = script[
        script.index("async function saveSnapshot(") : script.index(
            "async function restoreSnapshot("
        )
    ]
    assert "fillDefaultSnapshotPath()" in save_fn
