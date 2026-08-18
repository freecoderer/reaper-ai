#!/usr/bin/env python3
"""Acceptance test: section-scoped arrangement transforms (Phase 11)."""

from __future__ import annotations

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "clients" / "cli"))

from reaper_cmd import ReaperClient, wait_for_server  # noqa: E402

from agent.loop import AgentError, ConversationAgent  # noqa: E402

FIXTURE_TRACK_NAMES = {"AI Arrangement Piano", "AI Layer", "AI Transition"}


def delete_named_tracks(client: ReaperClient, names: set[str]) -> None:
    state = require(client.request("get_project_state"), "named-track cleanup")
    for track in state.get("tracks") or []:
        if str(track.get("name") or "") in names and isinstance(track.get("id"), str):
            client.request("delete_track", {"trackId": track["id"]})


def fail(message: str, payload: object | None = None) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    if payload is not None:
        print(json.dumps(payload, indent=2, ensure_ascii=False), file=sys.stderr)
    raise SystemExit(1)


def require(response: dict, label: str) -> dict:
    if not response.get("success"):
        fail(f"{label} failed", response)
    return response["result"]


def track_ids(state: dict) -> set[str]:
    return {track["id"] for track in state.get("tracks", [])}


def find_track(state: dict, track_id: str) -> dict | None:
    for track in state.get("tracks", []):
        if track.get("id") == track_id:
            return track
    return None


def find_named(state: dict, name: str) -> dict | None:
    for track in state.get("tracks", []):
        if track.get("name") == name:
            return track
    return None


def find_section(state: dict, section_id: str) -> dict | None:
    for section in state.get("sections") or []:
        if section.get("id") == section_id:
            return section
    return None


def all_notes(state: dict, track_id: str) -> list[dict]:
    track = find_track(state, track_id)
    if not track:
        return []
    notes: list[dict] = []
    for item in track.get("items") or []:
        notes.extend(item.get("notes") or [])
    return notes


def section_occurrence(state: dict, section_id: str, section_type: str) -> int | None:
    matched = [
        section
        for section in (state.get("sections") or [])
        if isinstance(section, dict) and section.get("type") == section_type
    ]
    matched.sort(key=lambda section: float(section.get("startSeconds") or 0.0))
    for index, section in enumerate(matched, start=1):
        if section.get("id") == section_id:
            return index
    return None


def notes_at_bar(notes: list[dict], bar: int) -> list[dict]:
    found = []
    for note in notes:
        start = note.get("start") or {}
        if int(start.get("bar") or 0) == bar:
            found.append(note)
    return found


def pitch_vel(notes: list[dict], pitch: int) -> int | None:
    for note in notes:
        if int(note.get("pitch") or -1) == pitch:
            return int(note.get("velocity") or 0)
    return None


