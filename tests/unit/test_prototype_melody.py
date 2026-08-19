#!/usr/bin/env python3
"""Unit tests for the first-sound melody prototype. No REAPER required."""

from __future__ import annotations

import json
import os
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

from prototype.compose import generate_melody, notes_in_bars, rewrite_tail, simplify_melody  # noqa: E402
from prototype.parse import match_prototype_utterance, parse_melody_request  # noqa: E402
from prototype.job import parse_result_text, write_job  # noqa: E402
from prototype.router import run_capability  # noqa: E402


class FakeReaper:
    def __init__(self) -> None:
        self.tempo = 120.0
        self.playing = False
        self.track = None
        self.notes: list[dict] = []
        self.fx: list[dict] = []
        self.calls: list[str] = []
        self.volume = 1.0
        self.peak = 0.0

    def request(self, command_type: str, parameters: dict | None = None) -> dict:
        self.calls.append(command_type)
        parameters = parameters or {}
        if command_type == "ping":
            return {"success": True, "result": {"ok": True, "version": "0.18.0"}}
        if command_type == "set_tempo":
            self.tempo = float(parameters.get("bpm") or 120)
            return {"success": True, "result": {"tempo": self.tempo}}
        if command_type == "set_track_volume":
            self.volume = float(parameters.get("volume") or 1.0)
            return {"success": True, "result": {"volume": self.volume}}
        if command_type == "get_project_state":
            return {"success": True, "result": self._state()}
        if command_type == "get_midi_notes":
            return {"success": True, "result": {"notes": list(self.notes)}}
        if command_type == "play":
            self.playing = True
            self.peak = 0.25
            return {
                "success": True,
                "result": {
                    "playing": True,
                    "paused": False,
                    "recording": False,
                    "startSeconds": parameters.get("startSeconds", 0),
                },
            }
        if command_type == "stop":
            self.playing = False
            return {"success": True, "result": {"playing": False, "paused": False, "recording": False}}
        if command_type == "run_reascript":
            return self._run_job(str(parameters.get("jobText") or ""))
        if command_type == "insert_fx":
            self.fx = [{"id": "fx_1", "name": "ReaSynth", "ident": "reasynth", "enabled": True}]
            return {"success": True, "result": {"fxId": "fx_1", "name": "ReaSynth"}}
        if command_type == "get_installed_plugins":
            return {"success": True, "result": {"plugins": [{"pluginId": "plugin_1", "name": "ReaSynth", "ident": "reasynth"}]}}
        return {"success": False, "error": {"message": f"unexpected {command_type}"}}

    def _run_job(self, job_text: str) -> dict:
        notes = []
        track_name = "Prototype Melody"
        bars = 8
        keep_bars = 0
        action = "replace_all"
        for line in job_text.splitlines():
            if line.startswith("trackName="):
                track_name = line.split("=", 1)[1]
            elif line.startswith("bars="):
                bars = int(float(line.split("=", 1)[1]))
            elif line.startswith("keepBars="):
                keep_bars = int(float(line.split("=", 1)[1]))
            elif line.startswith("action="):
                action = line.split("=", 1)[1]
            elif line.startswith("NOTE "):
                parts = line.split()
                notes.append(
                    {
                        "id": f"note_{len(notes)}",
                        "pitch": int(parts[3]),
                        "velocity": int(parts[4]),
                        "startQn": float(parts[1]),
                        "lengthQn": float(parts[2]),
                    }
                )
        cutoff = keep_bars * 4.0
        if action == "replace_range":
            kept = [row for row in self.notes if float(row.get("startQn") or 0) < cutoff - 1e-6]
            added = [row for row in notes if float(row.get("startQn") or 0) >= cutoff - 1e-6]
            deleted = len(self.notes) - len(kept)
            self.notes = kept + added
            inserted = len(added)
        else:
            deleted = len(self.notes)
            self.notes = notes
            inserted = len(notes)
        self.track = track_name
        self.bars = bars
        if not self.fx:
            self.fx = [{"id": "fx_1", "name": "ReaSynth", "ident": "reasynth", "enabled": True}]
        result_text = (
            f"ok=1\nerror=\ntrackName={track_name}\ninserted={inserted}\ndeleted={deleted}\n"
            "instrument=ReaSynth\ninstrumentReused=0\n"
        )
        return {
            "success": True,
            "result": {"ok": True, "ran": True, "commandId": 4242, "script": "write_midi.lua", "resultText": result_text},
        }

    def _state(self) -> dict:
        tempo = self.tempo
        length = max(1, int(getattr(self, "bars", 8))) * (60.0 / max(1.0, tempo)) * 4.0
        tracks = []
        if self.track:
            tracks.append(
                {
                    "id": "track_melody",
                    "name": self.track,
                    "mute": False,
                    "volume": self.volume,
                    "peakL": self.peak if self.playing else 0.0,
                    "peakR": self.peak if self.playing else 0.0,
                    "items": [
                        {
                            "id": "item_melody",
                            "type": "midi",
                            "lengthSeconds": length,
                            "notes": list(self.notes),
                        }
                    ],
                    "fx": list(self.fx),
                }
            )
        return {
            "tempo": tempo,
            "tracks": tracks,
            "master": {
                "mute": False,
                "volume": 1.0,
                "peakL": self.peak if self.playing else 0.0,
                "peakR": self.peak if self.playing else 0.0,
            },
            "transport": {"playing": self.playing, "paused": False, "recording": False},
        }


