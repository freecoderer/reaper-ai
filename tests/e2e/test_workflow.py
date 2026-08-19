#!/usr/bin/env python3
"""Acceptance: Phase 27 production workflow inspect / apply / verify / undo."""

from __future__ import annotations

import json
import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "clients" / "cli"))

from agent.loop import ConversationAgent  # noqa: E402
from agent.mcp.tools_read import call_read  # noqa: E402
from agent.mcp.tools_write import call_write  # noqa: E402
from reaper_cmd import ReaperClient, wait_for_server  # noqa: E402

GM_KICK = 36
GM_SNARE = 38
GM_HAT = 42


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


def find_named(snapshot: dict, name: str, group: str = "tracks") -> dict | None:
    lowered = name.lower()
    for row in snapshot.get(group) or []:
        if isinstance(row, dict) and str(row.get("name") or "").lower() == lowered:
            return row
    return None


def find_named_new(snapshot: dict, name: str, baseline_ids: set[str], group: str = "tracks") -> dict | None:
    row = find_named(snapshot, name, group)
    if row and row.get("id") not in baseline_ids:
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


def has_guitar(snapshot: dict) -> bool:
    return find_named(snapshot, "guitar") is not None


def insert_bar1_stabs(request_fn, item_id: str) -> None:
    for beat, pitch, velocity in ((1, 60, 110), (2, 64, 90), (3, 67, 100), (4, 72, 80)):
        require(
            request_fn(
                "insert_midi_note",
                {
                    "itemId": item_id,
                    "pitch": pitch,
                    "velocity": velocity,
                    "start": {"bar": 1, "beat": beat, "tick": 0},
                    "lengthBeats": 1,
                },
            ),
            f"insert source note beat {beat}",
        )


