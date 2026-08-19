"""Read-only MCP tools. They only issue inspector/analysis Command IR."""

from __future__ import annotations

from typing import Any, Callable

from agent.advisor import advise_snapshot, infer_advisor_focus
from agent.mcp.reaper_client import COMPARE_MIX_TIMEOUT, MIX_TIMEOUT, request
from agent.music_context import resolve_musical_context
from agent.schemas import UnsupportedIntent
from agent.targets import TargetError, parse_target, resolve_target
from agent.versions import diff_versions, list_versions
from agent.workflow import compile_workflow, compile_workflow_commands
from agent.observe import last_observation, observe_call
from agent.reliability import check_reaper_status

RequestFn = Callable[[str, dict[str, Any] | None], dict[str, Any]]


READ_TOOLS = [
    {
        "name": "get_project_snapshot",
        "description": "Read-only full ProjectSnapshot of the current REAPER project. Never mutates.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "attachAnalysis": {
                    "type": "boolean",
                    "description": "If true, attach analysis of the selected (or first resolvable) item.",
                },
                "pluginLimit": {"type": "integer", "minimum": 1, "maximum": 4096},
            },
        },
    },
    {
        "name": "get_selected_context",
        "description": "Read-only compact ProjectContext for the current REAPER selection.",
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "get_section_context",
        "description": "Read-only compact ProjectContext for a named section.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "sectionId": {"type": "string"},
                "sectionType": {
                    "type": "string",
                    "enum": ["intro", "verse", "pre_chorus", "chorus", "bridge", "outro", "custom"],
                },
                "occurrence": {"type": "integer", "minimum": -1, "maximum": 32},
            },
        },
    },
    {
        "name": "analyze_selected_midi",
        "description": "Analyze the selected MIDI item. Read-only. Fails if the source is not MIDI.",
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "analyze_selected_audio",
        "description": "Analyze the selected audio item. Read-only. Fails if the source is not audio.",
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "resolve_target",
        "description": (
            "Resolve a track query such as '두 번째 asdf', 'chorus guitar', or 'last synth' "
            "to a stable trackId plus confidence (FACT/INFERENCE). Read-only. "
            "Ambiguous matches fail — pass occurrence (1-based mixer order among name matches, "
            "or -1 for last) or an exact trackId. Does not rewrite synth to keys/piano."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "query": {
                    "type": "string",
                    "description": "Natural-language track query. Alias: target.",
                },
                "target": {"type": "string"},
                "occurrence": {
                    "type": "integer",
                    "minimum": -1,
                    "maximum": 32,
                    "description": "1-based mixer order among name matches, or -1 for last.",
                },
            },
        },
    },
    {
        "name": "resolve_musical_context",
        "description": (
            "Resolve key/mode/progression with FACT / INFERENCE / DEFAULT labels. Read-only. "
            "Priority: explicit user key → project MIDI harmony → nearby MIDI → audio harmony → "
            "deterministic C major I–V–vi–IV. Does not write MIDI or change the project."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "key": {"type": "string"},
                "mode": {"type": "string"},
                "progression": {"type": "array", "items": {"type": "string"}},
                "attachAnalysis": {
                    "type": "boolean",
                    "description": "Attach selected-item analysis before resolving. Default true.",
                },
            },
        },
    },
    {
        "name": "advise_project",
        "description": (
            "Read-only personal AI advisor. Reads ProjectSnapshot (and optional analysis) "
            "and returns structured FACT / INFERENCE / SUGGESTION. Never mutates. "
            "Use for 'analyze this project', 'what key is this?', 'why does the chorus feel weak?', "
            "production problems, producer/mix reviews. Suggestions have apply=false; "
            "do not call write tools unless the user explicitly asks to apply. "
            "Applyable suggestions include a ProductionPlan with apply=false; "
            "use apply_advice to execute one. "
            "Version comparison uses named logical versions (list_project_versions / "
            "diff_project_versions). Capture before changing; restore with restore_project_version. "
            "Do not invent a previous mix."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "question": {
                    "type": "string",
                    "description": "Utterance such as 'what key is this?' or 'analyze this project'.",
                },
                "focus": {
                    "type": "string",
                    "enum": ["analyze", "key", "chords", "chorus", "problems", "history", "bass_verse", "versions"],
                },
                "perspective": {
                    "type": "string",
                    "enum": ["general", "producer", "mix_engineer"],
                },
                "attachAnalysis": {
                    "type": "boolean",
                    "description": "Attach selected-item analysis before advising. Default true.",
                },
            },
        },
    },
    {
        "name": "list_project_versions",
        "description": (
            "List named logical versions stored for this project (sidecar JSON, not Git, "
            "not undo history). Read-only for REAPER; does not mutate the session. "
            "Use after capture_project_version. 'Give me three versions' lists stored names."
        ),
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "diff_project_versions",
        "description": (
            "Diff two named logical versions, or a version vs current. Read-only. "
            "from/to may be a version name/id or 'current'. Includes an INFERENCE balance heuristic."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "from": {"type": "string", "description": "Source version name/id, or current."},
                "to": {"type": "string", "description": "Target version name/id, or current. Default current."},
                "source": {"type": "string"},
                "target": {"type": "string"},
            },
        },
    },
    {
        "name": "analyze_mix",
        "description": (
            "Render a mix scope to WAV (native REAPER render) and measure loudness, peak, "
            "spectrum, stereo, and dynamics. Read-only for the RPP: sidecar WAVs only. "
            "Use for 'how loud is the chorus?' Scope: entire, range, section, or selection. "
            "Silent or failed renders error (SILENT_RENDER / RENDER_FAILED); never report success. "
            "Does not master or auto-mix."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "scope": {"type": "string", "enum": ["entire", "range", "section", "selection"]},
                "sectionId": {"type": "string"},
                "sectionType": {
                    "type": "string",
                    "enum": ["intro", "verse", "pre_chorus", "chorus", "bridge", "outro", "custom"],
                },
                "occurrence": {"type": "integer", "minimum": -1, "maximum": 32},
                "startSeconds": {"type": "number"},
                "endSeconds": {"type": "number"},
                "lengthSeconds": {"type": "number"},
                "lengthBars": {"type": "number"},
                "start": {"type": "object"},
            },
        },
    },
    {
        "name": "compare_mix",
        "description": (
            "Render two mix scopes and compare measurements. Canonical: "
            "'Make the chorus feel bigger than the verse' → a=verse, b=chorus, intent=bigger. "
            "Returns delta LUFS/peak/spectrum/stereo plus intentPassed and evidence. "
            "Measurement only; does not change the mix. Failed/silent analysis is an error."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "a": {"type": "object", "description": "Left/before target (same fields as analyze_mix)."},
                "b": {"type": "object", "description": "Right/after target."},
                "intent": {"type": "string", "enum": ["bigger"]},
            },
            "required": ["a", "b"],
        },
    },
    {
        "name": "validate_dsp_graph",
        "description": (
            "Validate a typed DSP Graph IR (nodes, connections, macros, cycles, gain caps). "
            "Offline schema/safety check only. Never emits JSFX/C++/EEL. Invalid graphs fail. "
            "To compile and insert, call insert_generated_fx or insert_reactive_fx."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "graph": {
                    "type": "object",
                    "description": "effect_graph object with nodes, connections, macros.",
                },
            },
            "required": ["graph"],
        },
    },
    {
        "name": "plan_production_workflow",
        "description": (
            "Inspect a structured production workflow before Apply. "
            "Use for 'Work this up: add drums and bass that fit this, make the guitar "
            "dreamy and distant, then verify.' / 'Show me a plan to work this up'. "
            "Returns goal, constraints, steps, expectedChanges, risk, verification, and "
            "compiled Command IR. Read-only: never mutates REAPER. "
            "Apply with apply_production_workflow. Not a new C++ type."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "workflow": {
                    "type": "string",
                    "description": "Named workflow. Default work_this_up.",
                },
                "goal": {"type": "string"},
                "intents": {
                    "type": "array",
                    "items": {"type": "object"},
                    "description": "Optional Production IR intents instead of a named workflow.",
                },
                "plan": {"type": "string"},
            },
        },
    },
    {
        "name": "check_reaper",
        "description": (
            "Read-only connectivity check. Canonical: 'Check whether REAPER is connected.' "
            "Returns connected, extension version, and latencyMs. "
            "If REAPER is unreachable, connected is false with error.code REAPER_DISCONNECTED. "
            "Never invents a session. Never mutates."
        ),
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "get_last_observation",
        "description": (
            "Return the last production observation from this MCP process "
            "(utterance/tool, Command IR, verification, error, latency). "
            "Read-only. Empty if nothing has been called yet."
        ),
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "list_plugin_allowlist",
        "description": (
            "Read the Windows plugin allowlist and inbox status. "
            "Does not search the web. Missing allowlist returns exists=false and an empty list."
        ),
        "inputSchema": {"type": "object", "properties": {}},
    },
]


