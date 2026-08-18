#!/usr/bin/env python3
"""Acceptance: CB-03 target resolver against a running REAPER."""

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


def close(actual: float, expected: float, tol: float = 0.05) -> bool:
    return abs(float(actual) - expected) <= tol


def find_track(snapshot: dict, track_id: str) -> dict | None:
    for track in snapshot.get("tracks") or []:
        if track.get("id") == track_id:
            return track
    return None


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
    if ping.get("version") != "0.18.0":
        fail("extension version should be 0.18.0", ping)

    created: list[str] = []
    try:
        first = call_write("create_track", {"name": "asdf"}, request_fn)
        second = call_write("create_track", {"name": "asdf"}, request_fn)
        piano = call_write("create_track", {"name": "Piano"}, request_fn)
        synth = call_write("create_track", {"name": "Lead Synth"}, request_fn)
        for row in (first, second, piano, synth):
            track_id = row.get("trackId")
            if not isinstance(track_id, str) or not track_id.startswith("track_"):
                fail("create_track should return trackId", row)
            created.append(track_id)

        resolved = call_read("resolve_target", {"query": "두 번째 asdf"}, request_fn)
        if resolved.get("trackId") != created[1]:
            fail("두 번째 asdf should be the second mixer match", {"resolved": resolved, "created": created})

        english = call_read("resolve_target", {"query": "the second asdf"}, request_fn)
        if english.get("trackId") != created[1]:
            fail("the second asdf should match the same track", english)

        last_synth = call_read("resolve_target", {"query": "last synth"}, request_fn)
        if last_synth.get("trackId") != created[3]:
            fail("last synth must not resolve to Piano", {"last_synth": last_synth, "created": created})

        try:
            call_read("resolve_target", {"query": "asdf"}, request_fn)
            fail("plain asdf with two matches must be ambiguous")
        except RuntimeError as exc:
            if "Ambiguous" not in str(exc) and "occurrence" not in str(exc).lower():
                fail("ambiguous asdf should ask for occurrence", str(exc))

        undo_before = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
        before_track = find_track(undo_before, created[1])
        if not before_track:
            fail("second asdf missing before volume", undo_before)
        volume_before = float(before_track.get("volume") or 1.0)

        call_write("update_track", {"target": "두 번째 asdf", "volume": 0.4}, request_fn)
        after = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
        quieter = find_track(after, created[1])
        if not quieter or not close(float(quieter.get("volume") or -1), 0.4):
            fail("update_track target should set second asdf volume", quieter)
        first_live = find_track(after, created[0])
        if not first_live or not close(float(first_live.get("volume") or -1), volume_before):
            fail("first asdf volume should be unchanged", first_live)

        musical = call_read("resolve_musical_context", {"key": "F", "mode": "minor"}, request_fn)
        if musical.get("key") != "F" or musical.get("kind") != "FACT":
            fail("explicit musical context is FACT", musical)

        unlabeled = call_read("resolve_musical_context", {"attachAnalysis": False}, request_fn)
        if unlabeled.get("kind") not in {"FACT", "INFERENCE", "DEFAULT"}:
            fail("musical context must label kind", unlabeled)
        if not isinstance(unlabeled.get("key"), str) or not unlabeled.get("key"):
            fail("musical context key", unlabeled)

        call_write("undo", {}, request_fn)
        restored = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
        restored_track = find_track(restored, created[1])
        if not restored_track or not close(float(restored_track.get("volume") or -1), volume_before):
            fail("undo should restore second asdf volume", restored_track)
    finally:
        for _ in range(12):
            snap = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
            leftover = [track_id for track_id in created if find_track(snap, track_id)]
            if not leftover:
                break
            try:
                call_write("undo", {}, request_fn)
            except RuntimeError:
                for track_id in leftover:
                    require(request_fn("delete_track", {"trackId": track_id}), "cleanup delete")
                break

    cleaned = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
    still = [track_id for track_id in created if find_track(cleaned, track_id)]
    if still:
        fail("probe tracks should be gone after undos", still)

    print("PASS: CB-03 target resolver e2e")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