def fail(message: str, payload: object | None = None) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    if payload is not None:
        print(json.dumps(payload, indent=2, ensure_ascii=False), file=sys.stderr)
    raise SystemExit(1)


def check(cond: bool, message: str, payload: object | None = None) -> None:
    if not cond:
        fail(message, payload)


def main() -> int:
    text = "Create a sparse, melancholic 8-bar melody in A minor at 92 BPM."
    check(match_prototype_utterance(text) == "create", "create matcher")
    req = parse_melody_request(text)
    check(req is not None, "parsed create")
    assert req is not None
    check(abs(req.tempo_bpm - 92.0) < 1e-6, "tempo", req.tempo_bpm)
    check(req.key_root == "A" and req.mode == "minor", "key", req)
    check(req.bars == 8, "bars", req.bars)
    check(req.density == "sparse", "density")
    check(req.mood == "melancholic", "mood")
    check(match_prototype_utterance("create a melody") == "create", "generic create a melody")
    check(match_prototype_utterance("Create an 8-bar dream pop melody.") is None, "dream pop stays on create_midi_part")
    funky_text = "Steve Lacy를 연상시키는 싱코페이션, 짧은 기타형 프레이즈, 펑키한 여백의 멜로디"
    check(match_prototype_utterance(funky_text) == "create", "funky matcher")
    check(match_prototype_utterance("The guitar is too forward. Move it back slightly.") is None, "mix guitar is not prototype")
    check(match_prototype_utterance("Make this guitar more dreamy and washed out.") is None, "sound guitar is not prototype")
    check(match_prototype_utterance("Make this guitar dreamy and distant.") is None, "dreamy distant is not prototype")
    check(match_prototype_utterance("Whenever the kick hits, make the guitar temporarily darker.") is None, "reactive guitar is not prototype")
    funky_req = parse_melody_request(funky_text)
    check(funky_req is not None and funky_req.style == "funky_guitar", "funky style", funky_req)
    funky_notes = generate_melody(key_pc=9, bars=8, style="funky_guitar")
    check(len(funky_notes) >= 12, "funky note count", len(funky_notes))
    check(any(note.length_qn <= 0.26 for note in funky_notes), "short guitar stabs")
    check(any(abs((note.start_qn % 1.0) - 0.75) < 1e-6 for note in funky_notes), "syncopated 16ths")
    check(match_prototype_utterance("Make it simpler and more repetitive.") == "simplify", "simplify")
    check(
        match_prototype_utterance("Keep the first two bars, but rewrite bars 3–8.") == "rewrite_tail",
        "rewrite",
    )

    notes = generate_melody(key_pc=9, bars=8, density="sparse")
    check(8 <= len(notes) <= 24, "sparse note count", len(notes))
    check(all(36 <= note.pitch <= 84 for note in notes), "register")
    check(notes[0].start_qn < 0.1, "starts at bar 1")
    check(notes[-1].start_qn >= 24.0, "reaches last two bars")
    check(notes[-1].pitch % 12 == 9, "ends on A", notes[-1].pitch)
    pitches = [note.pitch for note in notes]
    check(len(set(pitches)) >= 4, "not a single pitch")

    simple = simplify_melody(notes, bars=8)
    check(len(simple) < len(notes), "simplify fewer notes", {"before": len(notes), "after": len(simple)})
    simple_pitches = [note.pitch for note in simple]
    check(len(set(simple_pitches)) <= 3, "simplify more repetitive", simple_pitches)
    check(any(note.length_qn >= 2.5 for note in simple), "simplify longer notes")

    rewritten = rewrite_tail(notes, keep_bars=2, key_pc=9, bars=8)
    head = notes_in_bars(notes, 1, 2)
    new_head = notes_in_bars(rewritten, 1, 2)
    check(
        [(n.start_qn, n.length_qn, n.pitch, n.velocity) for n in head]
        == [(n.start_qn, n.length_qn, n.pitch, n.velocity) for n in new_head],
        "bars 1-2 unchanged",
        {"before": [n.to_dict() for n in head], "after": [n.to_dict() for n in new_head]},
    )
    old_tail = [(n.start_qn, n.pitch) for n in notes_in_bars(notes, 3, 8)]
    new_tail = [(n.start_qn, n.pitch) for n in notes_in_bars(rewritten, 3, 8)]
    check(old_tail != new_tail, "bars 3-8 rewritten", {"old": old_tail, "new": new_tail})
    check(new_tail, "rewrite still has a tail")

    handle = tempfile.NamedTemporaryFile(prefix="reaper-ai-proto-unit-", suffix=".json", delete=False)
    handle.close()
    os.environ["REAPER_AI_PROTOTYPE_PATH"] = handle.name
    fake = FakeReaper()
    created = run_capability(
        "melody.create",
        {"utterance": text},
        fake.request,
        play=True,
    )
    check(created.get("debug", {}).get("intent") == "melody.create", "router intent", created.get("debug"))
    check(created.get("debug", {}).get("mutation") == "reascript", "router uses lua", created.get("debug"))
    check(int(created.get("noteCount") or 0) >= 8, "fake reaper has notes", created)
    cert = created.get("certification") or {}
    check(cert.get("midiCreated") is True, "midiCreated", cert)
    check(cert.get("instrumentAssigned") is True, "instrumentAssigned", cert)
    check(cert.get("projectStateValid") is True, "projectStateValid", cert)
    check(cert.get("cppVerificationPassed") is True, "cppVerificationPassed", cert)
    check(cert.get("playbackStarted") is True, "playbackStarted", cert)
    check(cert.get("audibleOutputConfirmed") is True, "audibleOutputConfirmed", cert)
    check(any(row == "run_reascript" for row in fake.calls), "invoked run_reascript", fake.calls)
    check(any(row == "play" for row in fake.calls), "invoked play", fake.calls)
    check(abs(fake.tempo - 92.0) < 1e-6, "tempo set", fake.tempo)
    check(fake.playing, "played")
    simplified = run_capability(
        "melody.simplify",
        {"utterance": "Make it simpler and more repetitive."},
        fake.request,
        play=False,
    )
    check(int(simplified.get("noteCount") or 0) < int(created.get("noteCount") or 0), "simplify fewer", simplified)
    rewritten = run_capability(
        "melody.replace_range",
        {"utterance": "Keep the first two bars, but rewrite bars 3–8."},
        fake.request,
        play=False,
    )
    check(rewritten.get("debug", {}).get("verify", {}).get("bars1to2Unchanged") is True, "range preserve", rewritten.get("debug"))
    check(rewritten.get("debug", {}).get("verify", {}).get("bars3to8Changed") is True, "range rewrite", rewritten.get("debug"))
    job_path = Path(handle.name).with_name("job-roundtrip.txt")
    write_job(job_path, action="replace_all", track_name="Prototype Melody", bars=8, notes=notes[:2])
    parsed_job = job_path.read_text(encoding="utf-8")
    check("NOTE " in parsed_job and "action=replace_all" in parsed_job, "job text", parsed_job)
    parsed = parse_result_text("ok=1\ninserted=9\ndeleted=4\n")
    check(parsed.get("ok") is True and parsed.get("inserted") == 9, "result parse", parsed)
    os.unlink(handle.name)

    print("PASS: prototype melody unit tests")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