def _require(response: dict[str, Any], label: str) -> dict[str, Any]:
    if not response.get("success"):
        error = response.get("error") or {}
        raise RuntimeError(error.get("message") or f"{label} failed")
    result = response.get("result")
    return result if isinstance(result, dict) else {}


def _snapshot(request_fn: RequestFn, attach_analysis: bool) -> dict[str, Any]:
    return _require(
        request_fn("get_project_snapshot", {"attachAnalysis": bool(attach_analysis)}),
        "get_project_snapshot",
    )


def _call_resolve_target(arguments: dict[str, Any], request_fn: RequestFn) -> dict[str, Any]:
    query = arguments.get("query", arguments.get("target"))
    if not isinstance(query, str) or not query.strip():
        raise RuntimeError("resolve_target.query is required.")
    snapshot = _snapshot(request_fn, False)
    parsed = parse_target(query)
    if "occurrence" in arguments and arguments["occurrence"] is not None:
        parsed["occurrence"] = int(arguments["occurrence"])
    try:
        hit = resolve_target(parsed, snapshot, required=True)
    except TargetError as exc:
        raise RuntimeError(str(exc)) from exc
    if hit is None:
        raise RuntimeError(f"Could not resolve track target {query!r}.")
    return hit.to_dict()


def _call_resolve_musical_context(arguments: dict[str, Any], request_fn: RequestFn) -> dict[str, Any]:
    attach = True if "attachAnalysis" not in arguments else bool(arguments["attachAnalysis"])
    snapshot = _snapshot(request_fn, attach)
    progression = arguments.get("progression")
    chords = [str(item) for item in progression] if isinstance(progression, list) else None
    musical = resolve_musical_context(
        snapshot,
        key=str(arguments["key"]) if isinstance(arguments.get("key"), str) else None,
        mode=str(arguments["mode"]) if isinstance(arguments.get("mode"), str) else None,
        progression=chords,
    )
    return musical.to_dict()


