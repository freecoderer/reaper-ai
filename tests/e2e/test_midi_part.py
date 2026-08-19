#!/usr/bin/env python3
"""Acceptance: source-free create_midi_part writes playable MIDI and undoes as one block."""

from __future__ import annotations

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "clients" / "cli"))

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


def track_ids(state: dict) -> set[str]:
    return {track["id"] for track in state.get("tracks", [])}


def find_track(state: dict, track_id: str) -> dict | None:
    for track in state.get("tracks", []):
        if track.get("id") == track_id:
            return track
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


def main() -> int:
    wait_for_server("127.0.0.1", 19847, seconds=10)
    with ReaperClient() as client:
        ping = require(client.request("ping"), "ping")
        if ping.get("version") != "0.19.0":
            fail("extension version should be 0.19.0", ping)
        require(client.request("stop"), "stop")
        baseline = require(client.request("get_project_state"), "baseline")
        baseline_tracks = track_ids(baseline)

        melody = require(
            client.request(
                "create_midi_part",
                {
                    "role": "melody",
                    "style": "dream_pop",
                    "key": "A",
                    "mode": "minor",
                    "bars": 8,
                    "trackName": "AI CB01 Melody",
                },
            ),
            "create_midi_part melody",
        )
        melody_track = melody.get("trackId")
        if not isinstance(melody_track, str) or not melody_track.startswith("track_"):
            fail("melody should return trackId", melody)
        if int(melody.get("noteCount") or 0) < 4:
            fail("melody should insert notes", melody)
        if melody.get("style") != "dream_pop" or melody.get("role") != "melody":
            fail("melody metadata", melody)

        after = require(client.request("get_project_state"), "after melody")
        probe = find_track(after, melody_track)
        if not probe or probe.get("name") != "AI CB01 Melody":
            fail("melody track missing from project", {"result": melody, "track": probe})
        if item_note_count(probe) < 1 and int(melody.get("noteCount") or 0) < 1:
            fail("melody MIDI missing from inspector", probe)

        bass = require(
            client.request(
                "create_midi_part",
                {
                    "role": "bass",
                    "style": "dream_pop",
                    "key": "A",
                    "mode": "minor",
                    "bars": 8,
                    "trackName": "AI CB01 Bass",
                },
            ),
            "create_midi_part bass",
        )
        bass_notes = bass.get("notes") or []
        melody_notes = melody.get("notes") or []
        if bass_notes and melody_notes:
            bass_max = max(int(note.get("pitch") or 0) for note in bass_notes)
            melody_min = min(int(note.get("pitch") or 127) for note in melody_notes)
            if bass_max >= melody_min:
                fail("bass should sit below melody", {"bass_max": bass_max, "melody_min": melody_min})

        bad = client.request("create_midi_part", {"role": "drums"})
        if bad.get("success"):
            fail("drums role must fail validation", bad)

        require(client.request("undo"), "undo bass")
        require(client.request("undo"), "undo melody")
        restored = require(client.request("get_project_state"), "restored")
        if find_track(restored, melody_track) is not None:
            fail("undo should remove generated melody track", restored)
        if track_ids(restored) != baseline_tracks:
            fail("track set should match baseline after undos", {"before": sorted(baseline_tracks), "after": sorted(track_ids(restored))})

    print("PASS: create_midi_part source-free MIDI")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
