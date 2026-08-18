#!/usr/bin/env python3
"""Unit tests for the first-sound melody prototype. No REAPER required."""

from __future__ import annotations

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

from prototype.compose import generate_melody, notes_in_bars, rewrite_tail, simplify_melody  # noqa: E402
from prototype.parse import match_prototype_utterance, parse_melody_request  # noqa: E402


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
    check(match_prototype_utterance("create a melody") is None, "generic melody stays on old path")
    funky_text = "Steve Lacy를 연상시키는 싱코페이션, 짧은 기타형 프레이즈, 펑키한 여백의 멜로디"
    check(match_prototype_utterance(funky_text) == "create", "funky matcher")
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

    print("PASS: prototype melody unit tests")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