def _call_advise_project(arguments: dict[str, Any], request_fn: RequestFn) -> dict[str, Any]:
    attach = True if "attachAnalysis" not in arguments else bool(arguments["attachAnalysis"])
    snapshot = _snapshot(request_fn, attach)
    question = arguments.get("question")
    if not isinstance(question, str) or not question.strip():
        question = "Analyze this project."
    inferred = infer_advisor_focus(question)
    focus = str(arguments["focus"]).strip().lower() if isinstance(arguments.get("focus"), str) else inferred["focus"]
    perspective = (
        str(arguments["perspective"]).strip().lower()
        if isinstance(arguments.get("perspective"), str)
        else inferred["perspective"]
    )
    return advise_snapshot(snapshot, question=question.strip(), focus=focus, perspective=perspective).to_dict()


def _mix_target_args(arguments: dict[str, Any]) -> dict[str, Any]:
    parameters: dict[str, Any] = {}
    for key in (
        "scope",
        "sectionId",
        "sectionType",
        "occurrence",
        "startSeconds",
        "endSeconds",
        "lengthSeconds",
        "lengthBars",
        "lengthBeats",
        "lengthQn",
        "start",
    ):
        if key in arguments and arguments[key] is not None:
            parameters[key] = arguments[key]
    return parameters


def _request_mix(
    request_fn: RequestFn, command: str, parameters: dict[str, Any], timeout: float
) -> dict[str, Any]:
    try:
        return request_fn(command, parameters or None, timeout=timeout)  # type: ignore[misc]
    except TypeError:
        return request_fn(command, parameters or None)


def call_read(name: str, arguments: dict[str, Any] | None, request_fn: RequestFn = request) -> dict[str, Any]:
    arguments = arguments or {}
    return observe_call("read", name, arguments, lambda: _dispatch_read(name, arguments, request_fn))


