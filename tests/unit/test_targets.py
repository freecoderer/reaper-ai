#!/usr/bin/env python3
"""Unit tests for CB-03 TargetResolver and musical context. No REAPER required."""

from __future__ import annotations

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

from agent.compiler import CompileError, compile_plan  # noqa: E402
from agent.context import ConversationContext  # noqa: E402
from agent.music_context import resolve_musical_context  # noqa: E402
from agent.planner import match_mvp_utterance  # noqa: E402
from agent.schemas import parse_production_plan  # noqa: E402
from agent.targets import TargetError, parse_target, resolve_target  # noqa: E402


def fail(message: str, payload: object | None = None) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    if payload is not None:
        print(json.dumps(payload, indent=2, ensure_ascii=False), file=sys.stderr)
    raise SystemExit(1)


def check(cond: bool, message: str, payload: object | None = None) -> None:
    if not cond:
        fail(message, payload)


def snapshot() -> dict:
    return {
        "tempo": 120.0,
        "timeSignature": {"numerator": 4, "denominator": 4},
        "lengthSeconds": 32.0,
        "sections": [
            {
                "id": "section_v",
                "name": "Verse",
                "type": "verse",
                "startBar": 1,
                "lengthBars": 8,
                "startSeconds": 0.0,
                "endSeconds": 16.0,
            },
            {
                "id": "section_c",
                "name": "Chorus",
                "type": "chorus",
                "startBar": 9,
                "lengthBars": 8,
                "startSeconds": 16.0,
                "endSeconds": 32.0,
            },
        ],
        "tracks": [
            {
                "id": "track_a",
                "name": "asdf",
                "index": 0,
                "volume": 1.0,
                "items": [{"id": "item_a", "type": "midi", "startSeconds": 0.0, "lengthSeconds": 8.0}],
            },
            {
                "id": "track_b",
                "name": "asdf",
                "index": 1,
                "volume": 1.0,
                "items": [{"id": "item_b", "type": "midi", "startSeconds": 16.0, "lengthSeconds": 8.0}],
            },
            {
                "id": "track_g1",
                "name": "Guitar",
                "index": 2,
                "volume": 1.0,
                "items": [{"id": "item_g1", "type": "midi", "startSeconds": 0.0, "lengthSeconds": 8.0}],
            },
            {
                "id": "track_g2",
                "name": "Acoustic Guitar",
                "index": 3,
                "volume": 1.0,
                "items": [{"id": "item_g2", "type": "midi", "startSeconds": 16.0, "lengthSeconds": 8.0}],
            },
            {
                "id": "track_p",
                "name": "Piano",
                "index": 4,
                "volume": 1.0,
                "items": [],
            },
            {
                "id": "track_s",
                "name": "Lead Synth",
                "index": 5,
                "volume": 1.0,
                "items": [],
            },
        ],
    }


