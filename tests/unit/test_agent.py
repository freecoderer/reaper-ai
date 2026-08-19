#!/usr/bin/env python3
"""Unit tests for Phase 7 Production IR planning and compilation. No REAPER required."""

from __future__ import annotations

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

from agent.compiler import compile_plan  # noqa: E402
from agent.context import ConversationContext  # noqa: E402
from agent.planner import match_mvp_utterance, plan_utterance  # noqa: E402
from agent.providers import MockLlmProvider  # noqa: E402
from agent.schemas import UnsupportedIntent, parse_production_plan  # noqa: E402


def fail(message: str, payload: object | None = None) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    if payload is not None:
        print(json.dumps(payload, indent=2, ensure_ascii=False), file=sys.stderr)
    raise SystemExit(1)


def check(cond: bool, message: str, payload: object | None = None) -> None:
    if not cond:
        fail(message, payload)


def main() -> int:
    piano_state = {
        "tempo": 120.0,
        "tracks": [
            {"id": "track_piano", "name": "Piano", "volume": 1.0, "items": []},
            {"id": "track_kick", "name": "Kick", "volume": 1.0, "items": []},
            {"id": "track_guitar", "name": "Guitar", "volume": 1.0, "items": []},
        ],
    }
    context = ConversationContext(last_track_id="track_piano")

    for utterance in (
        "Set tempo to 92.",
        "Set the tempo to 92.",
        "set tempo to 92 bpm",
        "92 BPM으로 바꿔",
        "bpm을 92로 바꿔",
    ):
        plan = match_mvp_utterance(utterance)
        check(plan is not None, f"matcher missed tempo utterance: {utterance!r}")
        assert plan is not None
        check(plan.intents[0].type == "SetTempo", "tempo intent type", plan.to_dict())
        check(plan.intents[0].fields["bpm"] == 92.0, "tempo bpm", plan.to_dict())
        commands = compile_plan(plan, ConversationContext(), {"tempo": 120, "tracks": []})
        check(commands == [{"type": "set_tempo", "parameters": {"bpm": 92.0}}], "tempo command", commands)

    plan = match_mvp_utterance("Create a piano track.")
    check(plan is not None and plan.intents[0].fields["name"] == "Piano", "piano track")
    assert plan is not None
    commands = compile_plan(plan, ConversationContext(), {"tracks": []})
    check(commands == [{"type": "create_track", "parameters": {"name": "Piano"}}], "create_track command", commands)

    plan = match_mvp_utterance("신스 트랙 하나 만들어")
    check(plan is not None and plan.intents[0].fields["name"] == "Synth", "synth track ko")
    assert plan is not None
    check(compile_plan(plan, ConversationContext(), {"tracks": []}) == [{"type": "create_track", "parameters": {"name": "Synth"}}], "synth create_track")

    plan = match_mvp_utterance("create a synth track")
    check(plan is not None and plan.intents[0].fields["name"] == "Synth", "synth track en")

    plan = match_mvp_utterance("트랙 이름을 Dream Pad로 바꿔")
    check(plan is not None and plan.intents[0].type == "RenameTrack", "rename ko")
    assert plan is not None
    check(plan.intents[0].fields["name"] == "Dream Pad", "rename name", plan.to_dict())
    commands = compile_plan(plan, context, piano_state)
    check(commands == [{"type": "rename_track", "parameters": {"trackId": "track_piano", "name": "Dream Pad"}}], "rename command", commands)

    empty_project = {"tempo": 120.0, "timeSignature": {"numerator": 4, "denominator": 4}, "lengthSeconds": 0, "tracks": [], "sections": []}
    plan = match_mvp_utterance("Verse 8마디 만들어")
    check(plan is not None and plan.intents[0].type == "CreateSection", "verse section ko")
    assert plan is not None
    check(plan.intents[0].fields["sectionType"] == "verse", "verse type", plan.to_dict())
    check(plan.intents[0].fields["lengthBars"] == 8.0, "verse length", plan.to_dict())
    commands = compile_plan(plan, ConversationContext(), empty_project)
    check(commands[0]["type"] == "create_section", "create_section command", commands)
    check(commands[0]["parameters"]["start"] == {"bar": 1, "beat": 1, "tick": 0}, "verse starts at 1", commands[0])
    check(commands[0]["parameters"]["lengthBars"] == 8.0, "verse 8 bars", commands[0])

    plan = match_mvp_utterance("코러스 추가해")
    check(plan is not None and plan.intents[0].fields["sectionType"] == "chorus", "chorus add")
    assert plan is not None
    commands = compile_plan(plan, ConversationContext(), empty_project)
    check(commands[0]["parameters"].get("lengthBars") == 8.0, "chorus default 8 bars", commands[0])

    plan = match_mvp_utterance("create an 8-bar verse")
    check(plan is not None and plan.intents[0].type == "CreateSection", "verse en")

    sectioned = {
        "tempo": 120.0,
        "timeSignature": {"numerator": 4, "denominator": 4},
        "sections": [
            {"id": "section_v", "name": "Verse", "type": "verse", "startBar": 1, "lengthBars": 8, "startSeconds": 0, "endSeconds": 16}
        ],
        "tracks": [],
    }
    plan = match_mvp_utterance("verse를 16마디로 늘려")
    check(plan is not None and plan.intents[0].type == "UpdateSection", "resize verse")
    assert plan is not None
    commands = compile_plan(plan, ConversationContext(), sectioned)
    check(commands[0]["type"] == "update_section", "update_section command", commands)
    check(commands[0]["parameters"]["sectionId"] == "section_v", "resize target", commands[0])
    check(commands[0]["parameters"]["lengthBars"] == 16.0, "resize length", commands[0])

    plan = match_mvp_utterance("Create an 8-bar D major chord progression.")
    check(plan is not None, "progression matcher")
    assert plan is not None
    commands = compile_plan(plan, context, piano_state)
    check(len(commands) == 1, "one progression command", commands)
    check(commands[0]["type"] == "create_chord_progression", "progression type", commands)
    params = commands[0]["parameters"]
    check(params["key"] == "D" and params["mode"] == "major", "key/mode", params)
    check(params["bars"] == 8.0, "bars", params)
    check(params["progression"] == ["I", "V", "vi", "IV"], "default progression", params)
    check(params["trackId"] == "track_piano", "progression uses last track", params)

    plan = match_mvp_utterance("Create an 8-bar dream pop melody.")
    check(plan is not None, "dream pop melody matcher")
    assert plan is not None
    check(plan.intents[0].type == "CreateMidiPart", "midi part intent", plan.to_dict())
    check(plan.intents[0].fields["role"] == "melody", "midi part role", plan.to_dict())
    check(plan.intents[0].fields["style"] == "dream_pop", "midi part style", plan.to_dict())
    check(plan.intents[0].fields["bars"] == 8.0, "midi part bars", plan.to_dict())
    commands = compile_plan(plan, context, piano_state)
    check(commands[0]["type"] == "create_midi_part", "midi part command", commands)
    check(commands[0]["parameters"]["role"] == "melody", "midi part command role", commands[0])
    check("trackId" not in commands[0]["parameters"], "source-free part creates a new track", commands[0])

    for utterance in ("멜로디 만들어줘", "create a melody", "make me a melody"):
        plan = match_mvp_utterance(utterance)
        check(plan is not None, f"melody matcher missed {utterance!r}")
        assert plan is not None
        check(plan.intents[0].type == "CreateMidiPart", f"midi part for {utterance!r}", plan.to_dict())
        check(plan.intents[0].fields["role"] == "melody", f"melody role for {utterance!r}", plan.to_dict())
        check(plan.intents[0].fields["style"] == "dream_pop", f"default style for {utterance!r}", plan.to_dict())
        check("bars" not in plan.intents[0].fields, f"default bars omitted for {utterance!r}", plan.to_dict())

    plan = match_mvp_utterance("create a melody in bars 1-8")
    check(plan is not None, "melody bars 1-8")
    assert plan is not None
    check(plan.intents[0].fields.get("startBar") == 1, "melody startBar", plan.to_dict())
    check(plan.intents[0].fields.get("endBar") == 8, "melody endBar", plan.to_dict())
    commands = compile_plan(plan, ConversationContext(), empty_project)
    check(commands[0]["parameters"]["start"] == {"bar": 1, "beat": 1, "tick": 0}, "compiled start", commands[0])
    check(commands[0]["parameters"]["bars"] == 8.0, "compiled bars from 1-8", commands[0])

    plan = match_mvp_utterance("create a verse in bars 1-8")
    check(plan is not None and plan.intents[0].type == "CreateSection", "verse in bars 1-8")
    assert plan is not None
    check(plan.intents[0].fields.get("startBar") == 1, "verse startBar", plan.to_dict())
    check(plan.intents[0].fields.get("endBar") == 8, "verse endBar", plan.to_dict())
    commands = compile_plan(plan, ConversationContext(), empty_project)
    check(commands[0]["parameters"]["start"] == {"bar": 1, "beat": 1, "tick": 0}, "verse compiled start", commands[0])
    check(commands[0]["parameters"]["lengthBars"] == 8.0, "verse compiled length", commands[0])

    plan = match_mvp_utterance("마지막 4마디에 멜로디 만들어줘")
    check(plan is not None and plan.intents[0].type == "CreateMidiPart", "last 4 bars melody ko")
    assert plan is not None
    check(plan.intents[0].fields.get("lastBars") == 4.0, "lastBars field", plan.to_dict())
    commands = compile_plan(plan, ConversationContext(), empty_project)
    check(commands[0]["parameters"]["start"] == {"bar": 1, "beat": 1, "tick": 0}, "empty lastBars starts at 1", commands[0])
    check(commands[0]["parameters"]["bars"] == 4.0, "lastBars duration", commands[0])

    plan = match_mvp_utterance("Make it quieter.")
    check(plan is not None, "quieter matcher")
    assert plan is not None
    commands = compile_plan(plan, context, piano_state)
    check(commands[0]["type"] == "set_track_volume", "quieter compiles to volume", commands)
    check(commands[0]["parameters"]["trackId"] == "track_piano", "quieter target", commands)
    check(abs(commands[0]["parameters"]["volume"] - 0.5) < 1e-9, "quieter factor 0.5", commands)

    plan = match_mvp_utterance("Undo that.")
    check(plan is not None and plan.intents[0].type == "Undo", "undo matcher")
    assert plan is not None
    check(compile_plan(plan, context, piano_state) == [{"type": "undo"}], "undo command")

    drums_state = {
        "tempo": 120.0,
        "tracks": [
            {
                "id": "track_src",
                "name": "Guitar",
                "volume": 1.0,
                "items": [{"id": "item_src", "type": "midi"}],
            }
        ],
    }
    drums_context = ConversationContext(last_track_id="track_src", last_item_id="item_src")
    for utterance in ("Make drums that fit this.", "Generate a simple drum accompaniment."):
        plan = match_mvp_utterance(utterance)
        check(plan is not None, f"drums matcher missed {utterance!r}")
        assert plan is not None
        check(plan.intents[0].type == "CreateAccompaniment", "drums intent", plan.to_dict())
        check(plan.intents[0].fields["roles"] == ["drums"], "drums roles", plan.to_dict())
        commands = compile_plan(plan, drums_context, drums_state)
        check(commands[0]["type"] == "create_accompaniment", "drums command type", commands)
        check(commands[0]["parameters"]["roles"] == ["drums"], "drums command roles", commands)
        check(commands[0]["parameters"]["itemId"] == "item_src", "drums uses last item", commands)

    for utterance in (
        "Add a simple bass that follows this but stays out of the way.",
        "Add a bassline.",
    ):
        plan = match_mvp_utterance(utterance)
        check(plan is not None, f"bass matcher missed {utterance!r}")
        assert plan is not None
        check(plan.intents[0].fields["roles"] == ["bass"], "bass roles", plan.to_dict())
        commands = compile_plan(plan, drums_context, drums_state)
        check(commands[0]["parameters"]["roles"] == ["bass"], "bass command roles", commands)

    plan = match_mvp_utterance("Give me drums and bass for this.")
    check(plan is not None, "drums+bass matcher")
    assert plan is not None
    check(plan.intents[0].fields["roles"] == ["drums", "bass"], "drums+bass roles", plan.to_dict())
    commands = compile_plan(plan, drums_context, drums_state)
    check(commands[0]["parameters"]["roles"] == ["drums", "bass"], "drums+bass command", commands)

    arr_state = {
        "tempo": 120.0,
        "tracks": [
            {
                "id": "track_src",
                "name": "Piano",
                "volume": 1.0,
                "items": [{"id": "item_src", "type": "midi"}],
            }
        ],
        "sections": [
            {"id": "section_v", "name": "Verse", "type": "verse", "startSeconds": 0.0, "lengthBars": 8},
            {"id": "section_c1", "name": "Chorus 1", "type": "chorus", "startSeconds": 16.0, "lengthBars": 8},
            {"id": "section_c2", "name": "Chorus 2", "type": "chorus", "startSeconds": 32.0, "lengthBars": 8},
        ],
    }
    arr_context = ConversationContext(last_section_id="section_c1")

    plan = match_mvp_utterance("Make the second chorus bigger.")
    check(plan is not None, "bigger matcher")
    assert plan is not None
    check(plan.intents[0].type == "IncreaseSectionEnergy", "bigger intent", plan.to_dict())
    check(plan.intents[0].fields["sectionType"] == "chorus", "bigger section type", plan.to_dict())
    check(plan.intents[0].fields["occurrence"] == 2, "bigger occurrence", plan.to_dict())
    commands = compile_plan(plan, arr_context, arr_state)
    check(commands[0]["type"] == "transform_section", "bigger command type", commands)
    check(commands[0]["parameters"]["transform"] == "increase_energy", "bigger transform", commands)
    check(commands[0]["parameters"]["sectionType"] == "chorus", "bigger sectionType", commands)
    check(commands[0]["parameters"]["occurrence"] == 2, "bigger occurrence param", commands)

    plan = match_mvp_utterance("Make the chorus bigger.")
    check(plan is not None, "chorus bigger matcher")
    assert plan is not None
    commands = compile_plan(plan, arr_context, arr_state)
    check(commands[0]["parameters"]["sectionId"] == "section_c2", "unspecified chorus is last", commands)

    plan = match_mvp_utterance("Duplicate the verse with variation.")
    check(plan is not None and plan.intents[0].type == "DuplicateWithVariation", "duplicate matcher")
    assert plan is not None
    commands = compile_plan(plan, arr_context, arr_state)
    check(commands[0]["parameters"]["transform"] == "duplicate_with_variation", "duplicate transform", commands)

    plan = match_mvp_utterance("Add a layer in the chorus.")
    check(plan is not None and plan.intents[0].type == "AddLayer", "add layer matcher")
    plan = match_mvp_utterance("Remove the extra layer from the chorus.")
    check(plan is not None and plan.intents[0].type == "RemoveLayer", "remove layer matcher")
    plan = match_mvp_utterance("Add a transition into the chorus.")
    check(plan is not None and plan.intents[0].type == "AddTransition", "transition matcher")
    assert plan is not None
    commands = compile_plan(plan, arr_context, arr_state)
    check(commands[0]["parameters"]["transform"] == "add_transition", "transition transform", commands)

    check(match_mvp_utterance("synthesize a custom tape delay") is None, "unknown utterance")

    undo_plan = match_mvp_utterance("Undo that.")
    assert undo_plan is not None
    try:
        compile_plan(undo_plan, ConversationContext(), {"tracks": []})
    except UnsupportedIntent:
        fail("undo should not need a track")

    quieter = match_mvp_utterance("Make it quieter.")
    assert quieter is not None
    try:
        compile_plan(quieter, ConversationContext(), {"tracks": []})
        fail("MakeQuieter without context should fail")
    except UnsupportedIntent as exc:
        check(exc.code == "COMPILE_ERROR", "compile error code", exc.code)

    try:
        parse_production_plan('{"intents":[{"type":"shell","command":"rm -rf /"}]}')
        fail("shell intent must be rejected")
    except UnsupportedIntent as exc:
        check(exc.code == "INVALID_PLAN", "shell rejection code")

    try:
        parse_production_plan('{"intents":[{"type":"InsertGeneratedFX","jsfx":"desc:1=gain"}]}')
        fail("raw FX/DSP source fields must be rejected")
    except UnsupportedIntent:
        pass

    plan = match_mvp_utterance("Create a dark unstable tape delay.")
    check(plan is not None, "dark tape delay matcher")
    assert plan is not None
    check(plan.intents[0].type == "InsertGeneratedFX", "dark tape intent", plan.to_dict())
    check(plan.intents[0].fields.get("intent") == "dark_tape_delay", "dark tape intent name", plan.to_dict())
    commands = compile_plan(plan, context, piano_state)
    check(commands[0]["type"] == "insert_generated_fx", "dark tape command", commands)
    check(commands[0]["parameters"]["trackId"] == "track_piano", "dark tape track", commands)
    check(commands[0]["parameters"]["intent"] == "dark_tape_delay", "dark tape compiled intent", commands)

    plan = match_mvp_utterance("Increase instability.")
    check(plan is not None, "increase instability matcher")
    assert plan is not None
    check(plan.intents[0].type == "SetEffectMacro", "macro intent", plan.to_dict())
    check(plan.intents[0].fields.get("macro") == "Instability", "macro name", plan.to_dict())
    commands = compile_plan(plan, context, piano_state)
    check(commands[0]["type"] == "set_effect_macro", "macro command", commands)
    check(commands[0]["parameters"]["macro"] == "Instability", "macro compiled", commands)

    for utterance in (
        "Whenever the kick hits, make the guitar temporarily darker.",
        "Darken the guitar briefly whenever the kick hits.",
    ):
        plan = match_mvp_utterance(utterance)
        check(plan is not None, f"matcher missed kick darken: {utterance!r}")
        assert plan is not None
        check(plan.intents[0].type == "InsertReactiveFX", "kick darken intent", plan.to_dict())
        check(plan.intents[0].fields.get("intent") == "darken_on_kick", "kick darken intent name", plan.to_dict())
        check(plan.intents[0].fields.get("target") == "guitar", "kick darken target", plan.to_dict())
        check(plan.intents[0].fields.get("source") == "kick", "kick darken source", plan.to_dict())
        commands = compile_plan(plan, context, piano_state)
        check(commands[0]["type"] == "insert_generated_fx", "kick darken command", commands)
        check(commands[0]["parameters"]["trackId"] == "track_guitar", "kick darken guitar track", commands)
        check(commands[0]["parameters"]["sourceTrackId"] == "track_kick", "kick darken source track", commands)
        check(commands[0]["parameters"]["intent"] == "darken_on_kick", "kick darken compiled intent", commands)

    check(match_mvp_utterance("Check whether REAPER is connected.") is None, "connectivity is not a Phase 7 matcher")
    check(match_mvp_utterance("Work this up.") is None, "work this up is not a Phase 7 matcher")
    check(
        match_mvp_utterance(
            "Work this up: add drums and bass that fit this, make the guitar dreamy and distant, then verify."
        )
        is None,
        "canonical workflow is not a Phase 7 matcher",
    )
    check(match_mvp_utterance("Show me a plan to work this up.") is None, "workflow inspect is not a Phase 7 matcher")
    check(match_mvp_utterance("Make drums that fit this.") is not None, "drums-only still matches")
    check(match_mvp_utterance("Make this guitar dreamy and distant.") is not None, "dreamy-distant still matches")
    check(match_mvp_utterance("create an 8-bar dream pop verse") is not None, "dream-pop verse still matches")

    try:
        parse_production_plan('{"intents":[{"type":"create_track","name":"Piano"}]}')
        fail("Command IR type names must not pass as Production IR")
    except UnsupportedIntent:
        pass

    fenced = parse_production_plan(
        "```json\n{\"plan\":\"tempo\",\"intents\":[{\"type\":\"SetTempo\",\"bpm\":92}]}\n```"
    )
    check(fenced.intents[0].type == "SetTempo", "markdown fence stripped")

    provider = MockLlmProvider()
    planned = plan_utterance(
        "Create a piano track.",
        ConversationContext(),
        {"tempo": 120, "tracks": []},
        provider=provider,
    )
    check(planned.intents[0].type == "CreateTrack", "mock LLM piano", planned.to_dict())

    planned = plan_utterance(
        "Make it quieter.",
        context,
        piano_state,
        provider=provider,
    )
    commands = compile_plan(planned, context, piano_state)
    check(commands[0]["parameters"]["volume"] == 0.5, "mock quieter volume", commands)

    planned = plan_utterance(
        "Make drums that fit this.",
        drums_context,
        drums_state,
        provider=provider,
    )
    check(planned.intents[0].type == "CreateAccompaniment", "mock LLM drums", planned.to_dict())
    commands = compile_plan(planned, drums_context, drums_state)
    check(commands[0]["type"] == "create_accompaniment", "mock drums command", commands)

    planned = plan_utterance(
        "Give me drums and bass for this.",
        drums_context,
        drums_state,
        provider=provider,
    )
    check(planned.intents[0].fields["roles"] == ["drums", "bass"], "mock LLM drums+bass", planned.to_dict())

    planned = plan_utterance(
        "Make the second chorus bigger.",
        arr_context,
        arr_state,
        provider=provider,
    )
    check(planned.intents[0].type == "IncreaseSectionEnergy", "mock LLM bigger", planned.to_dict())
    commands = compile_plan(planned, arr_context, arr_state)
    check(commands[0]["type"] == "transform_section", "mock bigger command", commands)

    mix_state = {
        "tempo": 120.0,
        "tracks": [
            {"id": "track_g", "name": "Guitar", "volume": 1.0, "pan": 0.0, "items": []},
            {"id": "track_b", "name": "Bass", "volume": 1.0, "pan": 0.0, "items": []},
            {"id": "track_d", "name": "Drums", "volume": 1.0, "pan": 0.0, "items": []},
            {"id": "track_v", "name": "Vocal", "volume": 1.0, "pan": 0.0, "items": []},
        ],
    }
    mix_context = ConversationContext(last_track_id="track_g")

    plan = match_mvp_utterance("The guitar is too forward. Move it back slightly.")
    check(plan is not None, "too-forward matcher")
    assert plan is not None
    check(plan.intents[0].type == "MoveInstrumentBackward", "backward intent", plan.to_dict())
    check(plan.intents[0].fields["target"] == "guitar", "backward target", plan.to_dict())
    check(plan.intents[0].fields["amount"] == 0.35, "slight amount", plan.to_dict())
    commands = compile_plan(plan, mix_context, mix_state)
    check(commands[0]["type"] == "apply_mix", "backward command type", commands)
    check(commands[0]["parameters"]["intent"] == "move_backward", "backward mix intent", commands)
    check(commands[0]["parameters"]["trackId"] == "track_g", "backward resolved guitar", commands)

    plan = match_mvp_utterance("Push this guitar backward.")
    check(plan is not None and plan.intents[0].type == "MoveInstrumentBackward", "push backward matcher")

    plan = match_mvp_utterance("The vocal needs more clarity.")
    check(plan is not None, "clarity matcher")
    assert plan is not None
    commands = compile_plan(plan, mix_context, mix_state)
    check(commands[0]["parameters"]["intent"] == "increase_clarity", "clarity intent", commands)
    check(commands[0]["parameters"]["trackId"] == "track_v", "clarity vocal", commands)

    plan = match_mvp_utterance("The bass and kick are fighting.")
    check(plan is not None, "masking matcher")
    assert plan is not None
    check(plan.intents[0].type == "ReduceMasking", "masking intent", plan.to_dict())
    commands = compile_plan(plan, mix_context, mix_state)
    check(commands[0]["parameters"]["intent"] == "reduce_masking", "masking command", commands)
    check(commands[0]["parameters"]["trackId"] == "track_b", "masking bass", commands)

    plan = match_mvp_utterance("Make the guitar quieter.")
    check(plan is not None, "named quieter matcher")
    assert plan is not None
    commands = compile_plan(plan, mix_context, mix_state)
    check(commands[0]["type"] == "set_track_volume", "named quieter still volume", commands)
    check(commands[0]["parameters"]["trackId"] == "track_g", "named quieter guitar", commands)

    plan = match_mvp_utterance("Pan the guitar left.")
    check(plan is not None, "pan matcher")
    assert plan is not None
    commands = compile_plan(plan, mix_context, mix_state)
    check(commands[0]["parameters"]["pan"] == -0.45, "pan left", commands)

    plan = match_mvp_utterance("Add reverb to the guitar.")
    check(plan is not None and plan.intents[0].type == "SetReverb", "reverb matcher")
    plan = match_mvp_utterance("Compress the vocal.")
    check(plan is not None and plan.intents[0].type == "CompressTrack", "compress matcher")
    plan = match_mvp_utterance("Balance the tracks.")
    check(plan is not None and plan.intents[0].type == "BalanceTracks", "balance matcher")
    assert plan is not None
    commands = compile_plan(plan, mix_context, mix_state)
    check(commands[0]["parameters"]["intent"] == "balance", "balance command", commands)
    check("trackId" not in commands[0]["parameters"], "balance all tracks", commands)

    planned = plan_utterance(
        "The guitar is too forward. Move it back slightly.",
        mix_context,
        mix_state,
        provider=provider,
    )
    check(planned.intents[0].type == "MoveInstrumentBackward", "mock LLM mix backward", planned.to_dict())

    plan = match_mvp_utterance("Make this guitar more dreamy and washed out.")
    check(plan is not None, "dreamy matcher")
    assert plan is not None
    check(plan.intents[0].type == "MakeDreamier", "dreamy intent", plan.to_dict())
    commands = compile_plan(plan, mix_context, mix_state)
    check(commands[0]["type"] == "apply_sound", "dreamy command type", commands)
    check(commands[0]["parameters"]["intent"] == "make_dreamier", "dreamy sound intent", commands)
    check(commands[0]["parameters"]["trackId"] == "track_g", "dreamy guitar", commands)

    plan = match_mvp_utterance("Make this guitar dreamy and distant.")
    check(plan is not None, "dreamy distant matcher")
    assert plan is not None
    check(len(plan.intents) == 2, "dreamy distant two intents", plan.to_dict())
    check(plan.intents[0].type == "MakeDreamier", "dreamy first", plan.to_dict())
    check(plan.intents[1].type == "MoveInstrumentBackward", "distant mix second", plan.to_dict())
    commands = compile_plan(plan, mix_context, mix_state)
    check(commands[0]["type"] == "apply_sound", "dreamy distant sound", commands)
    check(commands[1]["type"] == "apply_mix", "dreamy distant mix", commands)
    check(commands[1]["parameters"]["intent"] == "move_backward", "distant still mix send", commands)

    plan = match_mvp_utterance("Add reverb to the guitar.")
    check(plan is not None and plan.intents[0].type == "SetReverb", "add reverb stays mix")
    plan = match_mvp_utterance("Increase reverb on the guitar.")
    check(plan is not None and plan.intents[0].type == "IncreaseReverb", "increase reverb is sound")
    commands = compile_plan(plan, mix_context, mix_state)
    check(commands[0]["type"] == "apply_sound", "increase reverb command", commands)

    plan = match_mvp_utterance("Add more distortion to the guitar.")
    check(plan is not None and plan.intents[0].type == "IncreaseDistortion", "distortion matcher")
    plan = match_mvp_utterance("Make this guitar sound like a telephone.")
    check(plan is not None and plan.intents[0].type == "CreateTelephoneEffect", "telephone matcher")
    plan = match_mvp_utterance("Give the vocal a telephone effect.")
    check(plan is not None and plan.intents[0].fields["target"] == "vocal", "telephone vocal")

    copy_state = {
        "tempo": 120.0,
        "tracks": [
            {"id": "track_g1", "name": "Guitar 1", "volume": 1.0, "pan": 0.0, "items": []},
            {"id": "track_g2", "name": "Guitar 2", "volume": 1.0, "pan": 0.0, "items": []},
        ],
    }
    copy_context = ConversationContext()
    plan = match_mvp_utterance("Copy the effect chain from Guitar 1 to Guitar 2.")
    check(plan is not None and plan.intents[0].type == "CopyFxChain", "copy fx matcher")
    assert plan is not None
    commands = compile_plan(plan, copy_context, copy_state)
    check(commands[0]["type"] == "apply_sound", "copy command type", commands)
    check(commands[0]["parameters"]["intent"] == "copy_fx_chain", "copy intent", commands)
    check(commands[0]["parameters"]["sourceTrackId"] == "track_g1", "copy source", commands)
    check(commands[0]["parameters"]["trackId"] == "track_g2", "copy dest", commands)

    plan = match_mvp_utterance(
        "Copy the effect chain from Guitar 1 to Guitar 2, but add slightly more distortion."
    )
    check(plan is not None, "copy plus distortion matcher")
    assert plan is not None
    check(len(plan.intents) == 2, "copy plus distortion intents", plan.to_dict())
    check(plan.intents[1].type == "IncreaseDistortion", "copy dest distortion", plan.to_dict())

    planned = plan_utterance(
        "Make this guitar more dreamy and washed out.",
        mix_context,
        mix_state,
        provider=provider,
    )
    check(planned.intents[0].type == "MakeDreamier", "mock LLM dreamier", planned.to_dict())

    auto_state = {
        "tempo": 120.0,
        "tracks": [
            {"id": "track_g", "name": "Guitar", "volume": 1.0, "pan": 0.0, "items": []},
        ],
        "sections": [
            {
                "id": "section_chorus",
                "name": "Chorus",
                "type": "chorus",
                "startSeconds": 8.0,
                "startBar": 5,
                "lengthBars": 8,
            },
            {
                "id": "section_bridge",
                "name": "Bridge",
                "type": "bridge",
                "startSeconds": 24.0,
                "startBar": 13,
                "lengthBars": 8,
            },
        ],
    }
    auto_context = ConversationContext(last_track_id="track_g")

    plan = match_mvp_utterance("Increase reverb into the chorus.")
    check(plan is not None, "reverb into matcher")
    assert plan is not None
    check(plan.intents[0].type == "IncreaseReverbIntoSection", "reverb into intent", plan.to_dict())
    check(plan.intents[0].fields["sectionType"] == "chorus", "reverb into chorus", plan.to_dict())
    commands = compile_plan(plan, auto_context, auto_state)
    check(commands[0]["type"] == "apply_effect_automation", "reverb into command", commands)
    check(commands[0]["parameters"]["intent"] == "increase_reverb", "reverb into IR intent", commands)
    check(commands[0]["parameters"]["trackId"] == "track_g", "reverb into track", commands)
    check(commands[0]["parameters"]["sectionId"] == "section_chorus", "reverb into section", commands)

    plan = match_mvp_utterance("Increase the reverb gradually during the last 4 bars before the chorus.")
    check(plan is not None, "reverb before matcher")
    assert plan is not None
    check(plan.intents[0].fields.get("bars") == 4.0, "reverb before bars", plan.to_dict())
    commands = compile_plan(plan, auto_context, auto_state)
    check(commands[0]["parameters"]["bars"] == 4.0, "reverb before command bars", commands)

    plan = match_mvp_utterance("Make the delay feedback rise during the final two bars.")
    check(plan is not None, "feedback matcher")
    assert plan is not None
    check(plan.intents[0].type == "RiseDelayFeedback", "feedback intent", plan.to_dict())
    check(plan.intents[0].fields["bars"] == 2.0, "feedback bars", plan.to_dict())
    commands = compile_plan(plan, auto_context, auto_state)
    check(commands[0]["type"] == "apply_effect_automation", "feedback command", commands)
    check(commands[0]["parameters"]["intent"] == "rise_feedback", "feedback IR", commands)
    check("sectionId" not in commands[0]["parameters"], "feedback last bars has no section", commands)

    plan = match_mvp_utterance("Only use the effect in the bridge.")
    check(plan is not None, "only-in matcher")
    assert plan is not None
    check(plan.intents[0].type == "RestrictEffectToSection", "only-in intent", plan.to_dict())
    commands = compile_plan(plan, auto_context, auto_state)
    check(commands[0]["parameters"]["intent"] == "only_in_section", "only-in IR", commands)
    check(commands[0]["parameters"]["sectionId"] == "section_bridge", "only-in bridge", commands)

    planned = plan_utterance(
        "Increase reverb into the chorus.",
        auto_context,
        auto_state,
        provider=provider,
    )
    check(planned.intents[0].type == "IncreaseReverbIntoSection", "mock LLM automation", planned.to_dict())

    planned = plan_utterance(
        "Whenever the kick hits, make the guitar temporarily darker.",
        context,
        piano_state,
        provider=provider,
    )
    check(planned.intents[0].type == "InsertReactiveFX", "mock LLM kick darken", planned.to_dict())
    commands = compile_plan(planned, context, piano_state)
    check(commands[0]["type"] == "insert_generated_fx", "mock kick darken command", commands)
    check(commands[0]["parameters"]["sourceTrackId"] == "track_kick", "mock kick darken source", commands)
    check(commands[0]["parameters"]["trackId"] == "track_guitar", "mock kick darken target", commands)

    try:
        parse_production_plan('{"intents":[{"type":"SetTempo","bpm":0}]}')
        fail("bpm 0 must be invalid")
    except UnsupportedIntent:
        pass

    print("PASS: Phase 16 Production IR planner / compiler")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
