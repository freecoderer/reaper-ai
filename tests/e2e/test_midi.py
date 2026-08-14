#!/usr/bin/env python3
"""Acceptance test: 4-bar MIDI item, insert a D major chord, inspect positions, undo."""

from __future__ import annotations

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "clients" / "cli"))

from reaper_cmd import ReaperClient, wait_for_server  # noqa: E402

D_MAJOR = (62, 66, 69)  # D4, F#4, A4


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


def notes_by_pitch(notes: list[dict]) -> dict[int, dict]:
    found: dict[int, dict] = {}
    for note in notes:
        found[int(note["pitch"])] = note
    return found


def assert_position(note: dict, bar: int, beat: int, length_qn: float, label: str) -> None:
    start = note.get("start") or {}
    if int(start.get("bar", -1)) != bar or int(start.get("beat", -1)) != beat:
        fail(f"{label} start should be bar {bar} beat {beat}", note)
    if int(start.get("tick", -1)) not in (0, 1):
        fail(f"{label} start.tick should be ~0", note)
    if not close(note.get("startQn", -1), (bar - 1) * 4 + (beat - 1), 0.05):
        fail(f"{label} startQn mismatch", note)
    if not close(note.get("lengthQn", -1), length_qn, 0.05):
        fail(f"{label} lengthQn should be {length_qn}", note)


def main() -> int:
    wait_for_server("127.0.0.1", 19847, seconds=10)

    with ReaperClient() as client:
        require(client.request("stop"), "stop")
        state = require(client.request("get_project_state"), "baseline state")
        tempo = float(state.get("tempo") or 120.0)
        numerator = int((state.get("timeSignature") or {}).get("numerator") or 4)
        expected_item_length = 4.0 * numerator * (60.0 / tempo)
        expected_chord_length = 4.0 * (60.0 / tempo)

        created_track = require(client.request("create_track", {"name": "AI MIDI Track"}), "create_track")
        track_id = created_track.get("trackId")
        if not track_id:
            fail("create_track did not return trackId", created_track)

        item = require(
            client.request(
                "create_midi_item",
                {
                    "trackId": track_id,
                    "start": {"bar": 1, "beat": 1, "tick": 0},
                    "lengthBars": 4,
                },
            ),
            "create_midi_item 4 bars",
        )
        item_id = item.get("itemId")
        if not item_id or not str(item_id).startswith("item_"):
            fail("create_midi_item did not return itemId", item)
        if item.get("type") != "midi":
            fail("created item type should be midi", item)
        if not close(item.get("lengthSeconds", -1), expected_item_length, 0.08):
            fail(f"4-bar item length should be ~{expected_item_length}s", item)

        missing_item = client.request(
            "insert_midi_note",
            {
                "itemId": "item_does_not_exist",
                "pitch": 60,
                "start": {"bar": 1, "beat": 1},
                "lengthBeats": 1,
            },
        )
        if missing_item.get("success") or missing_item.get("error", {}).get("code") != "ITEM_NOT_FOUND":
            fail("expected ITEM_NOT_FOUND", missing_item)

        inserted = []
        for pitch in D_MAJOR:
            note = require(
                client.request(
                    "insert_midi_note",
                    {
                        "itemId": item_id,
                        "pitch": pitch,
                        "velocity": 96,
                        "channel": 0,
                        "start": {"bar": 1, "beat": 1, "tick": 0},
                        "lengthBeats": 4,
                    },
                ),
                f"insert pitch {pitch}",
            )
            if note.get("pitch") != pitch:
                fail("inserted pitch mismatch", note)
            assert_position(note, 1, 1, 4.0, f"inserted {pitch}")
            if not close(note.get("startSeconds", -1), 0.0, 0.05):
                fail("chord should start at 0s", note)
            if not close(note.get("lengthSeconds", -1), expected_chord_length, 0.08):
                fail("chord length should be 4 beats", note)
            inserted.append(note)

        listed = require(client.request("get_midi_notes", {"itemId": item_id}), "get_midi_notes")
        notes = listed.get("notes") or []
        if len(notes) != 3:
            fail("expected 3 chord notes", listed)
        by_pitch = notes_by_pitch(notes)
        for pitch in D_MAJOR:
            if pitch not in by_pitch:
                fail(f"missing pitch {pitch}", listed)
            assert_position(by_pitch[pitch], 1, 1, 4.0, f"listed {pitch}")

        state = require(client.request("get_project_state"), "inspector after chord")
        track = find_track(state, track_id)
        if not track:
            fail("inspector missing MIDI track", state)
        found_item = find_item(track, item_id)
        if not found_item:
            fail("inspector missing MIDI item", track)
        inspector_notes = found_item.get("notes") or []
        if len(inspector_notes) != 3:
            fail("inspector should include chord notes", found_item)
        inspector_by_pitch = notes_by_pitch(inspector_notes)
        assert_position(inspector_by_pitch[62], 1, 1, 4.0, "inspector D4")

        fs_id = by_pitch[66]["noteId"]
        moved = require(
            client.request(
                "move_midi_note",
                {"itemId": item_id, "noteId": fs_id, "start": {"bar": 2, "beat": 1}},
            ),
            "move F# to bar 2",
        )
        assert_position(moved, 2, 1, 4.0, "moved F#")
        if not close(moved.get("startSeconds", -1), expected_chord_length, 0.08):
            fail("bar 2 should start 4 beats later", moved)

        a_id = by_pitch[69]["noteId"]
        updated = require(
            client.request(
                "set_midi_velocity",
                {"itemId": item_id, "noteId": a_id, "velocity": 64},
            ),
            "set A velocity",
        )
        if int(updated.get("velocity", -1)) != 64:
            fail("velocity should be 64", updated)
        assert_position(updated, 1, 1, 4.0, "velocity-changed A")

        d_id = by_pitch[62]["noteId"]
        deleted = require(
            client.request("delete_midi_note", {"itemId": item_id, "noteId": d_id}),
            "delete D",
        )
        if not deleted.get("deleted"):
            fail("delete_midi_note did not report deleted", deleted)

        after_delete = require(client.request("get_midi_notes", {"itemId": item_id}), "notes after delete")
        if 62 in notes_by_pitch(after_delete.get("notes") or []):
            fail("D4 should be gone after delete", after_delete)

        missing_note = client.request(
            "delete_midi_note",
            {"itemId": item_id, "noteId": "note_0_1_0"},
        )
        if missing_note.get("success") or missing_note.get("error", {}).get("code") != "NOTE_NOT_FOUND":
            fail("expected NOTE_NOT_FOUND", missing_note)

        undone = require(client.request("undo"), "undo delete note")
        restored = require(client.request("get_midi_notes", {"itemId": item_id}), "notes after undo")
        restored_by_pitch = notes_by_pitch(restored.get("notes") or [])
        if 62 not in restored_by_pitch:
            fail(f"undo should restore D4 (undo={undone})", restored)
        assert_position(restored_by_pitch[62], 1, 1, 4.0, "restored D4")

        require(client.request("delete_track", {"trackId": track_id}), "cleanup delete track")

    print("PASS: 4-bar MIDI item + D major chord + inspect/move/velocity/undo")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
