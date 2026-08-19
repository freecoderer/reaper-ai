#!/usr/bin/env python3
"""Acceptance test: Phase 7 natural-language conversation against a running REAPER."""

from __future__ import annotations

import json
import sys
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "clients" / "cli"))

from reaper_cmd import ReaperClient, wait_for_server  # noqa: E402

from agent.loop import AgentError, ConversationAgent  # noqa: E402
from agent.providers import MockLlmProvider  # noqa: E402

EXPECTED_PCS = (
    {2, 6, 9},
    {9, 1, 4},
    {11, 2, 6},
    {7, 11, 2},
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


def find_named(state: dict, name: str) -> dict | None:
    for track in state.get("tracks", []):
        if track.get("name") == name:
            return track
    return None


def main() -> int:
    wait_for_server("127.0.0.1", 19847, seconds=10)

    with ReaperClient() as client:
        ping = require(client.request("ping"), "ping")
        if ping.get("version") != "0.19.0":
            fail("extension version should be 0.19.0", ping)

        require(client.request("stop"), "stop")
        baseline = require(client.request("get_project_state"), "baseline")
        baseline_tracks = track_ids(baseline)
        baseline_tempo = float(baseline.get("tempo") or 120.0)

        agent = ConversationAgent(client, provider=MockLlmProvider())

        try:
            tempo_turn = agent.say("Set tempo to 92.")
        except AgentError as exc:
            fail(f"Set tempo to 92. failed: {exc}", getattr(exc, "payload", None))
        if tempo_turn["commands"][0]["type"] != "set_tempo":
            fail("tempo utterance should compile to set_tempo", tempo_turn)
        state = require(client.request("get_project_state"), "state after tempo")
        if not close(state.get("tempo", -1), 92.0, 0.05):
            fail("project tempo should be 92", state)

        try:
            piano_turn = agent.say("Create a piano track.")
        except AgentError as exc:
            fail(f"Create a piano track. failed: {exc}", getattr(exc, "payload", None))
        piano_id = piano_turn["results"][0].get("trackId")
        if not piano_id or piano_turn["results"][0].get("name") != "Piano":
            fail("piano track result", piano_turn)
        state = require(client.request("get_project_state"), "state after piano")
        piano = find_track(state, piano_id)
        if not piano or piano.get("name") != "Piano":
            fail("inspector missing Piano track", state)

        try:
            chords_turn = agent.say("Create an 8-bar D major chord progression.")
        except AgentError as exc:
            fail(f"progression failed: {exc}", getattr(exc, "payload", None))
        chord_result = chords_turn["results"][0]
        if chord_result.get("trackId") != piano_id:
            fail("progression should land on the piano track", chords_turn)
        if chord_result.get("progression") != ["I", "V", "vi", "IV"]:
            fail("default progression should be I V vi IV", chords_turn)
        notes = chord_result.get("notes") or []
        if len(notes) != 12:
            fail("expected 12 MIDI notes", chords_turn)

        state = require(client.request("get_project_state"), "state after progression")
        piano = find_track(state, piano_id)
        if not piano:
            fail("piano missing after progression", state)
        items = piano.get("items") or []
        if len(items) != 1 or items[0].get("type") != "midi":
            fail("piano should have one MIDI item", piano)
        inspected = items[0].get("notes") or []
        if len(inspected) != 12:
            fail("inspector should list 12 notes", items[0])
        grouped: dict[float, list[dict]] = defaultdict(list)
        for note in inspected:
            grouped[round(float(note.get("startQn", 0.0)), 3)].append(note)
        starts = sorted(grouped)
        if len(starts) != 4:
            fail("notes should form 4 harmonic attacks", inspected)
        for index, start_qn in enumerate(starts):
            pcs = {int(note["pitch"]) % 12 for note in grouped[start_qn]}
            if pcs != EXPECTED_PCS[index]:
                fail(f"chord {index} pitch classes mismatch", grouped[start_qn])

        volume_before = float(piano.get("volume", 1.0))
        try:
            quiet_turn = agent.say("Make it quieter.")
        except AgentError as exc:
            fail(f"Make it quieter. failed: {exc}", getattr(exc, "payload", None))
        quiet_result = quiet_turn["results"][0]
        if quiet_result.get("trackId") != piano_id:
            fail("quieter should target the piano track", quiet_turn)
        expected_volume = volume_before * 0.5
        if abs(float(quiet_result.get("volume", -1)) - expected_volume) > 0.01:
            fail("volume should be halved", quiet_turn)
        state = require(client.request("get_project_state"), "state after quieter")
        piano = find_track(state, piano_id)
        if not piano or abs(float(piano["volume"]) - expected_volume) > 0.01:
            fail("inspector volume after quieter", piano)

        try:
            undo_turn = agent.say("Undo that.")
        except AgentError as exc:
            fail(f"Undo that. failed: {exc}", getattr(exc, "payload", None))
        if not undo_turn["results"][0].get("undone"):
            fail("undo should report undone", undo_turn)
        if undo_turn["results"][0].get("label") != "AI: Set track volume":
            fail("undo should reverse the quieter change", undo_turn)

        state = require(client.request("get_project_state"), "state after nl undo")
        piano = find_track(state, piano_id)
        if not piano:
            fail("piano should still exist after undoing quieter", state)
        if abs(float(piano["volume"]) - volume_before) > 0.01:
            fail("volume should be restored after undo", piano)
        if not (piano.get("items") or []):
            fail("MIDI should remain after undoing quieter", piano)
        if not close(state.get("tempo", -1), 92.0, 0.05):
            fail("tempo should stay 92 after undoing quieter", state)

        require(client.request("undo"), "cleanup undo progression")
        require(client.request("undo"), "cleanup undo piano")
        require(client.request("undo"), "cleanup undo tempo")

        state = require(client.request("get_project_state"), "state after cleanup")
        if find_track(state, piano_id) or find_named(state, "Piano"):
            fail("piano should be gone after cleanup", state)
        if track_ids(state) != baseline_tracks:
            fail("track id set should match baseline after cleanup", state)
        if not close(state.get("tempo", -1), baseline_tempo, 0.05):
            fail("tempo should match baseline after cleanup", state)

    print("PASS: NL conversation set-tempo / piano / D-major progression / quieter / undo")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
