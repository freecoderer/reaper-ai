#!/usr/bin/env python3
"""Acceptance: thin MCP adapter over live Command IR (Phase 18)."""

from __future__ import annotations

import json
import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "clients" / "cli"))

from agent.mcp.tools_read import call_read  # noqa: E402
from agent.mcp.tools_write import call_write  # noqa: E402
from reaper_cmd import ReaperClient, wait_for_server  # noqa: E402


def fail(message: str, payload: object | None = None) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    if payload is not None:
        print(json.dumps(payload, indent=2, ensure_ascii=False), file=sys.stderr)
    raise SystemExit(1)


def require(response: dict, label: str) -> dict:
    if not response.get("success"):
        fail(f"{label} failed", response)
    result = response.get("result")
    if not isinstance(result, dict):
        fail(f"{label} missing result", response)
    return result


def main() -> int:
    os.environ["REAPER_HOST"] = os.environ.get("REAPER_HOST") or "127.0.0.1"
    os.environ["REAPER_PORT"] = os.environ.get("REAPER_PORT") or "19847"
    host = os.environ["REAPER_HOST"]
    port = int(os.environ["REAPER_PORT"])
    wait_for_server(host, port, seconds=10)

    def request_fn(command_type: str, parameters: dict | None = None) -> dict:
        with ReaperClient(host, port, timeout=25.0) as client:
            return client.request(command_type, parameters)

    first = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
    if first.get("kind") != "ProjectSnapshot" or first.get("readOnly") is not True:
        fail("MCP snapshot kind", first)
    undo_before = first.get("undo")
    tracks_before = {track["id"] for track in first.get("tracks", [])}
    second = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
    if second.get("undo") != undo_before:
        fail("MCP read must not change undo", {"before": undo_before, "after": second.get("undo")})
    if {track["id"] for track in second.get("tracks", [])} != tracks_before:
        fail("MCP read must not change tracks", second)

    created = require(request_fn("create_track", {"name": "AI MCP Probe"}), "create probe")
    track_id = created["trackId"]
    before = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
    probe = next(t for t in before["tracks"] if t["id"] == track_id)
    call_write("apply_mix", {"intent": "set_pan", "trackId": track_id, "pan": -0.25}, request_fn)
    after = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
    changed = next(t for t in after["tracks"] if t["id"] == track_id)
    if abs(float(changed.get("pan") or 0) - (-0.25)) > 1e-4:
        fail("MCP apply_mix should change pan in snapshot", {"before": probe, "after": changed})
    call_write("undo", {}, request_fn)
    restored = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
    back = next(t for t in restored["tracks"] if t["id"] == track_id)
    if abs(float(back.get("pan") or 0) - float(probe.get("pan") or 0)) > 1e-4:
        fail("MCP undo should restore pan", {"before": probe, "after": back})
    require(request_fn("undo"), "undo create")

    print("PASS: Phase 18 MCP adapter over Command IR")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