def _dispatch_read(name: str, arguments: dict[str, Any], request_fn: RequestFn) -> dict[str, Any]:
    if name == "get_project_snapshot":
        parameters: dict[str, Any] = {}
        if "attachAnalysis" in arguments:
            parameters["attachAnalysis"] = bool(arguments["attachAnalysis"])
        if "pluginLimit" in arguments:
            parameters["pluginLimit"] = int(arguments["pluginLimit"])
        return _require(request_fn("get_project_snapshot", parameters or None), name)
    if name == "get_selected_context":
        return _require(request_fn("get_selected_context", None), name)
    if name == "get_section_context":
        parameters = {}
        if arguments.get("sectionId"):
            parameters["sectionId"] = str(arguments["sectionId"])
        if arguments.get("sectionType"):
            parameters["sectionType"] = str(arguments["sectionType"])
        if "occurrence" in arguments and arguments["occurrence"] is not None:
            parameters["occurrence"] = int(arguments["occurrence"])
        return _require(request_fn("get_section_context", parameters), name)
    if name in {"analyze_selected_midi", "analyze_selected_audio"}:
        result = _require(request_fn("analyze_source", None), name)
        kind = str(result.get("sourceKind") or "")
        wanted = "midi" if name.endswith("midi") else "audio"
        if kind != wanted:
            raise RuntimeError(f"Selected source is {kind or 'unknown'}, not {wanted}.")
        return result
    if name == "resolve_target":
        return _call_resolve_target(arguments, request_fn)
    if name == "resolve_musical_context":
        return _call_resolve_musical_context(arguments, request_fn)
    if name == "advise_project":
        return _call_advise_project(arguments, request_fn)
    if name == "list_project_versions":
        snapshot = _snapshot(request_fn, False)
        return {"versions": list_versions(snapshot)}
    if name == "diff_project_versions":
        snapshot = _snapshot(request_fn, False)
        source = arguments.get("from", arguments.get("source", "A"))
        target = arguments.get("to", arguments.get("target", "current"))
        if not isinstance(source, str) or not source.strip():
            source = "A"
        if not isinstance(target, str) or not target.strip():
            target = "current"
        try:
            return diff_versions(snapshot, source=source.strip(), target=target.strip())
        except ValueError as exc:
            raise RuntimeError(str(exc)) from exc
    if name == "analyze_mix":
        parameters = _mix_target_args(arguments)
        return _require(_request_mix(request_fn, "analyze_mix", parameters, MIX_TIMEOUT), name)
    if name == "compare_mix":
        a = arguments.get("a")
        b = arguments.get("b")
        if not isinstance(a, dict) or not isinstance(b, dict):
            raise RuntimeError("compare_mix requires a and b target objects.")
        parameters: dict[str, Any] = {"a": _mix_target_args(a), "b": _mix_target_args(b)}
        if isinstance(arguments.get("intent"), str) and arguments["intent"].strip():
            parameters["intent"] = str(arguments["intent"]).strip().lower()
        return _require(_request_mix(request_fn, "compare_mix", parameters, COMPARE_MIX_TIMEOUT), name)
    if name == "validate_dsp_graph":
        graph = arguments.get("graph", arguments)
        if not isinstance(graph, dict) or "nodes" not in graph:
            raise RuntimeError("validate_dsp_graph requires a graph object with nodes.")
        return _require(request_fn("validate_dsp_graph", {"graph": graph}), name)
    if name == "plan_production_workflow":
        snapshot = _snapshot(request_fn, True)
        try:
            payload = compile_workflow(
                snapshot,
                workflow=str(arguments["workflow"]).strip() if isinstance(arguments.get("workflow"), str) else None,
                intents=arguments.get("intents") if isinstance(arguments.get("intents"), list) else None,
                plan_label=str(arguments["plan"]).strip()
                if isinstance(arguments.get("plan"), str)
                else (str(arguments["goal"]).strip() if isinstance(arguments.get("goal"), str) else None),
            )
            payload["commands"] = compile_workflow_commands(payload, snapshot)
        except UnsupportedIntent as exc:
            raise RuntimeError(str(exc)) from exc
        payload["applied"] = False
        payload["readOnly"] = True
        payload["mutated"] = False
        return payload
    if name == "check_reaper":
        return check_reaper_status(request_fn)
    if name == "get_last_observation":
        return {"observation": last_observation(), "readOnly": True, "mutated": False}
    if name == "list_plugin_allowlist":
        return _require(request_fn("get_plugin_allowlist", None), name)
    raise RuntimeError(f"Unknown read tool: {name}")
