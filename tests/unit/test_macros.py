#!/usr/bin/env python3
"""Unit tests for CB-04 production macros. No REAPER required."""

from __future__ import annotations

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

from agent.compiler import compile_plan  # noqa: E402
from agent.context import ConversationContext  # noqa: E402
from agent.macros import MACRO_DREAM_POP_VERSE, expand_macro, list_macros  # noqa: E402
from agent.planner import match_mvp_utterance  # noqa: E402
from agent.production import run_production_plan  # noqa: E402
from agent.schemas import UnsupportedIntent  # noqa: E402


def fail(message: str, payload: object | None = None) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    if payload is not None:
        print(json.dumps(payload, indent=2, ensure_ascii=False), file=sys.stderr)
    raise SystemExit(1)


def check(cond: bool, message: str, payload: object | None = None) -> None:
    if not cond:
        fail(message, payload)


def _types(plan) -> list[str]:
    return [intent.type for intent in plan.intents]


def _command_types(commands: list[dict]) -> list[str]:
    return [str(command.get("type")) for command in commands]


def main() -> int:
    names = {row["name"] for row in list_macros()}
    check(MACRO_DREAM_POP_VERSE in names, "list_macros includes dream_pop_verse", sorted(names))

    plan = expand_macro("dream_pop_verse", {})
    types = _types(plan)
    check(types[0] == "CreateSection", "macro starts with section", types)
    check(plan.intents[0].fields.get("name") == "Verse", "verse name", plan.to_dict())
    check(plan.intents[0].fields.get("sectionType") == "verse", "verse type", plan.to_dict())
    check(plan.intents[0].fields.get("startBar") == 1, "empty project starts at bar 1", plan.to_dict())
    check(plan.intents[0].fields.get("endBar") == 8, "default 8 bars inclusive", plan.to_dict())
    check(types.count("CreateMidiPart") == 2, "pad + melody", types)
    pad = next(intent for intent in plan.intents if intent.fields.get("role") == "pad")
    melody = next(intent for intent in plan.intents if intent.fields.get("role") == "melody")
    check(pad.fields.get("trackName") == "Dream Pad", "pad trackName", pad.fields)
    check(melody.fields.get("trackName") == "AI Melody", "melody trackName", melody.fields)
    check(pad.fields.get("style") == "dream_pop", "pad style", pad.fields)
    check("MakeDreamier" in types and "MoveInstrumentBackward" in types, "wash + backward", types)
    check("MakeQuieter" not in types, "macros must not use MakeQuieter", types)

    later = expand_macro(
        "dream_pop_verse",
        {"sections": [{"startBar": 1, "lengthBars": 8}]},
        bars=8,
    )
    check(later.intents[0].fields.get("startBar") == 9, "append after existing verse", later.to_dict())
    check(later.intents[0].fields.get("endBar") == 16, "8 bars after bar 9", later.to_dict())

    with_tempo = expand_macro("dream_pop_chorus", {}, tempo_bpm=100)
    check(_types(with_tempo)[0] == "SetTempo", "optional tempo prepends", _types(with_tempo))
    check(with_tempo.intents[1].fields.get("name") == "Chorus", "chorus section", with_tempo.to_dict())

    try:
        expand_macro("not_a_macro", {})
        fail("unknown macro must raise")
    except UnsupportedIntent as exc:
        check("Unknown production macro" in str(exc), "unknown macro message", str(exc))

    verse = match_mvp_utterance("create an 8-bar verse")
    check(verse is not None and len(verse.intents) == 1, "plain verse is CreateSection only")
    assert verse is not None
    check(verse.intents[0].type == "CreateSection", "plain verse intent")

    spoken = match_mvp_utterance("create an 8-bar dream pop verse")
    check(spoken is not None, "english dream pop verse matcher")
    assert spoken is not None
    check(_types(spoken) == _types(plan), "spoken expands like the macro", _types(spoken))

    korean = match_mvp_utterance("8마디 드림팝 버스 만들어줘")
    check(korean is not None, "korean dream pop verse matcher")
    assert korean is not None
    check(korean.intents[0].fields.get("sectionType") == "verse", "korean verse section", korean.to_dict())
    check(_types(korean).count("CreateMidiPart") == 2, "korean pad + melody", _types(korean))

    chorus = match_mvp_utterance("write an 8-bar dream-pop chorus")
    check(chorus is not None, "english dream pop chorus matcher")
    assert chorus is not None
    check(chorus.intents[0].fields.get("sectionType") == "chorus", "chorus section", chorus.to_dict())

    ko_chorus = match_mvp_utterance("드림팝 코러스 만들어줘")
    check(ko_chorus is not None and ko_chorus.intents[0].fields.get("sectionType") == "chorus", "korean chorus")

    commands = compile_plan(plan, ConversationContext(), {})
    kinds = _command_types(commands)
    check(kinds[0] == "create_section", "compiled section", kinds)
    check(kinds.count("create_midi_part") == 2, "compiled parts", kinds)
    check("apply_sound" in kinds and "apply_mix" in kinds, "compiled mix/sound", kinds)
    sound = next(command for command in commands if command["type"] == "apply_sound")
    mix = next(command for command in commands if command["type"] == "apply_mix")
    check(sound["parameters"].get("target") == "Dream Pad", "sound targets pending pad", sound)
    check("trackId" not in sound["parameters"], "sound must not require a snapshot id", sound)
    check(mix["parameters"].get("target") == "Dream Pad", "mix targets pending pad", mix)
    check("trackId" not in mix["parameters"], "mix must not require a snapshot id", mix)
    check("set_track_volume" not in kinds, "no MakeQuieter compile", kinds)

    def boom(command_type: str, parameters: dict | None = None) -> dict:
        fail(f"dry_run must not send {command_type}", parameters)

    dry = run_production_plan(plan, {}, boom, dry_run=True)
    check(dry.get("applied") is False, "dry_run not applied", dry)
    check(isinstance(dry.get("stages"), list) and len(dry["stages"]) == len(plan.intents), "stages", dry)
    check(dry.get("commands") == commands, "dry_run commands match compile", dry)

    sent: list[tuple[str, dict | None]] = []

    def fake_request(command_type: str, parameters: dict | None = None) -> dict:
        sent.append((command_type, parameters))
        return {"success": True, "result": {"ok": True, "instruction": (parameters or {}).get("instruction")}}

    applied = run_production_plan(plan, {}, fake_request)
    check(applied.get("applied") is True, "apply sets applied", applied)
    check(len(sent) == 1 and sent[0][0] == "execute_transaction", "one transaction", sent)
    nested = (sent[0][1] or {}).get("commands") or []
    check(len(nested) == len(commands), "nested command count", nested)
    check(len(nested) <= 32, "under transaction cap", nested)

    print("PASS: CB-04 production macros unit tests")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
