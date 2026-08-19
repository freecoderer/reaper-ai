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
    check(len(names) == 31, "exactly 31 tools", sorted(names))
    check(SERVER_VERSION == "0.24.0", "MCP version", SERVER_VERSION)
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
                    ],
                    "sections": [],
                    "analysis": {
                        "sourceKind": "midi",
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
