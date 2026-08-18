#!/usr/bin/env python3
"""Unit tests for the thin MCP adapter. No REAPER required."""

from __future__ import annotations

import json
import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tests" / "unit"))

from agent.mcp.server import all_tools, dispatch_tool  # noqa: E402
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
    names = {tool["name"] for tool in all_tools()}
    check(names == EXPECTED_TOOLS, "tool names", {"expected": sorted(EXPECTED_TOOLS), "got": sorted(names)})
    check(len(names) == 18, "exactly 18 tools", sorted(names))
    check("apply_project_settings" in names, "tempo tool", sorted(names))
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

    calls: list[tuple[str, dict | None]] = []

    def fake_request(command_type: str, parameters: dict | None = None) -> dict:
        calls.append((command_type, parameters))
        if command_type == "get_project_snapshot":
            return {"success": True, "result": {"kind": "ProjectSnapshot", "readOnly": True, "tracks": []}}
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
