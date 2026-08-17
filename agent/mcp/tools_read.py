"""Read-only MCP tools. They only issue inspector/analysis Command IR."""

from __future__ import annotations

from typing import Any, Callable

from agent.mcp.reaper_client import request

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
]


def _require(response: dict[str, Any], label: str) -> dict[str, Any]:
    if not response.get("success"):
        error = response.get("error") or {}
        raise RuntimeError(error.get("message") or f"{label} failed")
    result = response.get("result")
    return result if isinstance(result, dict) else {}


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
    raise RuntimeError(f"Unknown read tool: {name}")
