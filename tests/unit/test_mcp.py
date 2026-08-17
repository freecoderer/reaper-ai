#!/usr/bin/env python3
"""Unit tests for the thin MCP adapter. No REAPER required."""

from __future__ import annotations

import json
import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tests" / "unit"))

from agent.mcp.server import all_tools, dispatch_tool  # noqa: E402
from agent.mcp.tools_read import call_read  # noqa: E402
from agent.mcp.tools_write import call_write  # noqa: E402
from agent.mcp.reaper_client import ReaperConfigError, reaper_host  # noqa: E402
from mcp_stdio_handshake import run_handshake  # noqa: E402


def fail(message: str, payload: object | None = None) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    if payload is not None:
        print(json.dumps(payload, indent=2, ensure_ascii=False), file=sys.stderr)
    raise SystemExit(1)


def check(cond: bool, message: str, payload: object | None = None) -> None:
    if not cond:
        fail(message, payload)


def main() -> int:
    names = {tool["name"] for tool in all_tools()}
    check("get_project_snapshot" in names, "snapshot tool", sorted(names))
    check("apply_arrangement" in names, "arrangement tool", sorted(names))
    check("undo" in names and "redo" in names, "undo/redo tools", sorted(names))
    check(len(names) == 12, "exactly 12 tools", sorted(names))

    calls: list[tuple[str, dict | None]] = []

    def fake_request(command_type: str, parameters: dict | None = None) -> dict:
        calls.append((command_type, parameters))
        if command_type == "get_project_snapshot":
            return {"success": True, "result": {"kind": "ProjectSnapshot", "readOnly": True, "tracks": []}}
        if command_type == "analyze_source":
            return {"success": True, "result": {"sourceKind": "midi", "bpm": 120}}
        if command_type == "transform_section":
            return {"success": True, "result": {"transform": parameters.get("transform") if parameters else None}}
        if command_type == "undo":
            return {"success": True, "result": {"label": "AI: Set track volume"}}
        return {"success": True, "result": {}}

    snap = call_read("get_project_snapshot", {"attachAnalysis": False}, fake_request)
    check(snap["kind"] == "ProjectSnapshot", "snapshot payload", snap)
    check(calls[0] == ("get_project_snapshot", {"attachAnalysis": False}), "snapshot command", calls)

    midi = call_read("analyze_selected_midi", {}, fake_request)
    check(midi["sourceKind"] == "midi", "midi analysis", midi)

    def audio_request(command_type: str, parameters: dict | None = None) -> dict:
        return {"success": True, "result": {"sourceKind": "audio"}}

    try:
        call_read("analyze_selected_midi", {}, audio_request)
        fail("midi tool must reject audio")
    except RuntimeError:
        pass

    arranged = call_write("apply_arrangement", {"transform": "increase_energy", "sectionType": "chorus"}, fake_request)
    check(arranged["transform"] == "increase_energy", "arrangement maps to transform_section", arranged)
    check(any(row[0] == "transform_section" for row in calls), "used transform_section", calls)

    undone = call_write("undo", {}, fake_request)
    check("label" in undone, "undo result", undone)

    try:
        dispatch_tool("not_a_tool", {})
        fail("unknown tool must raise")
    except RuntimeError:
        pass

    saved = os.environ.pop("REAPER_HOST", None)
    try:
        reaper_host(load_files=False)
        fail("reaper_host must fail without REAPER_HOST")
    except ReaperConfigError:
        pass
    finally:
        if saved is not None:
            os.environ["REAPER_HOST"] = saved

    run_handshake(sys.executable, ROOT)
    print("PASS: MCP adapter unit tests")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
