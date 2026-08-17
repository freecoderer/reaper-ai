"""Action MCP tools. They send existing high-level Command IR only."""

from __future__ import annotations

from typing import Any, Callable

from agent.mcp.reaper_client import request

RequestFn = Callable[[str, dict[str, Any] | None], dict[str, Any]]

WRITE_TOOLS = [
    {
        "name": "apply_mix",
        "description": "Apply a high-level mix intent through existing apply_mix Command IR.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "intent": {"type": "string"},
                "target": {"type": "string"},
                "trackId": {"type": "string"},
                "amount": {"type": "number"},
                "pan": {"type": "number"},
                "band": {"type": "string"},
                "other": {"type": "string"},
                "destName": {"type": "string"},
            },
            "required": ["intent"],
        },
    },
    {
        "name": "apply_sound",
        "description": "Apply a sound/effect intent through existing apply_sound Command IR.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "intent": {"type": "string"},
                "target": {"type": "string"},
                "trackId": {"type": "string"},
                "amount": {"type": "number"},
                "plugin": {"type": "string"},
                "source": {"type": "string"},
                "sourceTrackId": {"type": "string"},
            },
            "required": ["intent"],
        },
    },
    {
        "name": "apply_effect_automation",
        "description": "Automate an FX parameter over a section or time range.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "intent": {"type": "string"},
                "target": {"type": "string"},
                "trackId": {"type": "string"},
                "sectionType": {"type": "string"},
                "sectionId": {"type": "string"},
                "occurrence": {"type": "integer"},
                "amount": {"type": "number"},
                "bars": {"type": "number"},
            },
            "required": ["intent"],
        },
    },
    {
        "name": "apply_arrangement",
        "description": "Apply a section arrangement transform (maps to transform_section).",
        "inputSchema": {
            "type": "object",
            "properties": {
                "transform": {"type": "string"},
                "sectionType": {"type": "string"},
                "sectionId": {"type": "string"},
                "occurrence": {"type": "integer"},
                "amount": {"type": "number"},
                "layerRole": {"type": "string"},
                "bars": {"type": "number"},
            },
            "required": ["transform"],
        },
    },
    {
        "name": "create_accompaniment",
        "description": "Create source-fit accompaniment parts through create_accompaniment.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "roles": {"type": "array", "items": {"type": "string"}},
                "trackId": {"type": "string"},
                "itemId": {"type": "string"},
                "density": {"type": "number"},
                "trackName": {"type": "string"},
            },
            "required": ["roles"],
        },
    },
    {
        "name": "undo",
        "description": "Undo the last REAPER undo block created by the production OS.",
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "redo",
        "description": "Redo the last undone production OS undo block.",
        "inputSchema": {"type": "object", "properties": {}},
    },
]


def _require(response: dict[str, Any], label: str) -> dict[str, Any]:
    if not response.get("success"):
        error = response.get("error") or {}
        raise RuntimeError(error.get("message") or f"{label} failed")
    result = response.get("result")
    return result if isinstance(result, dict) else {}


def _copy(arguments: dict[str, Any], keys: tuple[str, ...]) -> dict[str, Any]:
    parameters: dict[str, Any] = {}
    for key in keys:
        if key in arguments and arguments[key] is not None:
            parameters[key] = arguments[key]
    return parameters


def call_write(name: str, arguments: dict[str, Any] | None, request_fn: RequestFn = request) -> dict[str, Any]:
    arguments = arguments or {}
    if name == "apply_mix":
        return _require(
            request_fn(
                "apply_mix",
                _copy(arguments, ("intent", "target", "trackId", "amount", "pan", "band", "other", "destName")),
            ),
            name,
        )
    if name == "apply_sound":
        return _require(
            request_fn(
                "apply_sound",
                _copy(
                    arguments,
                    ("intent", "target", "trackId", "amount", "plugin", "source", "sourceTrackId"),
                ),
            ),
            name,
        )
    if name == "apply_effect_automation":
        return _require(
            request_fn(
                "apply_effect_automation",
                _copy(
                    arguments,
                    (
                        "intent",
                        "target",
                        "trackId",
                        "sectionType",
                        "sectionId",
                        "occurrence",
                        "amount",
                        "bars",
                    ),
                ),
            ),
            name,
        )
    if name == "apply_arrangement":
        return _require(
            request_fn(
                "transform_section",
                _copy(
                    arguments,
                    ("transform", "sectionType", "sectionId", "occurrence", "amount", "layerRole", "bars"),
                ),
            ),
            name,
        )
    if name == "create_accompaniment":
        return _require(
            request_fn(
                "create_accompaniment",
                _copy(arguments, ("roles", "trackId", "itemId", "density", "trackName")),
            ),
            name,
        )
    if name == "undo":
        return _require(request_fn("undo", None), name)
    if name == "redo":
        return _require(request_fn("redo", None), name)
    raise RuntimeError(f"Unknown write tool: {name}")
