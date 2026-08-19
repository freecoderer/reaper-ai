#!/usr/bin/env python3
"""Acceptance: CB-04 production macros against a running REAPER."""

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


def ids(rows: list | None, key: str = "id") -> set[str]:
    found: set[str] = set()
    for row in rows or []:
        if isinstance(row, dict) and isinstance(row.get(key), str):
            found.add(row[key])
    return found


def find_named_new(snapshot: dict, name: str, baseline_ids: set[str], group: str = "tracks") -> dict | None:
    lowered = name.lower()
    for row in snapshot.get(group) or []:
        if not isinstance(row, dict):
            continue
        if str(row.get("name") or "").lower() != lowered:
            continue
        if row.get("id") not in baseline_ids:
            return row
    return None


def item_note_count(track: dict | None) -> int:
    if not track:
        return 0
    count = 0
    for item in track.get("items") or []:
        notes = item.get("notes") or []
        count += len(notes)
        if item.get("noteCount"):
            count = max(count, int(item["noteCount"]))
    return count


def fx_blob(track: dict | None) -> str:
    if not track:
        return ""
    parts = []
    for fx in track.get("fx") or []:
        parts.append(str(fx.get("name") or ""))
        parts.append(str(fx.get("ident") or ""))
    return " ".join(parts).lower()


def has_wash_fx(track: dict | None) -> bool:
    blob = fx_blob(track)
    return "reverb" in blob or "verbate" in blob or "verb" in blob or "delay" in blob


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
    tracks_before = ids(baseline.get("tracks"))
    sections_before = ids(baseline.get("sections"))

    dry = call_write("apply_production_plan", {"macro": "dream_pop_verse", "dryRun": True}, request_fn)
    if dry.get("applied") is not False:
        fail("dryRun must not apply", dry)
    after_dry = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
    if ids(after_dry.get("tracks")) != tracks_before:
        fail("dryRun must not create tracks", after_dry)
    if ids(after_dry.get("sections")) != sections_before:
        fail("dryRun must not create sections", after_dry)

    applied = False
    try:
        result = call_write("apply_production_plan", {"macro": "dream_pop_verse", "bars": 8}, request_fn)
        applied = bool(result.get("applied"))
        if not applied:
            fail("macro apply should set applied", result)
        stages = result.get("stages") or []
        intents = [row.get("intent") for row in stages if isinstance(row, dict)]
        if "CreateSection" not in intents or intents.count("CreateMidiPart") != 2:
            fail("stages should list section + pad + melody", result)
        if "MakeDreamier" not in intents or "MoveInstrumentBackward" not in intents:
            fail("stages should list wash and backward mix", result)

        after = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
        verse = find_named_new(after, "Verse", sections_before, "sections")
        if not verse:
            fail("macro should create a Verse section", after)
        pad = find_named_new(after, "Dream Pad", tracks_before)
        melody = find_named_new(after, "AI Melody", tracks_before)
        if not pad or not melody:
            fail("macro should create Dream Pad and AI Melody", {"pad": pad, "melody": melody})
        if not (pad.get("items") or []) or item_note_count(pad) < 1:
            fail("Dream Pad should have MIDI", pad)
        if not (melody.get("items") or []) or item_note_count(melody) < 1:
            fail("AI Melody should have MIDI", melody)
        if not has_wash_fx(pad) and not (pad.get("fx") or []):
            fail("Dream Pad should have wash FX after make_dreamier", pad)

        call_write("undo", {}, request_fn)
        restored = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
        if ids(restored.get("tracks")) != tracks_before:
            fail("one undo should restore tracks", {"before": sorted(tracks_before), "after": restored})
        if find_named_new(restored, "Dream Pad", tracks_before) or find_named_new(restored, "AI Melody", tracks_before):
            fail("one undo should remove macro tracks", restored)
        applied = False
    finally:
        if applied:
            for _ in range(8):
                snap = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
                leftover_tracks = ids(snap.get("tracks")) - tracks_before
                leftover_sections = ids(snap.get("sections")) - sections_before
                if not leftover_tracks and not leftover_sections:
                    break
                try:
                    call_write("undo", {}, request_fn)
                except RuntimeError:
                    for track_id in leftover_tracks:
                        require(request_fn("delete_track", {"trackId": track_id}), "cleanup delete")
                    break

    cleaned = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
    if ids(cleaned.get("tracks")) != tracks_before:
        fail("probe tracks should be gone after undo", cleaned)

    print("PASS: CB-04 production macros e2e")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