def main() -> int:
    wait_for_server("127.0.0.1", 19847, seconds=10)

    with ReaperClient(timeout=25.0) as client:
        ping = require(client.request("ping"), "ping")
        if ping.get("version") != "0.18.0":
            fail("extension version should be 0.18.0", ping)

        require(client.request("stop"), "stop")
        delete_named_tracks(client, FIXTURE_TRACK_NAMES)
        stale = require(client.request("get_project_state"), "wipe inspect")
        for section in list(stale.get("sections") or []):
            sid = section.get("id")
            if isinstance(sid, str):
                client.request("delete_section", {"sectionId": sid})
        stale = require(client.request("get_project_state"), "wipe regions")
        for region in list(stale.get("regions") or []):
            rid = region.get("id")
            if isinstance(rid, str):
                client.request("delete_region", {"regionId": rid})
        baseline = require(client.request("get_project_state"), "baseline")
        baseline_tracks = track_ids(baseline)
        baseline_sections = {section["id"] for section in baseline.get("sections") or []}

        setup = require(
            client.request(
                "execute_transaction",
                {
                    "instruction": "Phase 11 arrangement fixture",
                    "commands": [
                        {"type": "create_track", "parameters": {"name": "AI Arrangement Piano"}},
                        {
                            "type": "create_midi_item",
                            "parameters": {
                                "trackId": "$0.trackId",
                                "start": {"bar": 1, "beat": 1, "tick": 0},
                                "lengthBars": 24,
                            },
                        },
                        {
                            "type": "insert_midi_note",
                            "parameters": {
                                "itemId": "$1.itemId",
                                "pitch": 60,
                                "velocity": 80,
                                "start": {"bar": 1, "beat": 1, "tick": 0},
                                "lengthBeats": 1,
                            },
                        },
                        {
                            "type": "insert_midi_note",
                            "parameters": {
                                "itemId": "$1.itemId",
                                "pitch": 62,
                                "velocity": 80,
                                "start": {"bar": 9, "beat": 1, "tick": 0},
                                "lengthBeats": 1,
                            },
                        },
                        {
                            "type": "insert_midi_note",
                            "parameters": {
                                "itemId": "$1.itemId",
                                "pitch": 64,
                                "velocity": 80,
                                "start": {"bar": 17, "beat": 1, "tick": 0},
                                "lengthBeats": 1,
                            },
                        },
                        {
                            "type": "create_section",
                            "parameters": {
                                "name": "Verse",
                                "type": "verse",
                                "start": {"bar": 1, "beat": 1},
                                "lengthBars": 8,
                            },
                        },
                        {
                            "type": "create_section",
                            "parameters": {
                                "name": "Chorus 1",
                                "type": "chorus",
                                "start": {"bar": 9, "beat": 1},
                                "lengthBars": 8,
                            },
                        },
                        {
                            "type": "create_section",
                            "parameters": {
                                "name": "Chorus 2",
                                "type": "chorus",
                                "start": {"bar": 17, "beat": 1},
                                "lengthBars": 8,
                            },
                        },
                    ],
                },
            ),
            "setup fixture",
        )
        piano_id = setup["results"][0]["result"]["trackId"]
        chorus2_id = setup["results"][7]["result"]["sectionId"]

        def snapshot_markers(state: dict) -> tuple[int | None, int | None, int | None]:
            notes = all_notes(state, piano_id)
            return (
                pitch_vel(notes_at_bar(notes, 1), 60),
                pitch_vel(notes_at_bar(notes, 9), 62),
                pitch_vel(notes_at_bar(notes, 17), 64),
            )

        before = require(client.request("get_project_state"), "state before energy")
        verse_v, chorus1_v, chorus2_v = snapshot_markers(before)
        if (verse_v, chorus1_v, chorus2_v) != (80, 80, 80):
            fail("fixture velocities should be 80", {"verse": verse_v, "c1": chorus1_v, "c2": chorus2_v})
        chorus2_occ = section_occurrence(before, chorus2_id, "chorus")
        if chorus2_occ is None:
            fail("fixture chorus 2 missing from inspector", before)

        energy = require(
            client.request(
                "transform_section",
                {
                    "transform": "increase_energy",
                    "sectionType": "chorus",
                    "occurrence": chorus2_occ,
                    "amount": 0.6,
                },
            ),
            "increase second chorus energy",
        )
        if energy.get("transform") != "increase_energy" or energy.get("sectionId") != chorus2_id:
            fail("increase_energy should target chorus 2", energy)
        if int(energy.get("notesUpdated") or 0) < 1:
            fail("increase_energy should update chorus 2 notes", energy)

        after = require(client.request("get_project_state"), "state after energy")
        verse_a, chorus1_a, chorus2_a = snapshot_markers(after)
        if verse_a != 80 or chorus1_a != 80:
            fail("increase_energy must not change verse or first chorus", {
                "verse": verse_a,
                "chorus1": chorus1_a,
                "chorus2": chorus2_a,
            })
        if chorus2_a is None or chorus2_a <= 80:
            fail("second chorus velocity should increase", {"chorus2": chorus2_a})
        chorus2_notes = notes_at_bar(all_notes(after, piano_id), 17)
        if pitch_vel(chorus2_notes, 76) is None:
            fail("second chorus should gain an octave double", chorus2_notes)

        undone = require(client.request("undo"), "undo energy")
        if undone.get("label") != "AI: Increase section energy":
            fail("undo should reverse the energy transform", undone)
        restored = require(client.request("get_project_state"), "state after energy undo")
        if snapshot_markers(restored) != (80, 80, 80):
            fail("undo should restore original velocities", snapshot_markers(restored))
        if pitch_vel(notes_at_bar(all_notes(restored, piano_id), 17), 76) is not None:
            fail("undo should remove the extra octave", all_notes(restored, piano_id))

        agent = ConversationAgent(client)
        ordinals = {1: "first", 2: "second", 3: "third", 4: "fourth"}
        chorus_count = sum(
            1 for section in (before.get("sections") or []) if section.get("type") == "chorus"
        )
        if chorus2_occ in ordinals:
            bigger_utterance = f"Make the {ordinals[chorus2_occ]} chorus bigger."
        elif chorus2_occ == chorus_count:
            bigger_utterance = "Make the last chorus bigger."
        else:
            fail("cannot phrase NL for fixture chorus 2", {"occurrence": chorus2_occ, "count": chorus_count})
        try:
            nl = agent.say(bigger_utterance)
        except AgentError as exc:
            fail(f"NL bigger failed: {exc}", getattr(exc, "payload", None))
        if nl["commands"][0]["type"] != "transform_section":
            fail("NL should compile to transform_section", nl)
        if nl["commands"][0]["parameters"].get("transform") != "increase_energy":
            fail("NL should request increase_energy", nl)
        nl_state = require(client.request("get_project_state"), "state after NL")
        verse_n, chorus1_n, chorus2_n = snapshot_markers(nl_state)
        if verse_n != 80 or chorus1_n != 80 or chorus2_n is None or chorus2_n <= 80:
            fail("NL bigger must only raise the second chorus", {
                "verse": verse_n,
                "chorus1": chorus1_n,
                "chorus2": chorus2_n,
            })
        require(client.request("undo"), "undo NL bigger")

        layer = require(
            client.request(
                "transform_section",
                {
                    "transform": "add_layer",
                    "sectionType": "chorus",
                    "occurrence": chorus2_occ,
                    "layerRole": "double",
                },
            ),
            "add_layer",
        )
        layer_track_id = layer.get("layerTrackId") or layer.get("trackId")
        if not layer_track_id:
            fail("add_layer should create a layer track", layer)
        layered = require(client.request("get_project_state"), "state after layer")
        if snapshot_markers(layered)[:2] != (80, 80):
            fail("add_layer must not change verse/chorus 1 velocities", snapshot_markers(layered))
        layer_track = find_track(layered, layer_track_id)
        if not layer_track or layer_track.get("name") != "AI Layer":
            fail("AI Layer track missing", layered)
        layer_notes = all_notes(layered, layer_track_id)
        if not layer_notes:
            fail("layer should contain MIDI", layer_track)
        chorus2 = find_section(layered, chorus2_id)
        if not chorus2:
            fail("chorus 2 missing after add_layer", layered)
        start = float(chorus2["startSeconds"])
        end = float(chorus2["endSeconds"])
        for note in layer_notes:
            t = float(note.get("startSeconds") or -1)
            if t < start - 0.05 or t >= end:
                fail("layer notes must stay inside chorus 2", note)

        removed = require(
            client.request(
                "transform_section",
                {"transform": "remove_layer", "sectionType": "chorus", "occurrence": chorus2_occ},
            ),
            "remove_layer",
        )
        if int(removed.get("notesDeleted") or 0) < 1 and not removed.get("affectedIds"):
            fail("remove_layer should report a change", removed)
        after_remove = require(client.request("get_project_state"), "state after remove_layer")
        if find_named(after_remove, "AI Layer"):
            fail("AI Layer should be gone after remove_layer", after_remove)
        require(client.request("undo"), "undo remove_layer")
        require(client.request("undo"), "undo add_layer")

        duplicated = require(
            client.request(
                "transform_section",
                {"transform": "duplicate_with_variation", "sectionType": "chorus", "occurrence": chorus2_occ},
            ),
            "duplicate chorus 2",
        )
        copied_id = duplicated.get("copiedSectionId")
        if not copied_id:
            fail("duplicate should return copiedSectionId", duplicated)
        dup_state = require(client.request("get_project_state"), "state after duplicate")
        copied = find_section(dup_state, copied_id)
        if not copied:
            fail("copied section missing from inspector", dup_state)
        original = find_section(dup_state, chorus2_id)
        if not original:
            fail("chorus 2 missing after duplicate", dup_state)
        if abs(float(copied["startSeconds"]) - float(original["endSeconds"])) > 0.05:
            fail("copied section should start at the end of chorus 2", copied)
        if snapshot_markers(dup_state) != (80, 80, 80):
            fail("duplicate must not change the original section notes", snapshot_markers(dup_state))
        if int(duplicated.get("notesInserted") or 0) < 1:
            fail("duplicate should insert notes in the copy", duplicated)
        require(client.request("undo"), "undo duplicate")

        transition = require(
            client.request(
                "transform_section",
                {"transform": "add_transition", "sectionType": "chorus", "occurrence": chorus2_occ, "bars": 1},
            ),
            "add_transition",
        )
        trans_track = transition.get("trackId")
        if not trans_track:
            fail("add_transition should create a track", transition)
        trans_state = require(client.request("get_project_state"), "state after transition")
        if snapshot_markers(trans_state) != (80, 80, 80):
            fail("transition must not rewrite section notes", snapshot_markers(trans_state))
        trans_notes = all_notes(trans_state, trans_track)
        if not trans_notes:
            fail("transition track should have MIDI", trans_state)
        chorus2 = find_section(trans_state, chorus2_id)
        trans_end = float(chorus2["startSeconds"])
        bars = float(chorus2.get("lengthBars") or 8.0) or 8.0
        bar_length = (float(chorus2["endSeconds"]) - trans_end) / bars
        for note in trans_notes:
            t = float(note.get("startSeconds") or -1)
            if t < trans_end - bar_length - 0.05 or t >= trans_end:
                fail("transition notes should occupy the bar before chorus 2", note)
        require(client.request("undo"), "undo transition")

        quieter = require(
            client.request(
                "transform_section",
                {
                    "transform": "decrease_energy",
                    "sectionType": "chorus",
                    "occurrence": chorus2_occ,
                    "amount": 0.6,
                },
            ),
            "decrease_energy",
        )
        if int(quieter.get("notesUpdated") or 0) < 1:
            fail("decrease_energy should update chorus 2", quieter)
        down = require(client.request("get_project_state"), "state after decrease")
        verse_d, chorus1_d, chorus2_d = snapshot_markers(down)
        if verse_d != 80 or chorus1_d != 80:
            fail("decrease_energy must not change other sections", snapshot_markers(down))
        if chorus2_d is None or chorus2_d >= 80:
            fail("second chorus velocity should drop", {"chorus2": chorus2_d})
        require(client.request("undo"), "undo decrease")

        missing = client.request(
            "transform_section",
            {"transform": "increase_energy", "sectionType": "chorus", "occurrence": 32},
        )
        if missing.get("success") or missing.get("error", {}).get("code") != "SECTION_NOT_FOUND":
            fail("missing occurrence should be SECTION_NOT_FOUND", missing)

        require(client.request("undo"), "cleanup setup")
        final = require(client.request("get_project_state"), "final")
        if track_ids(final) != baseline_tracks:
            fail("track id set should match baseline after cleanup", final)
        final_sections = {section["id"] for section in final.get("sections") or []}
        if final_sections != baseline_sections:
            fail("sections should match baseline after cleanup", final)
        if find_named(final, "AI Arrangement Piano") or find_named(final, "AI Layer"):
            fail("fixture tracks should be gone", final)

    print("PASS: arrangement engine section-scoped energy / layer / duplicate / transition / NL")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