def main() -> int:
    parsed = parse_target("두 번째 asdf")
    check(parsed.get("occurrence") == 2, "korean second", parsed)
    check(parsed.get("name") == "asdf", "korean asdf name", parsed)

    parsed = parse_target("chorus guitar")
    check(parsed.get("sectionType") == "chorus", "chorus guitar section", parsed)
    check(parsed.get("role") == "guitar", "chorus guitar role", parsed)

    parsed = parse_target("last synth")
    check(parsed.get("occurrence") == -1, "last occurrence", parsed)
    check(parsed.get("role") == "synth", "synth stays synth", parsed)

    state = snapshot()
    second = resolve_target("두 번째 asdf", state)
    check(second is not None and second.track_id == "track_b", "second asdf id", second.to_dict() if second else None)

    english = resolve_target("the second asdf", state)
    check(english is not None and english.track_id == "track_b", "english second asdf", english.to_dict() if english else None)

    last_asdf = resolve_target("last asdf", state)
    check(last_asdf is not None and last_asdf.track_id == "track_b", "last asdf", last_asdf.to_dict() if last_asdf else None)

    try:
        resolve_target("asdf", state)
        fail("duplicate asdf must ask")
    except TargetError as exc:
        check("Ambiguous" in str(exc), "ambiguous message", str(exc))
        check(len(exc.candidates) >= 2, "ambiguous candidates", exc.candidates)

    chorus_gtr = resolve_target("chorus guitar", state)
    check(
        chorus_gtr is not None and chorus_gtr.track_id == "track_g2",
        "chorus guitar prefers overlapping item",
        chorus_gtr.to_dict() if chorus_gtr else None,
    )

    unique_gtr = resolve_target(
        "guitar",
        {
            "tracks": [
                {"id": "track_g", "name": "Acoustic Guitar", "index": 0, "items": []},
                {"id": "track_p", "name": "Piano", "index": 1, "items": []},
            ]
        },
    )
    check(unique_gtr is not None and unique_gtr.track_id == "track_g", "unique guitar substring", unique_gtr.to_dict() if unique_gtr else None)

    last_synth = resolve_target("last synth", state)
    check(last_synth is not None and last_synth.track_id == "track_s", "last synth != piano", last_synth.to_dict() if last_synth else None)

    explicit = resolve_musical_context(state, key="F", mode="minor")
    check(explicit.kind == "FACT" and explicit.source == "explicit" and explicit.key == "F", "explicit FACT", explicit.to_dict())

    midi = resolve_musical_context(
        {
            "analysis": {
                "sourceKind": "midi",
                "harmony": {
                    "key": {"root": "A", "mode": "minor", "confidence": 1.0},
                    "chords": [{"symbol": "Am"}, {"symbol": "E"}],
                },
            }
        }
    )
    check(midi.kind == "FACT" and midi.key == "A" and midi.source == "project_harmony", "midi FACT", midi.to_dict())

    inferred = resolve_musical_context(
        {
            "analysis": {
                "sourceKind": "midi",
                "harmony": {"key": {"root": "G", "mode": "major", "confidence": 0.7}},
            }
        }
    )
    check(inferred.kind == "INFERENCE", "low-confidence MIDI is INFERENCE", inferred.to_dict())

    audio = resolve_musical_context(
        {
            "analysis": {
                "sourceKind": "audio",
                "harmony": {"key": {"root": "D", "mode": "major", "confidence": 0.6}},
            }
        }
    )
    check(audio.kind == "INFERENCE" and audio.source == "audio_harmony", "audio is not FACT", audio.to_dict())

    default = resolve_musical_context({"tracks": []})
    check(default.kind == "DEFAULT" and default.key == "C", "generated default", default.to_dict())
    check(default.progression == ["I", "V", "vi", "IV"], "default progression", default.to_dict())

    for utterance, expected in (
        ("Make the second asdf quieter.", "second asdf"),
        ("두 번째 asdf를 조용히 해", "두 번째 asdf"),
        ("Make the chorus guitar quieter.", "chorus guitar"),
        ("Make the last synth quieter.", "last synth"),
        ("마지막 신스를 조용히 해", "마지막 신스"),
    ):
        plan = match_mvp_utterance(utterance)
        check(plan is not None, f"matcher missed {utterance!r}")
        assert plan is not None
        check(plan.intents[0].type == "MakeQuieter", f"quieter intent {utterance!r}", plan.to_dict())
        check(plan.intents[0].fields["target"] == expected, f"target {utterance!r}", plan.to_dict())
        check(plan.intents[0].fields["target"] != "keys", f"synth must not become keys {utterance!r}", plan.to_dict())

    plan = match_mvp_utterance("Make the last synth quieter.")
    assert plan is not None
    commands = compile_plan(plan, ConversationContext(), state)
    check(commands[0]["type"] == "set_track_volume", "last synth quieter compiles", commands)
    check(commands[0]["parameters"]["trackId"] == "track_s", "last synth volume target", commands)

    plan = match_mvp_utterance("Make the second asdf quieter.")
    assert plan is not None
    commands = compile_plan(plan, ConversationContext(), state)
    check(commands[0]["parameters"]["trackId"] == "track_b", "second asdf volume", commands)

    try:
        compile_plan(
            parse_production_plan(
                {"plan": "quiet asdf", "intents": [{"type": "MakeQuieter", "target": "asdf", "factor": 0.5}]}
            ),
            ConversationContext(),
            state,
        )
        fail("compiler must not pick a tied asdf")
    except CompileError as exc:
        check("Ambiguous" in str(exc), "compiler asks", str(exc))

    filled = compile_plan(
        parse_production_plan(
            {
                "plan": "chords without key",
                "intents": [{"type": "CreateChordProgression", "bars": 8}],
            }
        ),
        ConversationContext(),
        {"tracks": [], "analysis": {}},
    )
    check(filled[0]["parameters"]["key"] == "C", "omitted key becomes default C", filled)
    check(filled[0]["parameters"]["mode"] == "major", "omitted mode default", filled)

    print("PASS: CB-03 target and musical context resolver")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
