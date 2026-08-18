"""Read-only MCP tools. They only issue inspector/analysis Command IR."""

from __future__ import annotations

from typing import Any, Callable

from agent.advisor import advise_snapshot, infer_advisor_focus
from agent.mcp.reaper_client import request
from agent.music_context import resolve_musical_context
from agent.targets import TargetError, parse_target, resolve_target
from agent.versions import diff_versions, list_versions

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


def call_read(name: str, arguments: dict[str, Any] | None, request_fn: RequestFn = request) -> dict[str, Any]:
    arguments = arguments or {}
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
    raise RuntimeError(f"Unknown read tool: {name}")
