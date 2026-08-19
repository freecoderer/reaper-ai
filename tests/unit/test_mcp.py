#!/usr/bin/env python3
"""Unit tests for the thin MCP adapter. No REAPER required."""

from __future__ import annotations

import json
import os
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tests" / "unit"))

from agent.mcp.server import SERVER_VERSION, all_tools, dispatch_tool  # noqa: E402
from agent.mcp.tools_read import call_read  # noqa: E402
from agent.mcp.tools_write import WRITE_TOOLS, call_write  # noqa: E402
from agent.mcp.reaper_client import ReaperConfigError, reaper_host  # noqa: E402
from mcp_stdio_handshake import EXPECTED_TOOLS, run_handshake  # noqa: E402


def fail(message: str, payload: object | None = None) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    if payload is not None:
        print(json.dumps(payload, indent=2, ensure_ascii=False), file=sys.stderr)
    raise SystemExit(1)


def check(cond: bool, message: str, payload: object | None = None) -> None:
    if not cond:
        fail(message, payload)


def main() -> int:
    handle = tempfile.NamedTemporaryFile(prefix="reaper-ai-mcp-versions-", suffix=".json", delete=False)
    handle.close()
    os.environ["REAPER_AI_VERSIONS_PATH"] = handle.name
    names = {tool["name"] for tool in all_tools()}
    check(names == EXPECTED_TOOLS, "tool names", {"expected": sorted(EXPECTED_TOOLS), "got": sorted(names)})
    check(len(names) == 44, "exactly 44 tools", sorted(names))
    check(SERVER_VERSION == "0.32.0", "MCP version", SERVER_VERSION)
    check("analyze_mix" in names and "compare_mix" in names, "phase 22 mix tools", sorted(names))
    check("apply_master" in names, "phase 23 master tool", sorted(names))
    check("validate_dsp_graph" in names, "phase 24 dsp graph tool", sorted(names))
    check("insert_generated_fx" in names and "set_effect_macro" in names, "phase 25 generated fx tools", sorted(names))
    check("insert_reactive_fx" in names, "phase 26 reactive fx tool", sorted(names))
    check("plan_production_workflow" in names, "phase 27 inspect workflow tool", sorted(names))
    check("apply_production_workflow" in names, "phase 27 apply workflow tool", sorted(names))
    check("check_reaper" in names, "phase 28 connectivity tool", sorted(names))
    check("get_last_observation" in names, "phase 28 observation tool", sorted(names))
    check("list_plugin_allowlist" in names, "plugin allowlist read tool", sorted(names))
    check("install_plugin" in names, "plugin install write tool", sorted(names))
    check("melody_create" in names and "melody_simplify" in names and "melody_replace_range" in names, "first-sound melody tools", sorted(names))
    check("advise_project" in names, "advisor tool", sorted(names))
    check("apply_production_plan" in names, "production macro tool", sorted(names))
    check("apply_advice" in names, "apply_advice tool", sorted(names))
    check("capture_project_version" in names and "restore_project_version" in names, "version write tools", sorted(names))
    check("list_project_versions" in names and "diff_project_versions" in names, "version read tools", sorted(names))
    check("create_section" in names, "section create", sorted(names))
    check("update_section" in names, "section update", sorted(names))
    check("undo" in names and "redo" in names, "undo/redo tools", sorted(names))

    descriptions = {tool["name"]: str(tool.get("description") or "") for tool in WRITE_TOOLS}
    check(
        "source-conditioned" in descriptions["create_accompaniment"].lower(),
        "accompaniment description must say source-conditioned",
        descriptions["create_accompaniment"],
    )
    check(
        "melody" in descriptions["create_accompaniment"].lower(),
        "accompaniment description must forbid melody",
        descriptions["create_accompaniment"],
    )
    check("ReaScript" in descriptions["melody_create"], "melody_create mentions ReaScript", descriptions["melody_create"])

    calls: list[tuple[str, dict | None]] = []

    def fake_request(command_type: str, parameters: dict | None = None) -> dict:
        calls.append((command_type, parameters))
        if command_type == "ping":
            return {"success": True, "result": {"ok": True, "version": "0.18.0"}}
        if command_type == "analyze_mix":
            return {
                "success": True,
                "result": {
                    "ok": True,
                    "silent": False,
                    "scope": (parameters or {}).get("scope") or "entire",
                    "loudness": {"integratedLufs": -18.0},
                },
            }
        if command_type == "compare_mix":
            return {
                "success": True,
                "result": {
                    "ok": True,
                    "intent": (parameters or {}).get("intent") or "",
                    "intentPassed": True,
                    "delta": {"integratedLufs": 3.2},
                    "evidence": ["B is louder than A"],
                    "failures": [],
                },
            }
        if command_type == "apply_master":
            return {
                "success": True,
                "result": {
                    "ok": True,
                    "intent": (parameters or {}).get("intent") or "streaming",
                    "executed": not bool((parameters or {}).get("dryRun")),
                    "verified": True,
                    "intentPassed": True,
                    "before": {"loudness": {"integratedLufs": -22.0}},
                    "after": {"loudness": {"integratedLufs": -14.2}},
                },
            }
        if command_type == "validate_dsp_graph":
            return {
                "success": True,
                "result": {
                    "ok": True,
                    "emittedJsfx": False,
                    "nodeCount": 1,
                    "errors": [],
                    "warnings": [],
                },
            }
        if command_type == "insert_generated_fx":
            params = parameters or {}
            result = {
                "ok": True,
                "emittedJsfx": True,
                "trackId": params.get("trackId"),
                "fxId": "fx_gen",
                "sourceHash": "abc",
                "macros": [{"name": "Instability", "value": 0.5}],
            }
            if params.get("sourceTrackId"):
                result["sourceTrackId"] = params["sourceTrackId"]
                result["reactive"] = True
                result["sidechainCount"] = 1
                result["destChannel"] = 2
            return {"success": True, "result": result}
        if command_type == "set_effect_macro":
            return {
                "success": True,
                "result": {
                    "macro": (parameters or {}).get("macro"),
                    "value": 0.65,
                    "trackId": (parameters or {}).get("trackId"),
                },
            }
        if command_type == "get_plugin_allowlist":
            return {
                "success": True,
                "result": {
                    "exists": True,
                    "allowlistPath": "C:/fake/plugin-allowlist.json",
                    "inboxDir": "C:/fake/plugin-inbox",
                    "plugins": [{"id": "allowlist_passthrough", "inboxPresent": True, "visible": False}],
                },
            }
        if command_type == "install_plugin":
            return {
                "success": True,
                "result": {
                    "id": (parameters or {}).get("id"),
                    "dryRun": bool((parameters or {}).get("dryRun")),
                    "copied": not bool((parameters or {}).get("dryRun")),
                    "downloaded": False,
                    "undoable": False,
                },
            }
        if command_type == "get_project_snapshot":
            return {
                "success": True,
                "result": {
                    "kind": "ProjectSnapshot",
                    "readOnly": True,
                    "tracks": [
                        {"id": "track_a", "name": "asdf", "index": 0, "volume": 1.0, "items": []},
                        {"id": "track_b", "name": "asdf", "index": 1, "volume": 1.0, "items": []},
                        {"id": "track_s", "name": "Lead Synth", "index": 2, "volume": 1.0, "items": []},
                        {"id": "track_p", "name": "Piano", "index": 3, "volume": 1.0, "items": []},
                        {"id": "track_k", "name": "Kick", "index": 4, "volume": 1.0, "items": []},
                        {
                            "id": "track_g",
                            "name": "Guitar",
                            "index": 5,
                            "volume": 1.0,
                            "items": [{"id": "item_g", "kind": "midi", "noteCount": 4, "notes": [{"pitch": 60}]}],
                        },
                    ],
                    "sections": [],
                    "analysis": {
                        "sourceKind": "midi",
                        "itemId": "item_g",
                        "harmony": {
                            "key": {"root": "A", "mode": "minor", "confidence": 1.0},
                            "chords": [{"symbol": "Am"}],
                        },
                    },
                },
            }
        if command_type == "analyze_source":
            return {"success": True, "result": {"sourceKind": "midi", "bpm": 120}}
        if command_type == "transform_section":
            return {"success": True, "result": {"transform": parameters.get("transform") if parameters else None}}
        if command_type == "set_tempo":
            return {"success": True, "result": {"tempo": parameters.get("bpm") if parameters else None}}
        if command_type == "create_track":
            return {"success": True, "result": {"trackId": "track_1", "name": parameters.get("name")}}
        if command_type == "rename_track":
            return {"success": True, "result": {"trackId": parameters.get("trackId"), "name": parameters.get("name")}}
        if command_type == "set_track_volume":
            return {"success": True, "result": {"trackId": parameters.get("trackId"), "volume": parameters.get("volume")}}
        if command_type == "execute_transaction":
            return {"success": True, "result": {"instruction": parameters.get("instruction"), "results": []}}
        if command_type == "create_section":
            return {"success": True, "result": {"sectionId": "section_1", "name": parameters.get("name")}}
        if command_type == "update_section":
            return {"success": True, "result": {"sectionId": parameters.get("sectionId"), "name": parameters.get("name")}}
        if command_type == "create_chord_progression":
            return {"success": True, "result": {"key": parameters.get("key"), "progression": parameters.get("progression")}}
        if command_type == "create_midi_part":
            return {"success": True, "result": {"role": parameters.get("role"), "style": parameters.get("style") or "dream_pop", "noteCount": 8}}
        if command_type == "undo":
            return {"success": True, "result": {"label": "AI: Set tempo"}}
        return {"success": True, "result": {}}

    snap = call_read("get_project_snapshot", {"attachAnalysis": False}, fake_request)
    check(snap["kind"] == "ProjectSnapshot", "snapshot payload", snap)
    check(calls[0] == ("get_project_snapshot", {"attachAnalysis": False}), "snapshot command", calls)

    midi = call_read("analyze_selected_midi", {}, fake_request)
    check(midi["sourceKind"] == "midi", "midi analysis", midi)

    before = len(calls)
    advice = call_read("advise_project", {"question": "What key is this?"}, fake_request)
    check(advice.get("readOnly") is True and advice.get("mutated") is False, "advisor read-only", advice)
    check(any(row.get("kind") == "FACT" and "A minor" in str(row.get("text")) for row in advice.get("observations") or []), "advisor key FACT", advice)
    advice_types = [row[0] for row in calls[before:]]
    check(advice_types == ["get_project_snapshot"], "advisor only snapshots", calls[before:])
    check(all(row[0] not in {"create_midi_part", "apply_sound", "create_track"} for row in calls[before:]), "advisor must not write")

    def audio_request(command_type: str, parameters: dict | None = None) -> dict:
        return {"success": True, "result": {"sourceKind": "audio"}}

    try:
        call_read("analyze_selected_midi", {}, audio_request)
        fail("midi tool must reject audio")
    except RuntimeError:
        pass

    tempo = call_write("apply_project_settings", {"tempo_bpm": 105}, fake_request)
    check(tempo.get("tempo") == 105, "tempo result", tempo)
    check(any(row == ("set_tempo", {"bpm": 105.0}) for row in calls), "maps to set_tempo", calls)

    try:
        call_write("apply_project_settings", {"tempo_bpm": 105, "time_signature": "3/4"}, fake_request)
        fail("time_signature must be a capability gap")
    except RuntimeError as exc:
        check("CAPABILITY_GAP" in str(exc), "time_signature gap prefix", str(exc))
        check("computer-use" in str(exc).lower() or "piano-roll" in str(exc).lower(), "no GUI fallback", str(exc))

    created = call_write("create_track", {"name": "Synth"}, fake_request)
    check(created.get("name") == "Synth", "create_track", created)

    renamed = call_write("update_track", {"trackId": "track_abc", "name": "Pad"}, fake_request)
    check(renamed.get("name") == "Pad", "rename via update_track", renamed)
    check(any(row[0] == "rename_track" for row in calls), "single-field rename", calls)

    calls.clear()
    call_write("update_track", {"trackId": "track_abc", "name": "Pad", "volume": 0.8}, fake_request)
    check(len(calls) == 1 and calls[0][0] == "execute_transaction", "multi-field update is one transaction", calls)
    nested = (calls[0][1] or {}).get("commands") or []
    check(len(nested) == 2, "rename + volume nested", nested)

    try:
        call_write("update_track", {"trackId": "track_abc", "mute": True}, fake_request)
        fail("mute must be a capability gap")
    except RuntimeError as exc:
        check("CAPABILITY_GAP" in str(exc), "mute gap", str(exc))

    section = call_write(
        "create_section",
        {"name": "Verse", "type": "verse", "lengthBars": 8},
        fake_request,
    )
    check(section.get("name") == "Verse", "create_section", section)
    section_call = next(row for row in calls if row[0] == "create_section")
    params = section_call[1] or {}
    check(params.get("lengthBars") == 8.0, "section lengthBars", params)
    check(params.get("start") == {"bar": 1, "beat": 1, "tick": 0}, "section default start", params)

    hit = call_read("resolve_target", {"query": "두 번째 asdf"}, fake_request)
    check(hit.get("trackId") == "track_b", "second asdf", hit)
    synth = call_read("resolve_target", {"query": "last synth"}, fake_request)
    check(synth.get("trackId") == "track_s", "last synth is not piano", synth)
    try:
        call_read("resolve_target", {"query": "asdf"}, fake_request)
        fail("duplicate asdf must be ambiguous")
    except RuntimeError as exc:
        check("Ambiguous" in str(exc) or "occurrence" in str(exc).lower(), "ask when ambiguous", str(exc))

    musical = call_read("resolve_musical_context", {}, fake_request)
    check(musical.get("key") == "A" and musical.get("kind") == "FACT", "midi harmony is FACT", musical)
    explicit = call_read("resolve_musical_context", {"key": "D", "attachAnalysis": False}, fake_request)
    check(explicit.get("key") == "D" and explicit.get("kind") == "FACT", "explicit key wins", explicit)

    calls.clear()
    by_name = call_write("update_track", {"target": "두 번째 asdf", "volume": 0.4}, fake_request)
    check(by_name.get("trackId") == "track_b", "update_track target", by_name)
    check(any(row[0] == "set_track_volume" and (row[1] or {}).get("trackId") == "track_b" for row in calls), "resolved volume", calls)

    calls.clear()
    resized = call_write(
        "update_section",
        {"sectionId": "section_1", "name": "Dream Verse", "lengthBars": 16},
        fake_request,
    )
    check(resized.get("name") == "Dream Verse", "update_section rename", resized)
    update_call = next(row for row in calls if row[0] == "update_section")
    check((update_call[1] or {}).get("lengthBars") == 16.0, "update_section lengthBars", update_call)

    calls.clear()
    part_range = call_write(
        "create_midi_part",
        {"role": "melody", "startBar": 1, "endBar": 8},
        fake_request,
    )
    check(part_range.get("role") == "melody", "ranged midi part", part_range)
    part_call = next(row for row in calls if row[0] == "create_midi_part")
    part_params = part_call[1] or {}
    check(part_params.get("start") == {"bar": 1, "beat": 1, "tick": 0}, "midi part bars 1-8 start", part_params)
    check(part_params.get("bars") == 8.0, "midi part bars 1-8 duration", part_params)

    calls.clear()
    chords_range = call_write(
        "create_chord_progression",
        {"key": "A", "startBar": 1, "endBar": 8},
        fake_request,
    )
    check(chords_range.get("key") == "A", "ranged chords", chords_range)
    chord_call = next(row for row in calls if row[0] == "create_chord_progression")
    chord_params = chord_call[1] or {}
    check(chord_params.get("start") == {"bar": 1, "beat": 1, "tick": 0}, "chords bars 1-8 start", chord_params)
    check(chord_params.get("bars") == 8.0, "chords bars 1-8 duration", chord_params)

    chords = call_write("create_chord_progression", {"key": "A", "bars": 8}, fake_request)
    check(chords.get("progression") == ["I", "V", "vi", "IV"], "default progression", chords)

    try:
        call_write("create_accompaniment", {"roles": ["melody"]}, fake_request)
        fail("melody accompaniment must be a capability gap")
    except RuntimeError as exc:
        check("CAPABILITY_GAP" in str(exc), "melody gap", str(exc))
        check("source-conditioned" in str(exc).lower(), "melody gap explains source-conditioned", str(exc))
        check("create_midi_part" in str(exc), "melody gap points at create_midi_part", str(exc))

    part = call_write("create_midi_part", {"role": "melody", "style": "dream_pop", "bars": 8}, fake_request)
    check(part.get("role") == "melody", "create_midi_part role", part)
    check(any(row[0] == "create_midi_part" for row in calls), "maps to create_midi_part", calls)

    drums = call_write("create_accompaniment", {"roles": ["drums"], "trackId": "track_src"}, fake_request)
    check(isinstance(drums, dict), "drums accompaniment still maps", drums)

    try:
        call_write("apply_production_plan", {"macro": "dream_pop_verse", "intents": [{"type": "SetTempo", "bpm": 100}]}, fake_request)
        fail("macro and intents together must fail")
    except RuntimeError as exc:
        check("not both" in str(exc), "xor error", str(exc))

    try:
        call_write("apply_production_plan", {}, fake_request)
        fail("missing macro and intents must fail")
    except RuntimeError as exc:
        check("requires macro" in str(exc), "missing plan error", str(exc))

    before = len(calls)
    dry = call_write("apply_production_plan", {"macro": "dream_pop_verse", "dryRun": True}, fake_request)
    check(dry.get("applied") is False, "dryRun not applied", dry)
    check(isinstance(dry.get("stages"), list) and dry["stages"], "dryRun stages", dry)
    dry_types = [row[0] for row in calls[before:]]
    check(dry_types == ["get_project_snapshot"], "dryRun only snapshots", calls[before:])
    sound = next(command for command in dry.get("commands") or [] if command.get("type") == "apply_sound")
    check(sound.get("parameters", {}).get("target") == "Dream Pad", "dryRun sound target", sound)

    before = len(calls)
    applied = call_write("apply_production_plan", {"macro": "dream_pop_verse"}, fake_request)
    check(applied.get("applied") is True, "macro applied", applied)
    applied_types = [row[0] for row in calls[before:]]
    check(applied_types[0] == "get_project_snapshot", "apply reads snapshot first", applied_types)
    check("execute_transaction" in applied_types, "macro uses one transaction", applied_types)
    check("create_section" not in applied_types, "create_section is nested, not a top-level tool", applied_types)
    tx = next(row for row in calls[before:] if row[0] == "execute_transaction")
    nested = (tx[1] or {}).get("commands") or []
    nested_types = [item.get("type") for item in nested]
    check(nested_types[0] == "create_section", "nested section first", nested_types)
    check(nested_types.count("create_midi_part") == 2, "nested pad and melody", nested_types)
    check("apply_sound" in nested_types and "apply_mix" in nested_types, "nested mix/sound", nested_types)
    check(len(nested) <= 32, "under 32-command cap", nested)

    try:
        call_write("apply_advice", {"intents": [{"type": "MakeQuieter", "target": "Lead Synth", "factor": 0.5}], "question": "analyze"}, fake_request)
        fail("apply_advice intents and question together must fail")
    except RuntimeError as exc:
        check("not both" in str(exc), "apply_advice xor", str(exc))

    try:
        call_write("apply_advice", {}, fake_request)
        fail("missing apply_advice payload must fail")
    except RuntimeError as exc:
        check("requires suggestion" in str(exc) or "intents" in str(exc).lower(), "apply_advice missing", str(exc))

    before = len(calls)
    advice_dry = call_write(
        "apply_advice",
        {"intents": [{"type": "MakeQuieter", "target": "Lead Synth", "factor": 0.5}], "dryRun": True},
        fake_request,
    )
    check(advice_dry.get("applied") is False, "apply_advice dryRun not applied", advice_dry)
    check(advice_dry.get("verification", {}).get("applied") is False, "dryRun verification", advice_dry)
    dry_types = [row[0] for row in calls[before:]]
    check(dry_types == ["get_project_snapshot"], "apply_advice dryRun only snapshots", dry_types)

    before = len(calls)
    advice_apply = call_write(
        "apply_advice",
        {
            "intents": [
                {"type": "MakeQuieter", "target": "Lead Synth", "factor": 0.5},
                {"type": "MakeQuieter", "target": "Piano", "factor": 0.5},
            ]
        },
        fake_request,
    )
    check(advice_apply.get("applied") is True, "apply_advice applied", advice_apply)
    check(isinstance(advice_apply.get("verification"), dict), "apply_advice verification", advice_apply)
    applied_types = [row[0] for row in calls[before:]]
    check(applied_types[0] == "get_project_snapshot", "apply_advice reads before", applied_types)
    check("execute_transaction" in applied_types, "apply_advice uses one transaction for two commands", applied_types)
    check(applied_types[-1] == "get_project_snapshot", "apply_advice reads after", applied_types)

    captured = call_write("capture_project_version", {"name": "A", "notes": "mcp unit"}, fake_request)
    check(captured.get("mutated") is False, "capture not a REAPER mutation", captured)
    listed = call_read("list_project_versions", {}, fake_request)
    check(any(row.get("name") == "A" for row in listed.get("versions") or []), "list captured A", listed)

    arranged = call_write("apply_arrangement", {"transform": "increase_energy", "sectionType": "chorus"}, fake_request)
    check(arranged["transform"] == "increase_energy", "arrangement maps to transform_section", arranged)

    mix = call_read("analyze_mix", {"scope": "section", "sectionType": "chorus"}, fake_request)
    check(mix.get("ok") is True, "analyze_mix maps", mix)
    mix_call = next(row for row in calls if row[0] == "analyze_mix")
    check((mix_call[1] or {}).get("sectionType") == "chorus", "analyze_mix sectionType", mix_call)

    compared = call_read(
        "compare_mix",
        {"a": {"sectionType": "verse"}, "b": {"sectionType": "chorus"}, "intent": "bigger"},
        fake_request,
    )
    check(compared.get("intentPassed") is True, "compare_mix maps", compared)
    cmp_call = next(row for row in calls if row[0] == "compare_mix")
    check((cmp_call[1] or {}).get("intent") == "bigger", "compare_mix intent", cmp_call)
    check(((cmp_call[1] or {}).get("a") or {}).get("sectionType") == "verse", "compare_mix a", cmp_call)

    before_master = len(calls)
    try:
        call_write(
            "apply_master",
            {"intent": "streaming", "keepDynamic": True, "scope": "entire"},
            fake_request,
        )
        fail("apply_master without confirm must fail")
    except RuntimeError as exc:
        check("CONFIRM_REQUIRED" in str(exc), "apply_master confirm prefix", str(exc))
    check(len(calls) == before_master, "apply_master without confirm does not write", calls[before_master:])

    dry_master = call_write(
        "apply_master",
        {"intent": "streaming", "keepDynamic": True, "scope": "entire", "dryRun": True},
        fake_request,
    )
    check(dry_master.get("ok") is True, "apply_master dryRun without confirm", dry_master)
    check(dry_master.get("executed") is False, "apply_master dryRun not executed", dry_master)

    mastered = call_write(
        "apply_master",
        {"intent": "streaming", "keepDynamic": True, "scope": "entire", "confirm": True},
        fake_request,
    )
    check(mastered.get("intentPassed") is True, "apply_master maps", mastered)
    master_call = next(row for row in calls if row[0] == "apply_master")
    check((master_call[1] or {}).get("intent") == "streaming", "apply_master intent", master_call)
    check((master_call[1] or {}).get("keepDynamic") is True, "apply_master keepDynamic", master_call)

    graph = {
        "type": "effect_graph",
        "name": "Gain",
        "version": 1,
        "nodes": [{"id": "gain_1", "type": "gain", "parameters": {"gainDb": 0}}],
        "connections": [["input", "gain_1"], ["gain_1", "output"]],
    }
    validated = call_read("validate_dsp_graph", {"graph": graph}, fake_request)
    check(validated.get("ok") is True, "validate_dsp_graph maps", validated)
    check(validated.get("emittedJsfx") is False, "validate_dsp_graph never emits JSFX", validated)
    dsp_call = next(row for row in calls if row[0] == "validate_dsp_graph")
    check(((dsp_call[1] or {}).get("graph") or {}).get("name") == "Gain", "validate_dsp_graph graph", dsp_call)

    generated = call_write("insert_generated_fx", {"intent": "dark_tape_delay"}, fake_request)
    check(generated.get("emittedJsfx") is True, "insert_generated_fx maps", generated)
    gen_call = next(row for row in calls if row[0] == "insert_generated_fx")
    check((gen_call[1] or {}).get("intent") == "dark_tape_delay", "insert_generated_fx intent", gen_call)
    check(str((gen_call[1] or {}).get("trackId") or "").startswith("track_"), "insert_generated_fx track", gen_call)

    reactive = call_write("insert_reactive_fx", {"target": "guitar", "source": "kick"}, fake_request)
    check(reactive.get("sourceTrackId") == "track_k", "insert_reactive_fx maps source", reactive)
    check(reactive.get("reactive") is True, "insert_reactive_fx reactive flag", reactive)
    react_call = next(
        row
        for row in reversed(calls)
        if row[0] == "insert_generated_fx" and (row[1] or {}).get("sourceTrackId")
    )
    check((react_call[1] or {}).get("intent") == "darken_on_kick", "insert_reactive_fx intent", react_call)
    check((react_call[1] or {}).get("trackId") == "track_g", "insert_reactive_fx guitar", react_call)
    check((react_call[1] or {}).get("sourceTrackId") == "track_k", "insert_reactive_fx kick", react_call)
    check("@sample" not in json.dumps(reactive) and "desc:" not in json.dumps(reactive), "reactive result has no JSFX", reactive)

    sourced = call_write(
        "insert_generated_fx",
        {"intent": "darken_on_kick", "target": "guitar", "source": "kick"},
        fake_request,
    )
    check(sourced.get("sourceTrackId") == "track_k", "insert_generated_fx echoes sourceTrackId", sourced)

    macroed = call_write("set_effect_macro", {"macro": "Instability", "amount": 0.15}, fake_request)
    check(macroed.get("macro") == "Instability", "set_effect_macro maps", macroed)
    macro_call = next(row for row in calls if row[0] == "set_effect_macro")
    check((macro_call[1] or {}).get("macro") == "Instability", "set_effect_macro macro", macro_call)

    try:
        call_write(
            "apply_production_workflow",
            {
                "workflow": "work_this_up",
                "intents": [{"type": "MakeQuieter", "target": "guitar", "factor": 0.5}],
            },
            fake_request,
        )
        fail("workflow and intents together must fail")
    except RuntimeError as exc:
        check("not both" in str(exc).lower(), "workflow xor", str(exc))

    calls.clear()
    planned = call_read("plan_production_workflow", {}, fake_request)
    check(planned.get("workflow") == "work_this_up", "plan named workflow", planned)
    check(planned.get("ready") is True, "plan ready with guitar+midi", planned)
    check(planned.get("applied") is False and planned.get("readOnly") is True, "plan is inspect-only", planned)
    check(planned.get("mutated") is False, "plan does not mutate", planned)
    check(planned.get("goal") and planned.get("steps") and planned.get("risk"), "plan envelope", planned)
    plan_types = [row[0] for row in calls]
    check(plan_types == ["get_project_snapshot"], "plan only snapshots", calls)
    cmd_types = [row.get("type") for row in planned.get("commands") or []]
    check("create_section" in cmd_types, "plan compiles verse", cmd_types)
    check("create_accompaniment" in cmd_types, "plan compiles drums/bass", cmd_types)
    check("apply_sound" in cmd_types and "apply_mix" in cmd_types, "plan compiles sound/mix", cmd_types)

    calls.clear()
    wf_dry = call_write("apply_production_workflow", {"dryRun": True}, fake_request)
    check(wf_dry.get("applied") is False, "workflow dryRun not applied", wf_dry)
    check(wf_dry.get("readOnly") is True, "workflow dryRun readOnly", wf_dry)
    dry_types = [row[0] for row in calls]
    check(dry_types == ["get_project_snapshot"], "workflow dryRun only snapshots", calls)

    calls.clear()
    wf_apply = call_write("apply_production_workflow", {}, fake_request)
    check(wf_apply.get("applied") is True, "workflow applied", wf_apply)
    check(isinstance(wf_apply.get("verification"), dict), "workflow verification", wf_apply)
    applied_types = [row[0] for row in calls]
    check(applied_types[0] == "get_project_snapshot", "workflow reads before", applied_types)
    check("execute_transaction" in applied_types, "workflow uses one transaction", applied_types)
    check(applied_types[-1] == "get_project_snapshot", "workflow reads after", applied_types)

    empty_calls: list[tuple[str, dict | None]] = []

    def empty_request(command_type: str, parameters: dict | None = None) -> dict:
        empty_calls.append((command_type, parameters))
        if command_type == "get_project_snapshot":
            return {
                "success": True,
                "result": {
                    "kind": "ProjectSnapshot",
                    "readOnly": True,
                    "tracks": [],
                    "sections": [],
                    "analysis": {},
                },
            }
        return {"success": True, "result": {}}

    gap_plan = call_read("plan_production_workflow", {}, empty_request)
    check(gap_plan.get("ready") is False, "inspect unready still returns a plan", gap_plan)
    check(gap_plan.get("mutated") is False, "inspect unready does not mutate", gap_plan)
    check("NO_SOURCE" in (gap_plan.get("gaps") or []) and "TRACK_NOT_FOUND" in (gap_plan.get("gaps") or []), "inspect gaps", gap_plan)
    check(all(row[0] != "execute_transaction" for row in empty_calls), "inspect unready does not execute", empty_calls)

    empty_calls.clear()
    try:
        call_write("apply_production_workflow", {}, empty_request)
        fail("unready apply must fail")
    except RuntimeError as exc:
        check("NO_SOURCE" in str(exc) or "not ready" in str(exc).lower(), "unready apply honest gap", str(exc))
    check(all(row[0] != "execute_transaction" for row in empty_calls), "unready apply does not execute", empty_calls)

    ping_calls: list[str] = []

    def ping_only(command_type: str, parameters: dict | None = None) -> dict:
        ping_calls.append(command_type)
        if command_type == "ping":
            return {"success": True, "result": {"ok": True, "version": "0.18.0"}}
        fail(f"check_reaper must only ping, got {command_type}")
        return {"success": False, "error": {"message": command_type}}

    status = call_read("check_reaper", {}, ping_only)
    check(status.get("connected") is True, "check_reaper connected", status)
    check(status.get("version") == "0.18.0", "check_reaper version", status)
    check(status.get("readOnly") is True and status.get("mutated") is False, "check_reaper read-only", status)
    check(ping_calls == ["ping"], "check_reaper only pings", ping_calls)

    def refuse(_command_type: str, _parameters: dict | None = None) -> dict:
        raise ConnectionRefusedError("simulated down")

    down = call_read("check_reaper", {}, refuse)
    check(down.get("connected") is False, "disconnected is honest", down)
    check((down.get("error") or {}).get("code") == "REAPER_DISCONNECTED", "disconnect code", down)
    check(down.get("mutated") is False, "disconnect does not mutate", down)

    before_restore = len(calls)
    try:
        call_write("restore_project_version", {"version": "A"}, fake_request)
        fail("restore_project_version without confirm must fail")
    except RuntimeError as exc:
        check("CONFIRM_REQUIRED" in str(exc), "restore confirm prefix", str(exc))
    check(len(calls) == before_restore, "restore without confirm does not write", calls[before_restore:])

    listed = call_read("list_plugin_allowlist", {}, fake_request)
    check(listed.get("exists") is True, "list_plugin_allowlist maps", listed)
    check(any(row[0] == "get_plugin_allowlist" for row in calls), "allowlist uses Command IR", calls)

    before_install = len(calls)
    try:
        call_write("install_plugin", {"id": "allowlist_passthrough"}, fake_request)
        fail("install_plugin without confirm must fail")
    except RuntimeError as exc:
        check("CONFIRM_REQUIRED" in str(exc), "install confirm prefix", str(exc))
    check(len(calls) == before_install, "install without confirm does not write", calls[before_install:])

    try:
        call_write(
            "install_plugin",
            {"id": "allowlist_passthrough", "url": "https://example.com/a.jsfx", "confirm": True},
            fake_request,
        )
        fail("install_plugin must reject agent url")
    except RuntimeError as exc:
        check("CAPABILITY_GAP" in str(exc), "install url gap", str(exc))

    dry_install = call_write("install_plugin", {"id": "allowlist_passthrough", "dryRun": True}, fake_request)
    check(dry_install.get("copied") is False, "install dryRun does not copy", dry_install)
    installed = call_write("install_plugin", {"id": "allowlist_passthrough", "confirm": True}, fake_request)
    check(installed.get("copied") is True, "install confirm copies", installed)

    created_obs = call_write("create_track", {"name": "Obs Track"}, fake_request)
    check(created_obs.get("name") == "Obs Track", "create_track for observation", created_obs)
    observed = call_read("get_last_observation", {}, fake_request)
    row = observed.get("observation") or {}
    check(row.get("tool") == "create_track", "last observation tool", row)
    check(isinstance(row.get("latencyMs"), (int, float)), "last observation latency", row)
    check(row.get("mutated") is True, "create_track observation mutated", row)
    check(observed.get("readOnly") is True, "get_last_observation is read-only", observed)

    undone = call_write("undo", {}, fake_request)
    check("label" in undone, "undo result", undone)

    try:
        dispatch_tool("not_a_tool", {})
        fail("unknown tool must raise")
    except RuntimeError:
        pass

    saved = os.environ.pop("REAPER_HOST", None)
    try:
        reaper_host(load_files=False)
        fail("reaper_host must fail without REAPER_HOST")
    except ReaperConfigError:
        pass
    finally:
        if saved is not None:
            os.environ["REAPER_HOST"] = saved

    run_handshake(sys.executable, ROOT)
    print("PASS: MCP adapter unit tests")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
