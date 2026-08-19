#!/usr/bin/env python3
"""Acceptance: Phase 28 connectivity, confirm gate, observation. No mastering render."""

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

PROBE = "Phase28Probe"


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


def track_ids(snapshot: dict) -> set[str]:
    found: set[str] = set()
    for row in snapshot.get("tracks") or []:
        if isinstance(row, dict) and isinstance(row.get("id"), str):
            found.add(row["id"])
    return found


def main() -> int:
    os.environ["REAPER_HOST"] = os.environ.get("REAPER_HOST") or "127.0.0.1"
    os.environ["REAPER_PORT"] = os.environ.get("REAPER_PORT") or "19847"
    host = os.environ["REAPER_HOST"]
    port = int(os.environ["REAPER_PORT"])
    wait_for_server(host, port, seconds=10)

    calls: list[str] = []

    def request_fn(command_type: str, parameters: dict | None = None) -> dict:
        calls.append(command_type)
        with ReaperClient(host, port, timeout=25.0) as client:
            return client.request(command_type, parameters)

    with ReaperClient(host, port, timeout=25.0) as client:
        ping = client.request("ping")
    result = require(ping, "ping")
    if result.get("version") != "0.18.0":
        fail("C++ ping version must stay 0.18.0", ping)
    if result.get("ok") is not True:
        fail("ping ok", ping)

    status = call_read("check_reaper", {}, request_fn)
    if status.get("connected") is not True:
        fail("check_reaper should be connected", status)
    if status.get("version") != "0.18.0":
        fail("check_reaper version", status)
    if status.get("readOnly") is not True or status.get("mutated") is True:
        fail("check_reaper is read-only", status)
    if calls != ["ping"]:
        fail("check_reaper must only ping", calls)

    before = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
    if before.get("kind") != "ProjectSnapshot":
        fail("baseline snapshot", before)
    baseline_ids = track_ids(before)
    baseline_undo = before.get("undo")
    gated_calls = len(calls)
    try:
        call_write("apply_master", {"intent": "streaming", "keepDynamic": True, "scope": "entire"}, request_fn)
        fail("apply_master without confirm must fail")
    except RuntimeError as exc:
        if "CONFIRM_REQUIRED" not in str(exc):
            fail("apply_master confirm prefix", str(exc))
    if len(calls) != gated_calls:
        fail("apply_master without confirm must not touch REAPER", calls[gated_calls:])
    if "apply_master" in calls[gated_calls:]:
        fail("apply_master Command IR must not run without confirm", calls)

    after_gate = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
    if track_ids(after_gate) != baseline_ids:
        fail("confirm gate must not change tracks", {"before": sorted(baseline_ids), "after": sorted(track_ids(after_gate))})
    if after_gate.get("undo") != baseline_undo:
        fail("confirm gate must not change undo", {"before": baseline_undo, "after": after_gate.get("undo")})

    track_id = None
    try:
        created = call_write("create_track", {"name": PROBE}, request_fn)
        track_id = created.get("trackId")
        if not isinstance(track_id, str) or not track_id.startswith("track_"):
            fail("create_track trackId", created)
        observed = call_read("get_last_observation", {}, request_fn)
        row = observed.get("observation") or {}
        if row.get("tool") != "create_track":
            fail("last observation tool", row)
        if not isinstance(row.get("latencyMs"), (int, float)):
            fail("last observation latency", row)
        if row.get("mutated") is not True:
            fail("create_track should be observed as mutated", row)
        after_create = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
        if track_id not in track_ids(after_create):
            fail("probe track missing", after_create)
    finally:
        if track_id:
            try:
                call_write("undo", {}, request_fn)
            except RuntimeError:
                with ReaperClient(host, port, timeout=25.0) as client:
                    client.request("delete_track", {"trackId": track_id})

    cleaned = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
    leftover = track_ids(cleaned) - baseline_ids
    if leftover:
        fail("probe track should be gone after undo", {"leftover": sorted(leftover)})

    print("PASS: Phase 28 reliability e2e")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
