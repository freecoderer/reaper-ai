#!/usr/bin/env python3
"""Acceptance: Phase 21 named versions capture/diff/restore against a running REAPER."""

from __future__ import annotations

import json
import os
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "clients" / "cli"))

from agent.mcp.tools_read import call_read  # noqa: E402
from agent.mcp.tools_write import call_write  # noqa: E402
from reaper_cmd import ReaperClient, wait_for_server  # noqa: E402

PROBE = "Phase21Probe"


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
    return float(track.get("volume") or 0.0)


def main() -> int:
    handle = tempfile.NamedTemporaryFile(prefix="reaper-ai-versions-e2e-", suffix=".json", delete=False)
    handle.close()
    os.environ["REAPER_AI_VERSIONS_PATH"] = handle.name
    os.environ["REAPER_HOST"] = os.environ.get("REAPER_HOST") or "127.0.0.1"
    os.environ["REAPER_PORT"] = os.environ.get("REAPER_PORT") or "19847"
    host = os.environ["REAPER_HOST"]
    port = int(os.environ["REAPER_PORT"])
    wait_for_server(host, port, seconds=10)

    def request_fn(command_type: str, parameters: dict | None = None) -> dict:
        with ReaperClient(host, port, timeout=25.0) as client:
            return client.request(command_type, parameters)

    ping = require(request_fn("ping"), "ping")
    if ping.get("version") != "0.18.0":
        fail("extension version should be 0.18.0", ping)

    baseline = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
    created = call_write("create_track", {"name": PROBE}, request_fn)
    track_id = created.get("trackId")
    if not isinstance(track_id, str) or not track_id.startswith("track_"):
        fail("create_track should return trackId", created)

    restored = False
    try:
        call_write("update_track", {"trackId": track_id, "volume": 2.0}, request_fn)
        before = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
        vol_a = volume_of(before, track_id)

        a = call_write("capture_project_version", {"name": "A", "notes": "hot probe"}, request_fn)
        if a.get("mutated") is not False:
            fail("capture must not mutate REAPER", a)
        after_cap = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
        if volume_of(after_cap, track_id) != vol_a:
            fail("capture changed volume", after_cap)

        call_write("update_track", {"trackId": track_id, "volume": 0.8}, request_fn)
        after_op = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
        vol_b = volume_of(after_op, track_id)
        if not (vol_b < vol_a - 1e-6):
            fail("operation should lower probe", {"a": vol_a, "b": vol_b})
        b = call_write("capture_project_version", {"name": "B", "notes": "quiet probe"}, request_fn)
        if b["version"]["notes"] != "quiet probe":
            fail("B notes missing", b)

        listed = call_read("list_project_versions", {}, request_fn)
        names = [row.get("name") for row in listed.get("versions") or []]
        if "A" not in names or "B" not in names:
            fail("list should include A and B", listed)
        if not all(row.get("notes") for row in listed["versions"] if row.get("name") in {"A", "B"}):
            fail("notes should survive on list", listed)

        diff = call_read("diff_project_versions", {"from": "A", "to": "B"}, request_fn)
        if diff.get("changed") is not True:
            fail("A vs B should differ", diff)

        dry = call_write("restore_project_version", {"version": "A", "dryRun": True}, request_fn)
        if dry.get("applied") is not False:
            fail("dry restore must not apply", dry)
        if volume_of(call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn), track_id) != vol_b:
            fail("dry restore changed volume")

        result = call_write("restore_project_version", {"version": "A", "confirm": True}, request_fn)
        restored = bool(result.get("applied"))
        if not restored:
            fail("restore A should apply", result)
        live = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
        if abs(volume_of(live, track_id) - vol_a) > 1e-3:
            fail("restore A should return probe volume", {"want": vol_a, "got": volume_of(live, track_id)})
        listed_after = call_read("list_project_versions", {}, request_fn)
        notes = {row.get("name"): row.get("notes") for row in listed_after.get("versions") or []}
        if notes.get("A") != "hot probe" or notes.get("B") != "quiet probe":
            fail("notes must survive restore", listed_after)

        call_write("undo", {}, request_fn)
        undone = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
        if abs(volume_of(undone, track_id) - vol_b) > 1e-3:
            fail("one undo after restore should return B volume", {"want": vol_b, "got": volume_of(undone, track_id)})
        restored = False
    finally:
        snap = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
        leftover = find_track(snap, track_id=track_id)
        if leftover is not None:
            try:
                if restored:
                    call_write("undo", {}, request_fn)
            except RuntimeError:
                pass
            snap = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
            leftover = find_track(snap, track_id=track_id)
            if leftover is not None:
                require(request_fn("delete_track", {"trackId": track_id}), "cleanup delete")
        try:
            os.unlink(handle.name)
        except OSError:
            pass

    cleaned = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
    if find_track(cleaned, name=PROBE) is not None:
        fail("probe track should be gone after cleanup", cleaned)
    if {row.get("id") for row in (cleaned.get("tracks") or [])} != {
        row.get("id") for row in (baseline.get("tracks") or [])
    }:
        fail("track set should match baseline after cleanup", {"before": baseline, "after": cleaned})

    print("PASS: Phase 21 versions e2e")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
