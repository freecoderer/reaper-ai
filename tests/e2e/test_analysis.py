#!/usr/bin/env python3
"""Acceptance test: MIDI + audio SourceAnalysisResult (Phase 8)."""

from __future__ import annotations

import json
import sys
import tempfile
import wave
from array import array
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
    return response["result"]


def close(actual: float, expected: float, tol: float) -> bool:
    return abs(float(actual) - expected) <= tol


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


def track_ids(state: dict) -> set[str]:
    return {track["id"] for track in state.get("tracks", [])}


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
        ts = baseline.get("timeSignature") or {}
        numerator = int(ts.get("numerator") or 4)
        beat_seconds = 60.0 / tempo

        empty = require(client.request("create_track", {"name": "AI Analysis Empty"}), "empty track")
        empty_id = empty["trackId"]
        missing = client.request("analyze_source", {"trackId": empty_id})
        if missing.get("success") or missing.get("error", {}).get("code") != "NO_SOURCE":
            fail("empty track should be NO_SOURCE", missing)

        unknown = client.request(
            "analyze_source",
            {"itemId": "item_00000000-0000-0000-0000-000000000000"},
        )
        if unknown.get("success") or unknown.get("error", {}).get("code") != "ITEM_NOT_FOUND":
            fail("missing item should be ITEM_NOT_FOUND", unknown)

        created = require(client.request("create_track", {"name": "AI Analysis MIDI"}), "create midi track")
        track_id = created["trackId"]
        item = require(
            client.request(
                "create_midi_item",
                {"trackId": track_id, "start": {"bar": 1, "beat": 1, "tick": 0}, "lengthBars": 4},
            ),
            "create_midi_item",
        )
        item_id = item["itemId"]

        velocities = (32, 64, 96, 127)
        for beat, velocity in enumerate(velocities, start=1):
            require(
                client.request(
                    "insert_midi_note",
                    {
                        "itemId": item_id,
                        "pitch": 60,
                        "velocity": velocity,
                        "start": {"bar": 1, "beat": beat, "tick": 0},
                        "lengthBeats": 1,
                    },
                ),
                f"insert note beat {beat}",
            )

        listed = require(client.request("get_midi_notes", {"itemId": item_id}), "get_midi_notes")
        note_starts = sorted(float(note["startSeconds"]) for note in listed.get("notes") or [])
        if len(note_starts) != 4:
            fail("expected 4 MIDI notes", listed)

        analyzed = require(client.request("analyze_source", {"itemId": item_id}), "analyze midi by id")
        if analyzed.get("sourceKind") != "midi":
            fail("MIDI item must not be bounced to audio", analyzed)
        tempo_info = analyzed.get("tempo") or {}
        if tempo_info.get("source") != "project_tempo_map":
            fail("MIDI tempo must come from the project tempo map", analyzed)
        if not close(tempo_info.get("bpm", -1), tempo, 0.05):
            fail("MIDI BPM should match the project tempo map", analyzed)
        if not close(tempo_info.get("confidence", -1), 1.0, 1e-9):
            fail("MIDI tempo confidence should be 1.0", analyzed)

        onsets = analyzed.get("onsets") or []
        if len(onsets) != 4:
            fail("MIDI onsets should match unique note starts", analyzed)
        onset_starts = [float(onset.get("seconds", -1)) for onset in onsets]
        for index, (onset_time, note_time) in enumerate(zip(onset_starts, note_starts)):
            if not close(onset_time, note_time, 0.02):
                fail(f"MIDI onset {index} should equal note start", {"onset": onset_time, "note": note_time})
            if not close(onsets[index].get("confidence", -1), 1.0, 1e-9):
                fail("MIDI onset confidence should be 1.0", onsets[index])
            expected_strength = velocities[index] / 127.0
            if not close(onsets[index].get("strength", -1), expected_strength, 0.02):
                fail(f"MIDI onset {index} strength should follow velocity", onsets[index])

        dynamics = analyzed.get("dynamics") or []
        if len(dynamics) != 4:
            fail("MIDI dynamics should be a velocity contour", analyzed)
        if not close(dynamics[-1].get("value", -1), 1.0, 0.02):
            fail("last MIDI dynamic should be velocity 127", dynamics)

        beats = analyzed.get("beats") or []
        expected_beats = 4 * numerator
        if abs(len(beats) - expected_beats) > 1:
            fail(f"MIDI beat grid should have ~{expected_beats} project-map beats", analyzed)
        if not close((beats[1].get("seconds", 0) - beats[0].get("seconds", 0)), beat_seconds, 0.03):
            fail("MIDI beats should follow the project tempo map", beats[:3])

        notes = analyzed.get("notes") or []
        if len(notes) != 4:
            fail("MIDI notes should be attached", analyzed)
        if int(notes[0].get("pitch", -1)) != 60:
            fail("MIDI note pitch should be exact", notes[0])

        require(client.request("select_item", {"itemId": item_id}), "select_item")
        selected = require(client.request("analyze_source"), "analyze selected midi")
        if selected.get("itemId") != item_id or selected.get("sourceKind") != "midi":
            fail("analyze_source without ids should use the selected MIDI item", selected)
        if len(selected.get("onsets") or []) != 4:
            fail("selected MIDI analysis onsets mismatch", selected)

        wav_path = Path(tempfile.gettempdir()) / "reaper_ai_click_120.wav"
        write_click_wav(wav_path, bpm=120.0, beats=8)
        audio_track = require(client.request("create_track", {"name": "AI Analysis Audio"}), "audio track")
        audio_item = require(
            client.request(
                "create_audio_item",
                {"trackId": audio_track["trackId"], "path": str(wav_path), "startSeconds": 0.0},
            ),
            "create_audio_item",
        )
        if audio_item.get("type") != "audio":
            fail("created item should be audio", audio_item)

        audio = require(client.request("analyze_source", {"itemId": audio_item["itemId"]}), "analyze audio")
        if audio.get("sourceKind") != "audio":
            fail("audio analysis sourceKind", audio)
        audio_tempo = audio.get("tempo") or {}
        if audio_tempo.get("source") != "estimated":
            fail("audio BPM should be estimated, not treated as a project fact", audio)
        if float(audio_tempo.get("confidence") or 0) > 0.8 + 1e-9:
            fail("audio tempo confidence must stay below 1.0", audio)
        if not close(audio_tempo.get("bpm", -1), 120.0, 5.0):
            fail("audio estimated BPM should be near 120", audio)
        audio_onsets = audio.get("onsets") or []
        if not (6 <= len(audio_onsets) <= 10):
            fail("audio onset count for 8 clicks", audio)
        if not close(audio_onsets[0].get("seconds", -99), float(audio_item.get("startSeconds") or 0.0), 0.04):
            fail("first audio onset should be near item start", audio_onsets[0])
        if not (audio.get("dynamics") or []):
            fail("audio dynamics contour missing", audio)

        require(client.request("undo"), "undo audio item")
        require(client.request("undo"), "undo audio track")
        for _ in range(16):
            state = require(client.request("get_project_state"), "cleanup state")
            if track_ids(state) == baseline_tracks:
                break
            undone = client.request("undo")
            if not undone.get("success"):
                break
        state = require(client.request("get_project_state"), "state after cleanup")
        if track_ids(state) != baseline_tracks:
            fail("track id set should match baseline after cleanup", state)

    print("PASS: source analysis MIDI (exact) + audio (estimated) + selection")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
