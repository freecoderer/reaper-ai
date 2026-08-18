#!/usr/bin/env python3
"""Acceptance test: source-fit drums + pitch-aware bass (Phase 10)."""

from __future__ import annotations

import json
import sys
import tempfile
import wave
from array import array
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "clients" / "cli"))

from reaper_cmd import ReaperClient, wait_for_server  # noqa: E402

from agent.loop import AgentError, ConversationAgent  # noqa: E402
from agent.providers import MockLlmProvider  # noqa: E402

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
    return response["result"]


def close(actual: float, expected: float, tol: float) -> bool:
    return abs(float(actual) - expected) <= tol


def track_ids(state: dict) -> set[str]:
    return {track["id"] for track in state.get("tracks", [])}


def find_track(state: dict, track_id: str) -> dict | None:
    for track in state.get("tracks", []):
        if track.get("id") == track_id:
            return track
    return None


def write_click_wav(path: Path, bpm: float = 120.0, beats: int = 8, sample_rate: int = 22050) -> None:
    beat_dur = 60.0 / bpm
    n = int(round(beats * beat_dur * sample_rate))
    samples = array("h", [0] * n)
    click_len = max(32, sample_rate // 400)
    for beat in range(beats):
        start = int(round(beat * beat_dur * sample_rate))
        for i in range(click_len):
            if start + i >= n:
                break
            env = 1.0 - i / click_len
            samples[start + i] = int(32767 * env)
    with wave.open(str(path), "w") as wav:
        wav.setnchannels(1)
        wav.setsampwidth(2)
        wav.setframerate(sample_rate)
        wav.writeframes(samples.tobytes())


def insert_bar1_stabs(client: ReaperClient, item_id: str) -> None:
    for beat, pitch, velocity in ((1, 36, 110), (2, 60, 90), (3, 40, 100), (4, 62, 80)):
        require(
            client.request(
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


def assert_drums_fit(client: ReaperClient, source_item: dict, acc: dict, onsets: list[dict]) -> str:
    parts = acc.get("parts") or []
    if len(parts) != 1 or parts[0].get("role") != "drums":
        fail("expected one drums part", acc)
    drums_track_id = parts[0]["trackId"]
    drums_item_id = parts[0]["itemId"]
    if acc.get("sourceItemId") != source_item["itemId"]:
        fail("accompaniment sourceItemId should match the selected item", acc)
    if acc.get("sourceKind") not in {"midi", "audio"}:
        fail("sourceKind missing", acc)
    if not close(float(acc.get("startSeconds", -1)), float(source_item.get("startSeconds", 0)), 0.05):
        fail("drum item should start with the source", acc)
    if not close(float(acc.get("lengthSeconds", -1)), float(source_item.get("lengthSeconds", 0)), 0.08):
        fail("drum item should cover the source length", acc)

    listed = require(client.request("get_midi_notes", {"itemId": drums_item_id}), "get drum notes")
    notes = listed.get("notes") or []
    if len(notes) < 8:
        fail("expected a playable drum pattern", listed)
    pitches = {int(note["pitch"]) for note in notes}
    if GM_KICK not in pitches or GM_SNARE not in pitches or GM_HAT not in pitches:
        fail("drums should include kick, snare, and hats", {"pitches": sorted(pitches)})

    for index, onset in enumerate(onsets[:4]):
        onset_t = float(onset.get("seconds", -99))
        nearest = min(abs(float(note["startSeconds"]) - onset_t) for note in notes)
        if nearest > 0.08:
            fail(f"drum MIDI should align to source onset {index}", {"onset": onset_t, "nearest": nearest})

    state = require(client.request("get_project_state"), "state after accompaniment")
    drums = find_track(state, drums_track_id)
    if not drums or drums.get("name") != "Drums":
        fail("inspector should show a Drums track", state)
    items = drums.get("items") or []
    if len(items) != 1 or items[0].get("type") != "midi":
        fail("Drums track should have one MIDI item", drums)
    return drums_track_id


def insert_c_g_chords(client: ReaperClient, item_id: str, beats_per_chord: int) -> None:
    for pitch in (48, 52, 55):
        require(
            client.request(
                "insert_midi_note",
                {
                    "itemId": item_id,
                    "pitch": pitch,
                    "velocity": 96,
                    "start": {"bar": 1, "beat": 1, "tick": 0},
                    "lengthBeats": beats_per_chord,
                },
            ),
            f"insert C chord tone {pitch}",
        )
    for pitch in (55, 59, 62):
        require(
            client.request(
                "insert_midi_note",
                {
                    "itemId": item_id,
                    "pitch": pitch,
                    "velocity": 96,
                    "start": {"bar": 3, "beat": 1, "tick": 0},
                    "lengthBeats": beats_per_chord,
                },
            ),
            f"insert G chord tone {pitch}",
        )


def part_by_role(acc: dict, role: str) -> dict | None:
    for part in acc.get("parts") or []:
        if part.get("role") == role:
            return part
    return None


def assert_bass_follows(client: ReaperClient, source_item: dict, acc: dict, g_start: float) -> str:
    bass_part = part_by_role(acc, "bass")
    if not bass_part:
        fail("expected a bass part", acc)
    if acc.get("sourceItemId") != source_item["itemId"]:
        fail("bass sourceItemId should match the selected item", acc)
    listed = require(client.request("get_midi_notes", {"itemId": bass_part["itemId"]}), "get bass notes")
    notes = listed.get("notes") or []
    if len(notes) < 2:
        fail("expected a playable bassline", listed)
    start = float(source_item.get("startSeconds") or 0.0)
    has_c = False
    has_g = False
    for note in notes:
        pitch = int(note["pitch"])
        channel = int(note.get("channel") or 0)
        if channel == 9:
            fail("bass should not use the GM drum channel", note)
        if pitch < 28 or pitch > 60:
            fail("bass pitch should stay in bass register", note)
        t = float(note["startSeconds"])
        if pitch % 12 == 0 and abs(t - start) <= 0.25:
            has_c = True
        if pitch % 12 == 7 and abs(t - g_start) <= 0.3:
            has_g = True
    if not has_c:
        fail("bass should follow the C chord root", listed)
    if not has_g:
        fail("bass should follow the G chord root", listed)
    state = require(client.request("get_project_state"), "state after bass")
    bass_track = find_track(state, bass_part["trackId"])
    if not bass_track or bass_track.get("name") != "Bass":
        fail("inspector should show a Bass track", state)
    return bass_part["trackId"]


def main() -> int:
    wait_for_server("127.0.0.1", 19847, seconds=10)

    with ReaperClient(timeout=25.0) as client:
        ping = require(client.request("ping"), "ping")
        if ping.get("version") != "0.18.0":
            fail("extension version should be 0.18.0", ping)

        require(client.request("stop"), "stop")
        baseline = require(client.request("get_project_state"), "baseline")
        baseline_tracks = track_ids(baseline)
        tempo = float(baseline.get("tempo") or 120.0)
        numerator = int((baseline.get("timeSignature") or {}).get("numerator") or 4)
        bar_seconds = (60.0 / tempo) * numerator
        beats_per_chord = 2 * numerator

        keys = client.request("create_accompaniment", {"roles": ["keys"]})
        if keys.get("success") or keys.get("error", {}).get("code") != "VALIDATION_ERROR":
            fail("keys role should still be rejected", keys)

        empty = require(client.request("create_track", {"name": "AI Acc Empty"}), "empty track")
        missing = client.request("create_accompaniment", {"roles": ["drums"], "trackId": empty["trackId"]})
        if missing.get("success") or missing.get("error", {}).get("code") != "NO_SOURCE":
            fail("empty track accompaniment should be NO_SOURCE", missing)

        created = require(client.request("create_track", {"name": "AI Acc MIDI"}), "create midi track")
        source_track_id = created["trackId"]
        source_item = require(
            client.request(
                "create_midi_item",
                {"trackId": source_track_id, "start": {"bar": 1, "beat": 1, "tick": 0}, "lengthBars": 4},
            ),
            "create_midi_item",
        )
        insert_bar1_stabs(client, source_item["itemId"])
        analyzed = require(client.request("analyze_source", {"itemId": source_item["itemId"]}), "analyze midi")
        onsets = analyzed.get("onsets") or []
        if len(onsets) != 4:
            fail("expected 4 MIDI onsets", analyzed)

        acc = require(
            client.request(
                "create_accompaniment",
                {"roles": ["drums"], "itemId": source_item["itemId"]},
            ),
            "create_accompaniment midi",
        )
        drums_track_id = assert_drums_fit(client, source_item, acc, onsets)
        if acc.get("sourceKind") != "midi":
            fail("MIDI source should not be bounced to audio", acc)

        undone = require(client.request("undo"), "undo accompaniment")
        if undone.get("label") != "AI: Create accompaniment":
            fail("one undo should reverse the whole accompaniment transaction", undone)
        state = require(client.request("get_project_state"), "state after accompaniment undo")
        if find_track(state, drums_track_id):
            fail("Drums track should be gone after undo", state)
        if not find_track(state, source_track_id):
            fail("source track should remain after undoing drums", state)

        require(client.request("select_item", {"itemId": source_item["itemId"]}), "select source")
        selected = require(client.request("create_accompaniment", {"roles": ["drums"]}), "accompany selected")
        if selected.get("sourceItemId") != source_item["itemId"]:
            fail("create_accompaniment without ids should use the selected item", selected)
        require(client.request("undo"), "undo selected accompaniment")

        agent = ConversationAgent(client, provider=MockLlmProvider())
        require(client.request("select_item", {"itemId": source_item["itemId"]}), "select for NL")
        try:
            nl = agent.say("Make drums that fit this.")
        except AgentError as exc:
            fail(f"NL drums failed: {exc}", getattr(exc, "payload", None))
        if nl["commands"][0]["type"] != "create_accompaniment":
            fail("NL should compile to create_accompaniment", nl)
        if nl["commands"][0]["parameters"].get("roles") != ["drums"]:
            fail("NL roles should be drums", nl)
        nl_result = nl["results"][0]
        nl_drums = assert_drums_fit(client, source_item, nl_result, onsets)
        require(client.request("undo"), "undo NL drums")
        state = require(client.request("get_project_state"), "state after NL undo")
        if find_track(state, nl_drums):
            fail("NL drums should undo as one transaction", state)

        wav_path = Path(tempfile.gettempdir()) / "reaper_ai_acc_click_120.wav"
        write_click_wav(wav_path, bpm=120.0, beats=8)
        audio_track = require(client.request("create_track", {"name": "AI Acc Audio"}), "audio track")
        audio_item = require(
            client.request(
                "create_audio_item",
                {"trackId": audio_track["trackId"], "path": str(wav_path), "startSeconds": 0.0},
            ),
            "create_audio_item",
        )
        audio = require(client.request("analyze_source", {"itemId": audio_item["itemId"]}), "analyze audio")
        audio_onsets = audio.get("onsets") or []
        if len(audio_onsets) < 4:
            fail("audio click track should have onsets", audio)
        audio_acc = require(
            client.request(
                "create_accompaniment",
                {"roles": ["drums"], "itemId": audio_item["itemId"]},
            ),
            "create_accompaniment audio",
        )
        if audio_acc.get("sourceKind") != "audio":
            fail("audio accompaniment sourceKind", audio_acc)
        audio_drums = assert_drums_fit(client, audio_item, audio_acc, audio_onsets)
        require(client.request("undo"), "undo audio drums")
        if find_track(require(client.request("get_project_state"), "after audio drums undo"), audio_drums):
            fail("audio drums should undo", audio_acc)

        audio_bass = require(
            client.request("create_accompaniment", {"roles": ["bass"], "itemId": audio_item["itemId"]}),
            "create_accompaniment audio bass",
        )
        audio_bass_part = part_by_role(audio_bass, "bass")
        if not audio_bass_part or int(audio_bass_part.get("noteCount") or 0) < 1:
            fail("audio bass should still insert playable MIDI", audio_bass)
        require(client.request("undo"), "undo audio bass")

        harmony_track = require(client.request("create_track", {"name": "AI Acc Harmony"}), "harmony track")
        harmony_item = require(
            client.request(
                "create_midi_item",
                {"trackId": harmony_track["trackId"], "start": {"bar": 1, "beat": 1, "tick": 0}, "lengthBars": 4},
            ),
            "harmony midi item",
        )
        insert_c_g_chords(client, harmony_item["itemId"], beats_per_chord)
        analyzed_h = require(client.request("analyze_source", {"itemId": harmony_item["itemId"]}), "analyze harmony")
        harmony = analyzed_h.get("harmony") or {}
        key = harmony.get("key") or {}
        if int(key.get("pitchClass", -1)) not in {0, 7}:
            fail("MIDI C-G source should imply C or G harmony", analyzed_h)
        chords = harmony.get("chords") or []
        if len(chords) < 2:
            fail("MIDI C-G source should yield at least two chord events", analyzed_h)
        g_start = float(harmony_item.get("startSeconds") or 0.0) + 2.0 * bar_seconds

        bass_acc = require(
            client.request("create_accompaniment", {"roles": ["bass"], "itemId": harmony_item["itemId"]}),
            "create_accompaniment bass",
        )
        if bass_acc.get("roles") != ["bass"]:
            fail("roles should be bass", bass_acc)
        bass_track_id = assert_bass_follows(client, harmony_item, bass_acc, g_start)
        undone_bass = require(client.request("undo"), "undo bass")
        if undone_bass.get("label") != "AI: Create accompaniment":
            fail("bass undo should reverse the accompaniment transaction", undone_bass)
        if find_track(require(client.request("get_project_state"), "after bass undo"), bass_track_id):
            fail("Bass track should be gone after undo", bass_acc)

        both = require(
            client.request(
                "create_accompaniment",
                {"roles": ["drums", "bass"], "itemId": harmony_item["itemId"]},
            ),
            "create_accompaniment drums+bass",
        )
        if [part.get("role") for part in both.get("parts") or []] != ["drums", "bass"]:
            fail("expected drums then bass parts", both)
        drums_id = part_by_role(both, "drums")["trackId"]
        bass_id = assert_bass_follows(client, harmony_item, both, g_start)
        require(client.request("undo"), "undo drums+bass")
        state = require(client.request("get_project_state"), "after drums+bass undo")
        if find_track(state, drums_id) or find_track(state, bass_id):
            fail("one undo should remove both generated parts", both)
        if not find_track(state, harmony_track["trackId"]):
            fail("source harmony track should remain", state)

        require(client.request("select_item", {"itemId": harmony_item["itemId"]}), "select harmony")
        agent.context.last_item_id = harmony_item["itemId"]
        agent.context.last_track_id = harmony_track["trackId"]
        try:
            nl_bass = agent.say("Add a simple bass that follows this but stays out of the way.")
        except AgentError as exc:
            fail(f"NL bass failed: {exc}", getattr(exc, "payload", None))
        if nl_bass["commands"][0]["parameters"].get("roles") != ["bass"]:
            fail("NL bass roles", nl_bass)
        nl_bass_id = assert_bass_follows(client, harmony_item, nl_bass["results"][0], g_start)
        require(client.request("undo"), "undo NL bass")

        require(client.request("select_item", {"itemId": harmony_item["itemId"]}), "select for drums+bass NL")
        try:
            nl_both = agent.say("Give me drums and bass for this.")
        except AgentError as exc:
            fail(f"NL drums+bass failed: {exc}", getattr(exc, "payload", None))
        if nl_both["commands"][0]["parameters"].get("roles") != ["drums", "bass"]:
            fail("NL drums+bass roles", nl_both)
        nl_both_drums = part_by_role(nl_both["results"][0], "drums")
        if not nl_both_drums:
            fail("NL drums+bass missing drums part", nl_both)
        nl_both_bass = assert_bass_follows(client, harmony_item, nl_both["results"][0], g_start)
        require(client.request("undo"), "undo NL drums+bass")
        state = require(client.request("get_project_state"), "after NL both undo")
        if find_track(state, nl_both_drums["trackId"]) or find_track(state, nl_both_bass) or find_track(state, nl_bass_id):
            fail("NL multi-role accompaniment should undo as one transaction", state)

        for _ in range(32):
            state = require(client.request("get_project_state"), "cleanup state")
            if track_ids(state) == baseline_tracks:
                break
            undone = client.request("undo")
            if not undone.get("success"):
                break
        state = require(client.request("get_project_state"), "state after cleanup")
        if track_ids(state) != baseline_tracks:
            fail("track id set should match baseline after cleanup", state)

    print("PASS: source-fit drums + pitch-aware bass from MIDI + audio + NL + undo")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
