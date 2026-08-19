#!/usr/bin/env python3
"""Acceptance: Phase 20 apply_advice mutates, verifies, and undoes against REAPER."""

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

PROBE = "Phase20Probe"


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


def find_track(snapshot: dict, track_id: str | None = None, name: str | None = None) -> dict | None:
    for row in snapshot.get("tracks") or []:
        if not isinstance(row, dict):
            continue
        if track_id and row.get("id") == track_id:
            return row
        if name and str(row.get("name") or "") == name:
            return row
    return None


def volume_of(snapshot: dict, track_id: str) -> float:
    track = find_track(snapshot, track_id=track_id)
    if not track:
        fail("probe track missing", snapshot)
    try:
        return float(track.get("volume") or 0.0)
    except (TypeError, ValueError):
        fail("probe volume missing", track)
        return 0.0


def main() -> int:
    os.environ["REAPER_HOST"] = os.environ.get("REAPER_HOST") or "127.0.0.1"
    os.environ["REAPER_PORT"] = os.environ.get("REAPER_PORT") or "19847"
    host = os.environ["REAPER_HOST"]
    port = int(os.environ["REAPER_PORT"])
    wait_for_server(host, port, seconds=10)

    def request_fn(command_type: str, parameters: dict | None = None) -> dict:
        with ReaperClient(host, port, timeout=25.0) as client:
            return client.request(command_type, parameters)

    ping = require(request_fn("ping"), "ping")
    if ping.get("version") != "0.19.0":
        fail("extension version should be 0.19.0", ping)

    baseline = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
    created = call_write("create_track", {"name": PROBE}, request_fn)
    track_id = created.get("trackId")
    if not isinstance(track_id, str) or not track_id.startswith("track_"):
        fail("create_track should return trackId", created)

    applied = False
    try:
        call_write("update_track", {"trackId": track_id, "volume": 3.9}, request_fn)
        before = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
        vol_before = volume_of(before, track_id)

        advice = call_read("advise_project", {"question": "Analyze this project."}, request_fn)
        if advice.get("mutated") is not False or advice.get("readOnly") is not True:
            fail("advise_project must stay read-only", advice)
        after_advice = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
        if volume_of(after_advice, track_id) != vol_before:
            fail("advice must not change probe volume", {"before": vol_before, "after": after_advice})

        payload = {"intents": [{"type": "MakeQuieter", "target": PROBE, "factor": 0.5}]}
        loud = next((row for row in advice.get("suggestions") or [] if row.get("topic") == "loud_track"), None)
        if loud and loud.get("applyable") and loud.get("apply") is False:
            intents = ((loud.get("plan") or {}).get("intents") or [])
            target = intents[0].get("target") if intents and isinstance(intents[0], dict) else None
            if str(target or "").lower() in {PROBE.lower(), track_id.lower()}:
                payload = {"question": "Analyze this project.", "topic": "loud_track"}

        dry = call_write("apply_advice", {**payload, "dryRun": True}, request_fn)
        if dry.get("applied") is not False:
            fail("dryRun must not apply", dry)
        after_dry = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
        if volume_of(after_dry, track_id) != vol_before:
            fail("dryRun must not change probe volume", after_dry)

        result = call_write("apply_advice", payload, request_fn)
        applied = bool(result.get("applied"))
        if not applied:
            fail("apply_advice should set applied", result)
        verification = result.get("verification") or {}
        if verification.get("changed") is not True:
            fail("verification should report a change", result)
        if verification.get("matched") is not True:
            fail("verification should match MakeQuieter", result)

        after = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
        vol_after = volume_of(after, track_id)
        if not (vol_after < vol_before - 1e-6):
            fail("probe volume should drop after apply", {"before": vol_before, "after": vol_after})

        call_write("undo", {}, request_fn)
        restored = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
        if abs(volume_of(restored, track_id) - vol_before) > 1e-4:
            fail("one undo should restore probe volume", {"before": vol_before, "after": restored})
        applied = False
    finally:
        snap = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
        leftover = find_track(snap, track_id=track_id)
        if leftover is not None:
            try:
                if applied:
                    call_write("undo", {}, request_fn)
            except RuntimeError:
                pass
            snap = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
            leftover = find_track(snap, track_id=track_id)
            if leftover is not None:
                require(request_fn("delete_track", {"trackId": track_id}), "cleanup delete")

    cleaned = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
    if find_track(cleaned, name=PROBE) is not None:
        fail("probe track should be gone after cleanup", cleaned)
    if {row.get("id") for row in (cleaned.get("tracks") or [])} != {
        row.get("id") for row in (baseline.get("tracks") or [])
    }:
        fail("track set should match baseline after cleanup", {"before": baseline, "after": cleaned})

    print("PASS: Phase 20 apply advice e2e")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