class _Client:
    def __init__(self, request_fn) -> None:
        self._request_fn = request_fn

    def request(self, command_type: str, parameters: dict | None = None) -> dict:
        return self._request_fn(command_type, parameters)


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

    if not has_guitar(baseline):
        try:
            call_write("apply_production_workflow", {}, request_fn)
            fail("missing guitar must fail before the fixture exists")
        except RuntimeError as exc:
            text = str(exc)
            if "TRACK_NOT_FOUND" not in text and "NO_SOURCE" not in text and "not ready" not in text.lower():
                fail("missing guitar should be an honest gap", text)

    existing_guitar = find_named(baseline, "guitar")
    created_guitar = False
    if existing_guitar and isinstance(existing_guitar.get("id"), str):
        guitar_id = existing_guitar["id"]
    else:
        guitar = require(request_fn("create_track", {"name": "Guitar"}), "create guitar")
        guitar_id = guitar.get("trackId")
        created_guitar = True
        if not isinstance(guitar_id, str) or not guitar_id.startswith("track_"):
            fail("guitar should return trackId", guitar)

    applied = False
    fixture_tracks = tracks_before
    fixture_sections = sections_before
    try:
        source_item = require(
            request_fn(
                "create_midi_item",
                {"trackId": guitar_id, "start": {"bar": 1, "beat": 1, "tick": 0}, "lengthBars": 4},
            ),
            "create_midi_item",
        )
        item_id = source_item.get("itemId")
        if not isinstance(item_id, str) or not item_id.startswith("item_"):
            fail("midi item should return itemId", source_item)
        insert_bar1_stabs(request_fn, item_id)
        require(request_fn("select_item", {"itemId": item_id}), "select guitar midi")

        fixture = call_read("get_project_snapshot", {"attachAnalysis": True}, request_fn)
        fixture_tracks = ids(fixture.get("tracks"))
        fixture_sections = ids(fixture.get("sections"))
        guitar_before = find_named(fixture, "guitar")
        guitar_fx_before = len((guitar_before or {}).get("fx") or [])
        guitar_volume_before = float((guitar_before or {}).get("volume") or 1.0)

        planned = call_read("plan_production_workflow", {}, request_fn)
        if planned.get("applied") or planned.get("mutated"):
            fail("plan_production_workflow must not mutate", planned)
        if planned.get("readOnly") is not True:
            fail("plan_production_workflow is read-only", planned)
        if planned.get("ready") is not True:
            fail("fixture with guitar MIDI should be ready", planned)
        after_plan = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
        if ids(after_plan.get("tracks")) != fixture_tracks or ids(after_plan.get("sections")) != fixture_sections:
            fail("inspect must not create tracks or sections", after_plan)

        agent = ConversationAgent(_Client(request_fn))
        inspected = agent.say("Show me a plan to work this up.")
        if inspected.get("verified", {}).get("mutated"):
            fail("NL inspect must not mutate", inspected)
        after_inspect = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
        if ids(after_inspect.get("tracks")) != fixture_tracks:
            fail("NL inspect must not create tracks", after_inspect)

        result = call_write("apply_production_workflow", {}, request_fn)
        applied = bool(result.get("applied"))
        if not applied:
            fail("apply_production_workflow should set applied", result)
        if not isinstance(result.get("verification"), dict):
            fail("apply should return verification", result)

        after = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
        if not find_named(after, "verse", "sections") and not find_named_new(after, "verse", fixture_sections, "sections"):
            fail("workflow should create or keep a Verse section", after)
        drums = find_named_new(after, "drums", fixture_tracks)
        bass = find_named_new(after, "bass", fixture_tracks)
        if not drums or not bass:
            fail("workflow should create Drums and Bass", {"drums": drums, "bass": bass})
        if item_note_count(drums) < 1:
            fail("Drums should have MIDI", drums)
        if item_note_count(bass) < 1:
            fail("Bass should have MIDI", bass)
        pitches = set()
        for item in drums.get("items") or []:
            for note in item.get("notes") or []:
                pitches.add(int(note.get("pitch") or 0))
        if pitches and GM_KICK not in pitches and GM_HAT not in pitches and GM_SNARE not in pitches:
            fail("drum MIDI should look like a kit", {"pitches": sorted(pitches)})
        guitar_after = find_named(after, "guitar")
        if not guitar_after:
            fail("guitar should remain", after)
        if not has_wash_fx(guitar_after) and len(guitar_after.get("fx") or []) <= guitar_fx_before:
            fail("guitar should gain dreamy wash FX", guitar_after)
        try:
            volume_after = float(guitar_after.get("volume") or 1.0)
        except (TypeError, ValueError):
            volume_after = guitar_volume_before
        if volume_after > guitar_volume_before + 0.001:
            fail("distant mix should not raise guitar volume", {"before": guitar_volume_before, "after": volume_after})

        call_write("undo", {}, request_fn)
        restored = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
        if find_named_new(restored, "drums", fixture_tracks) or find_named_new(restored, "bass", fixture_tracks):
            fail("one undo should remove drums/bass", restored)
        if ids(restored.get("tracks")) != fixture_tracks:
            fail("one undo should restore fixture tracks", {"before": sorted(fixture_tracks), "after": restored})
        applied = False
    finally:
        if applied:
            for _ in range(8):
                snap = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
                leftover_tracks = ids(snap.get("tracks")) - fixture_tracks
                leftover_sections = ids(snap.get("sections")) - fixture_sections
                if not leftover_tracks and not leftover_sections:
                    break
                try:
                    call_write("undo", {}, request_fn)
                except RuntimeError:
                    for track_id in leftover_tracks:
                        require(request_fn("delete_track", {"trackId": track_id}), "cleanup delete")
                    break
        try:
            if created_guitar:
                require(request_fn("delete_track", {"trackId": guitar_id}), "cleanup guitar")
        except Exception:
            pass

    cleaned = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
    if created_guitar and guitar_id in ids(cleaned.get("tracks")):
        fail("guitar fixture should be gone after cleanup", cleaned)
    leftover = ids(cleaned.get("tracks")) - tracks_before
    if created_guitar and leftover:
        fail("probe tracks should be gone after cleanup", {"leftover": sorted(leftover)})

    print("PASS: Phase 27 production workflow e2e")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
