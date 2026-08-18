#!/usr/bin/env python3
"""Acceptance: CB-00 MCP surface over live Command IR."""

from __future__ import annotations

import json
import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "clients" / "cli"))

from agent.mcp.tools_read import call_read  # noqa: E402
from agent.mcp.tools_write import call_write  # noqa: E402
from reaper_cmd import ReaperClient, wait_for_server  # noqa: E402


def fail(message: str, payload: object | None = None) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    if payload is not None:
        print(json.dumps(payload, indent=2, ensure_ascii=False), file=sys.stderr)
    raise SystemExit(1)


def require(response: dict, label: str) -> dict:
    if not response.get("success"):
        fail(f"{label} failed", response)
    result = response.get("result")
    if not isinstance(result, dict):
        fail(f"{label} missing result", response)
    return result


def close(actual: float, expected: float, tol: float = 0.05) -> bool:
    return abs(float(actual) - expected) <= tol


def find_track(snapshot: dict, track_id: str) -> dict | None:
    for track in snapshot.get("tracks") or []:
        if track.get("id") == track_id:
            return track
    return None


def fx_blob(track: dict | None) -> str:
    if not track:
        return ""
    parts = []
    for fx in track.get("fx") or []:
        parts.append(str(fx.get("name") or ""))
        parts.append(str(fx.get("ident") or ""))
    return " ".join(parts).lower()


def has_reverb_fx(track: dict | None) -> bool:
    blob = fx_blob(track)
    return "reverb" in blob or "verbate" in blob or "verb" in blob


def automation_point_count(track: dict | None) -> int:
    if not track:
        return 0
    count = 0
    for envelope in track.get("automation") or []:
        count += len(envelope.get("points") or [])
    return count


