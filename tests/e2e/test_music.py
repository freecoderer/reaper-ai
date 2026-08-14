#!/usr/bin/env python3
"""Acceptance test: 8-bar D major I–V–vi–IV progression as playable MIDI."""

from __future__ import annotations

import json
import sys
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "clients" / "cli"))

from reaper_cmd import ReaperClient, wait_for_server  # noqa: E402

EXPECTED_PCS = (
    {2, 6, 9},  # I  D F# A
    {9, 1, 4},  # V  A C# E
    {11, 2, 6},  # vi B D F#
    {7, 11, 2},  # IV G B D
)


def fail(message: str, payload: object | None = None) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    if payload is not None:
        print(json.dumps(payload, indent=2, ensure_ascii=False), file=sys.stderr)
    raise SystemExit(1)


def require(response: dict, label: str) -> dict:
    if not response.get("success"):
        fail(f"{label} failed", response)
    return response["result"]


def close(actual: float, expected: float, tol: float = 0.05) -> bool:
    return abs(float(actual) - expected) <= tol


def track_ids(state: dict) -> set[str]:
    return {track["id"] for track in state.get("tracks", [])}


def find_track(state: dict, track_id: str) -> dict | None:
    for track in state.get("tracks", []):
        if track.get("id") == track_id:
            return track
    return None


def find_item(track: dict, item_id: str) -> dict | None:
    for item in track.get("items") or []:
        if item.get("id") == item_id:
            return item
    return None


def main() -> int:
    wait_for_server("127.0.0.1", 19847, seconds=10)

    with ReaperClient() as client:
        require(client.request("stop"), "stop")
        baseline = require(client.request("get_project_state"), "baseline")
        baseline_tracks = track_ids(baseline)
        tempo = float(baseline.get("tempo") or 120.0)
        ts = baseline.get("timeSignature") or {}
        numerator = int(ts.get("numerator") or 4)
        denominator = int(ts.get("denominator") or 4)
        qn_per_bar = numerator * (4.0 / denominator)
        expected_item_length = 8.0 * qn_per_bar * (60.0 / tempo)
        expected_chord_qn = 2.0 * qn_per_bar

        created = require(
            client.request(
                "create_chord_progression",
                {
                    "key": "D",
                    "mode": "major",
                    "progression": ["I", "V", "vi", "IV"],
                    "bars": 8,
                    "octave": 4,
                    "voicing": "close",
                    "trackName": "AI D Major Piano",
                    "start": {"bar": 1, "beat": 1, "tick": 0},
                },
            ),
            "create_chord_progression",
        )

        track_id = created.get("trackId")
        item_id = created.get("itemId")
        if not track_id or not str(track_id).startswith("track_"):
            fail("missing trackId", created)
        if not item_id or not str(item_id).startswith("item_"):
            fail("missing itemId", created)
        if created.get("key") != "D" or created.get("mode") != "major":
            fail("key/mode should be D major", created)
        if created.get("progression") != ["I", "V", "vi", "IV"]:
            fail("progression should be I V vi IV", created)
        if not close(created.get("bars", -1), 8.0):
            fail("bars should be 8", created)

        chords = created.get("chords") or []
        if len(chords) != 4:
            fail("expected 4 chords", created)
        notes = created.get("notes") or []
        if len(notes) != 12:
            fail("expected 12 MIDI notes (4 triads)", created)

        for index, (chord, expected_pcs) in enumerate(zip(chords, EXPECTED_PCS)):
            expected_bar = 1 + index * 2
            if int(chord.get("startBar", -1)) != expected_bar:
                fail(f"chord {index} startBar should be {expected_bar}", chord)
            if not close(chord.get("lengthBars", -1), 2.0):
                fail(f"chord {index} should last 2 bars", chord)
            pitches = [int(p) for p in chord.get("pitches") or []]
            pcs = {p % 12 for p in pitches}
            if pcs != expected_pcs:
                fail(f"chord {index} pitch classes mismatch", chord)
            if not close(chord.get("lengthQn", -1), expected_chord_qn):
                fail(f"chord {index} lengthQn should be {expected_chord_qn}", chord)

        state = require(client.request("get_project_state"), "state after progression")
        track = find_track(state, track_id)
        if not track or track.get("name") != "AI D Major Piano":
            fail("inspector missing D major piano track", state)
        item = find_item(track, item_id)
        if not item or item.get("type") != "midi":
            fail("inspector missing MIDI item", track)
        if not close(item.get("lengthSeconds", -1), expected_item_length, 0.15):
            fail("MIDI item should span 8 bars", item)

        inspected_notes = item.get("notes") or []
        if len(inspected_notes) != 12:
            fail("inspector should list 12 notes", item)

        grouped: dict[float, list[dict]] = defaultdict(list)
        for note in inspected_notes:
            grouped[round(float(note.get("startQn", 0.0)), 3)].append(note)
        starts = sorted(grouped)
        if len(starts) != 4:
            fail("notes should form 4 harmonic attacks", inspected_notes)
        for index, start_qn in enumerate(starts):
            group = grouped[start_qn]
            if len(group) != 3:
                fail(f"chord {index} should have 3 notes", group)
            pcs = {int(note["pitch"]) % 12 for note in group}
            if pcs != EXPECTED_PCS[index]:
                fail(f"inspected chord {index} pitch classes mismatch", group)
            if not close(group[0].get("lengthQn", -1), expected_chord_qn):
                fail(f"inspected chord {index} duration mismatch", group)

        listed = require(client.request("get_midi_notes", {"itemId": item_id}), "get_midi_notes")
        if len(listed.get("notes") or []) != 12:
            fail("get_midi_notes should return 12 notes", listed)

        history = require(client.request("get_history"), "get_history")
        latest = (history.get("transactions") or [{}])[-1]
        if latest.get("status") != "committed" or latest.get("undoLabel") != "AI: Create chord progression":
            fail("history should record the progression transaction", history)

        undone = require(client.request("undo"), "undo progression")
        if undone.get("label") != "AI: Create chord progression":
            fail("one undo should reverse the whole progression", undone)
        state = require(client.request("get_project_state"), "state after undo")
        if find_track(state, track_id):
            fail("track should be gone after one undo", state)
        if track_ids(state) != baseline_tracks:
            fail("track id set should match baseline after undo", state)

        require(client.request("redo"), "redo progression")
        state = require(client.request("get_project_state"), "state after redo")
        if not find_track(state, track_id):
            fail("redo should restore the piano track", state)

        require(client.request("undo"), "cleanup undo")

        bad = client.request(
            "create_chord_progression",
            {"key": "D", "progression": ["I", "not-a-chord"], "bars": 8},
        )
        if bad.get("success") or bad.get("error", {}).get("code") != "VALIDATION_ERROR":
            fail("invalid roman should be VALIDATION_ERROR", bad)

    print("PASS: 8-bar D major I-V-vi-IV MIDI progression")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
