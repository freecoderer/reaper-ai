#!/usr/bin/env python3
"""Live REAPER: prototype melody appears, has an instrument, and can play."""

from __future__ import annotations

import json
import os
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "clients" / "cli"))

from prototype.compose import notes_in_bars  # noqa: E402
from prototype.engine import TRACK_NAME, run_prototype  # noqa: E402
from prototype.session import notes_from_session  # noqa: E402
from reaper_cmd import ReaperClient, wait_for_server  # noqa: E402

CREATE = "Create a sparse, melancholic 8-bar melody in A minor at 92 BPM."
SIMPLIFY = "Make it simpler and more repetitive."
REWRITE = "Keep the first two bars, but rewrite bars 3–8."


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


def find_track(state: dict, track_id: str | None = None, name: str | None = None) -> dict | None:
    for track in state.get("tracks") or []:
        if track_id and track.get("id") == track_id:
            return track
        if name and track.get("name") == name:
            return track
    return None


def synth_on_track(track: dict | None) -> bool:
    if not track:
        return False
    for fx in track.get("fx") or []:
        blob = f"{fx.get('name') or ''} {fx.get('ident') or ''}".lower()
        if "reasynth" in blob or "synth" in blob:
            return True
    return False


def main() -> int:
    handle = tempfile.NamedTemporaryFile(prefix="reaper-ai-proto-", suffix=".json", delete=False)
    handle.close()
    os.environ["REAPER_AI_PROTOTYPE_PATH"] = handle.name
    wait_for_server("127.0.0.1", 19847, seconds=10)

    created_id = None
    with ReaperClient(timeout=30.0) as client:
        def request_fn(command_type: str, parameters: dict | None = None) -> dict:
            return client.request(command_type, parameters)

        ping = require(client.request("ping"), "ping")
        if ping.get("version") != "0.19.0":
            fail("extension version should be 0.19.0", ping)
        require(client.request("stop"), "stop")
        baseline = require(client.request("get_project_state"), "baseline")
        baseline_ids = {track.get("id") for track in baseline.get("tracks") or []}

        try:
            created = run_prototype(CREATE, request_fn, progress=lambda _: None, play=True)
            created_id = created.get("trackId")
            if abs(float(created.get("tempoBpm") or 0) - 92.0) > 1e-6:
                fail("create should request 92 BPM", created)
            state = require(client.request("get_project_state"), "after create")
            if abs(float(state.get("tempo") or 0) - 92.0) > 0.05:
                fail("project tempo should be 92", state)
            track = find_track(state, track_id=created_id, name=TRACK_NAME)
            if not track:
                fail("Prototype Melody track missing", state)
            items = track.get("items") or []
            if not items:
                fail("8-bar MIDI item missing", track)
            item = items[0]
            notes = require(client.request("get_midi_notes", {"itemId": item.get("id")}), "notes")
            live_notes = notes.get("notes") or []
            if len(live_notes) < 8:
                fail("expected a playable melody", notes)
            if not synth_on_track(track):
                fail("ReaSynth (or a synth) should be on the track", track)
            if not created.get("transport", {}).get("playing") and not (state.get("transport") or {}).get("playing"):
                fail("transport should be playing after create", {"created": created, "state": state})
            mutation = (created.get("debug") or {}).get("mutation")
            if mutation != "reascript":
                fail("first-sound mutation should be ReaScript", created.get("debug"))
            cert = created.get("certification") or {}
            for flag in (
                "midiCreated",
                "instrumentAssigned",
                "projectStateValid",
                "cppVerificationPassed",
                "playbackStarted",
            ):
                if cert.get(flag) is not True:
                    fail(f"certification.{flag} should be true", cert)
            skip_audible = str(os.environ.get("REAPER_AI_SKIP_AUDIBLE") or "").strip().lower() in {"1", "true", "yes"}
            if not skip_audible and os.name == "nt" and cert.get("audibleOutputConfirmed") is not True:
                fail("audibleOutputConfirmed should be true on Windows first-sound", cert)

            before_simple = notes_from_session(created)
            simplified = run_prototype(SIMPLIFY, request_fn, progress=lambda _: None, play=False)
            if int(simplified.get("noteCount") or 0) >= len(before_simple):
                fail("simplify should reduce note count", {"before": len(before_simple), "after": simplified})
            simple_notes = notes_from_session(simplified)
            if len({row.pitch for row in simple_notes}) > len({row.pitch for row in before_simple}):
                fail("simplify should not increase pitch variety", simplified)

            kept = notes_in_bars(simple_notes, 1, 2)
            rewritten = run_prototype(REWRITE, request_fn, progress=lambda _: None, play=False)
            after = notes_from_session(rewritten)
            new_head = notes_in_bars(after, 1, 2)
            if [(n.start_qn, n.pitch, n.length_qn) for n in kept] != [(n.start_qn, n.pitch, n.length_qn) for n in new_head]:
                fail("bars 1-2 should stay the same", {"before": [n.to_dict() for n in kept], "after": [n.to_dict() for n in new_head]})
            old_tail = [(n.start_qn, n.pitch) for n in notes_in_bars(simple_notes, 3, 8)]
            new_tail = [(n.start_qn, n.pitch) for n in notes_in_bars(after, 3, 8)]
            if old_tail == new_tail:
                fail("bars 3-8 should change", {"old": old_tail, "new": new_tail})
            live = require(client.request("get_midi_notes", {"itemId": rewritten.get("itemId")}), "rewrite notes")
            if len(live.get("notes") or []) < 4:
                fail("rewritten melody missing from REAPER", live)
        finally:
            require(client.request("stop"), "stop cleanup")
            if created_id:
                client.request("delete_track", {"trackId": created_id})
            leftover = require(client.request("get_project_state"), "cleanup state")
            still = find_track(leftover, name=TRACK_NAME)
            if still and still.get("id") not in baseline_ids:
                client.request("delete_track", {"trackId": still.get("id")})
            try:
                os.unlink(handle.name)
            except OSError:
                pass

    print("PASS: prototype melody e2e")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