def main() -> int:
    os.environ["REAPER_HOST"] = os.environ.get("REAPER_HOST") or "127.0.0.1"
    os.environ["REAPER_PORT"] = os.environ.get("REAPER_PORT") or "19847"
    host = os.environ["REAPER_HOST"]
    port = int(os.environ["REAPER_PORT"])
    wait_for_server(host, port, seconds=10)

    def request_fn(command_type: str, parameters: dict | None = None) -> dict:
        with ReaperClient(host, port, timeout=25.0) as client:
            return client.request(command_type, parameters)

    first = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
    if first.get("kind") != "ProjectSnapshot" or first.get("readOnly") is not True:
        fail("MCP snapshot kind", first)
    undo_before = first.get("undo")
    tracks_before = {track["id"] for track in first.get("tracks", [])}
    tempo_before = float(first.get("tempo") or 120.0)
    second = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
    if second.get("undo") != undo_before:
        fail("MCP read must not change undo", {"before": undo_before, "after": second.get("undo")})
    if {track["id"] for track in second.get("tracks", [])} != tracks_before:
        fail("MCP read must not change tracks", second)

    target_bpm = 92.0 if close(tempo_before, 105.0) else 105.0
    call_write("apply_project_settings", {"tempo_bpm": target_bpm}, request_fn)
    after_tempo = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
    if not close(float(after_tempo.get("tempo") or -1), target_bpm):
        fail("apply_project_settings should change snapshot tempo", {"before": tempo_before, "after": after_tempo.get("tempo")})
    call_write("undo", {}, request_fn)
    restored_tempo = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
    if not close(float(restored_tempo.get("tempo") or -1), tempo_before):
        fail("undo should restore previous BPM", {"before": tempo_before, "after": restored_tempo.get("tempo")})

    track_id = None
    try:
        created = call_write("create_track", {"name": "AI CB00 Track"}, request_fn)
        track_id = created.get("trackId")
        if not isinstance(track_id, str) or not track_id.startswith("track_"):
            fail("create_track should return trackId", created)
        after_create = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
        probe = find_track(after_create, track_id)
        if not probe or probe.get("name") != "AI CB00 Track":
            fail("created track missing from snapshot", after_create)

        part = call_write(
            "create_midi_part",
            {"role": "melody", "style": "dream_pop", "trackId": track_id, "bars": 4, "key": "C"},
            request_fn,
        )
        if int(part.get("noteCount") or 0) < 1:
            fail("create_midi_part should insert notes", part)
        call_write("undo", {}, request_fn)
        after_part_undo = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
        leftover = find_track(after_part_undo, track_id)
        if leftover and leftover.get("items"):
            fail("undo should remove create_midi_part items", leftover)

        pan_before = float(probe.get("pan") or 0.0)
        vol_before = float(probe.get("volume") or 1.0)

        call_write("update_track", {"trackId": track_id, "volume": 0.7, "pan": -0.25}, request_fn)
        after_update = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
        updated = find_track(after_update, track_id)
        if not updated or abs(float(updated.get("pan") or 0) - (-0.25)) > 1e-4:
            fail("update_track should change pan", {"before": probe, "after": updated})
        if not updated or abs(float(updated.get("volume") or 0) - 0.7) > 1e-4:
            fail("update_track should change volume", {"before": probe, "after": updated})
        call_write("undo", {}, request_fn)
        after_update_undo = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
        reverted = find_track(after_update_undo, track_id)
        if not reverted or abs(float(reverted.get("pan") or 0) - pan_before) > 1e-4:
            fail("one undo should restore update_track pan+volume", {"before": probe, "after": reverted})
        if not reverted or abs(float(reverted.get("volume") or 0) - vol_before) > 1e-4:
            fail("one undo should restore update_track volume", {"before": probe, "after": reverted})

        call_write("apply_mix", {"intent": "set_pan", "trackId": track_id, "pan": 0.35}, request_fn)
        after_mix = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
        mixed = find_track(after_mix, track_id)
        if not mixed or abs(float(mixed.get("pan") or 0) - 0.35) > 1e-4:
            fail("apply_mix should change pan in snapshot", {"after": mixed})
        call_write("undo", {}, request_fn)

        call_write("apply_sound", {"intent": "increase_reverb", "trackId": track_id, "amount": 0.6}, request_fn)
        after_sound = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
        sounded = find_track(after_sound, track_id)
        if not has_reverb_fx(sounded):
            fail("apply_sound increase_reverb should insert a reverb-capable FX", sounded)
        points_before = automation_point_count(sounded)

        section = call_write(
            "create_section",
            {"name": "AI CB00 Chorus", "type": "chorus", "startBar": 1, "lengthBars": 4},
            request_fn,
        )
        section_id = section.get("sectionId")
        if not isinstance(section_id, str) or not section_id.startswith("section_"):
            fail("create_section should return sectionId", section)

        call_write(
            "apply_effect_automation",
            {
                "intent": "increase_reverb",
                "trackId": track_id,
                "sectionId": section_id,
                "amount": 0.6,
            },
            request_fn,
        )
        after_auto = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
        automated = find_track(after_auto, track_id)
        if automation_point_count(automated) <= points_before:
            fail("apply_effect_automation should add envelope points", {"before": points_before, "after": automated})
    finally:
        if track_id:
            for _ in range(8):
                snap = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
                if find_track(snap, track_id) is None:
                    break
                try:
                    call_write("undo", {}, request_fn)
                except RuntimeError:
                    leftover = find_track(snap, track_id)
                    if leftover:
                        require(request_fn("delete_track", {"trackId": track_id}), "cleanup delete")
                    break

    cleaned = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
    if find_track(cleaned, track_id) is not None:
        fail("probe track should be gone after undos", cleaned)
    if not close(float(cleaned.get("tempo") or -1), tempo_before):
        fail("tempo should match baseline after cleanup", {"before": tempo_before, "after": cleaned.get("tempo")})
    if {track["id"] for track in cleaned.get("tracks", [])} != tracks_before:
        fail("track set should match baseline after cleanup", cleaned)

    print("PASS: CB-00 MCP adapter over Command IR")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
