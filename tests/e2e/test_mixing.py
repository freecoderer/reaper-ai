#!/usr/bin/env python3
"""Acceptance test: mix intents compile to inspectable REAPER mix changes (Phase 13)."""

from __future__ import annotations

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "clients" / "cli"))

from reaper_cmd import ReaperClient, wait_for_server  # noqa: E402

from agent.loop import AgentError, ConversationAgent  # noqa: E402
from agent.providers import MockLlmProvider  # noqa: E402


def fail(message: str, payload: object | None = None) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    if payload is not None:
        print(json.dumps(payload, indent=2, ensure_ascii=False), file=sys.stderr)
    raise SystemExit(1)


def require(response: dict, label: str) -> dict:
    if not response.get("success"):
        fail(f"{label} failed", response)
    return response["result"]


def close(actual: float, expected: float, tol: float = 0.05) -> bool:
    return abs(float(actual) - expected) <= tol


def track_ids(state: dict) -> set[str]:
    return {track["id"] for track in state.get("tracks", [])}


def find_named(state: dict, name: str) -> dict | None:
    lowered = name.lower()
    for track in state.get("tracks", []):
        if str(track.get("name") or "").lower() == lowered:
            return track
    return None


def fx_has(track: dict | None, needle: str) -> bool:
    if not track:
        return False
    want = needle.lower()
    for fx in track.get("fx") or []:
        if want in str(fx.get("name") or "").lower():
            return True
    return False


def send_to(track: dict | None, dest_id: str) -> dict | None:
    if not track:
        return None
    for send in track.get("sends") or []:
        if send.get("destTrackId") == dest_id:
            return send
    return None


def main() -> int:
    wait_for_server("127.0.0.1", 19847, seconds=10)

    with ReaperClient(timeout=25.0) as client:
        ping = require(client.request("ping"), "ping")
        if ping.get("version") != "0.18.0":
            fail("extension version should be 0.18.0", ping)

        require(client.request("stop"), "stop")
        baseline = require(client.request("get_project_state"), "baseline")
        baseline_tracks = track_ids(baseline)

        setup = require(
            client.request(
                "execute_transaction",
                {
                    "instruction": "Phase 13 mix fixture",
                    "commands": [
                        {"type": "create_track", "parameters": {"name": "Guitar"}},
                        {"type": "create_track", "parameters": {"name": "Bass"}},
                        {"type": "create_track", "parameters": {"name": "Drums"}},
                        {"type": "create_track", "parameters": {"name": "Vocal"}},
                    ],
                },
            ),
            "mix fixture",
        )
        created = setup.get("createdIds") or setup.get("affectedIds") or []

        state = require(client.request("get_project_state"), "after fixture")
        guitar = find_named(state, "Guitar")
        bass = find_named(state, "Bass")
        drums = find_named(state, "Drums")
        vocal = find_named(state, "Vocal")
        if not guitar or not bass or not drums or not vocal:
            fail("fixture tracks missing", state)
        guitar_vol = float(guitar["volume"])
        bass_vol = float(bass["volume"])
        drums_vol = float(drums["volume"])
        drums_pan = float(drums["pan"])

        moved = require(
            client.request(
                "apply_mix",
                {"intent": "move_backward", "trackId": guitar["id"], "amount": 0.6},
            ),
            "move_backward",
        )
        if moved.get("intent") != "move_backward":
            fail("move_backward intent", moved)
        if float(moved.get("volume") or 1.0) >= guitar_vol:
            fail("guitar volume should drop when moved backward", moved)

        after = require(client.request("get_project_state"), "after move_backward")
        guitar2 = find_named(after, "Guitar")
        bass2 = find_named(after, "Bass")
        drums2 = find_named(after, "Drums")
        if not guitar2 or not bass2 or not drums2:
            fail("tracks missing after mix", after)
        if float(guitar2["volume"]) >= guitar_vol:
            fail("inspector guitar volume should drop", guitar2)
        if not close(float(bass2["volume"]), bass_vol, 0.02) or not close(float(drums2["volume"]), drums_vol, 0.02):
            fail("bass/drums volume should stay put", {"bass": bass2, "drums": drums2})
        if not fx_has(guitar2, "ReaEQ"):
            fail("move_backward should insert ReaEQ on the guitar", guitar2)
        bus = find_named(after, "AI Reverb")
        if not bus:
            fail("move_backward should create AI Reverb bus", after)
        if not fx_has(bus, "ReaVerb"):
            fail("reverb bus should have ReaVerbate", bus)
        if not send_to(guitar2, bus["id"]):
            fail("guitar should send to AI Reverb", guitar2)

        require(client.request("undo"), "undo mix")
        undone = require(client.request("get_project_state"), "after undo mix")
        guitar3 = find_named(undone, "Guitar")
        if not guitar3 or not close(float(guitar3["volume"]), guitar_vol, 0.02):
            fail("undo should restore guitar volume", guitar3)
        if find_named(undone, "AI Reverb") and find_named(undone, "AI Reverb")["id"] not in baseline_tracks:
            if send_to(guitar3, find_named(undone, "AI Reverb")["id"]):
                fail("undo should remove the mix send", guitar3)

        require(
            client.request("apply_mix", {"intent": "set_pan", "trackId": guitar["id"], "pan": -0.35}),
            "set_pan",
        )
        panned = require(client.request("get_project_state"), "after pan")
        guitar_p = find_named(panned, "Guitar")
        if not guitar_p or not close(float(guitar_p["pan"]), -0.35, 0.05):
            fail("set_pan should set guitar pan", guitar_p)
        require(client.request("undo"), "undo pan")

        require(
            client.request(
                "apply_mix",
                {"intent": "reduce_masking", "trackId": bass["id"], "otherTrackId": drums["id"], "amount": 0.6},
            ),
            "reduce_masking",
        )
        masked = require(client.request("get_project_state"), "after masking")
        bass_m = find_named(masked, "Bass")
        drums_m = find_named(masked, "Drums")
        if not bass_m or not drums_m:
            fail("masking tracks missing", masked)
        if close(float(bass_m["pan"]), 0.0, 0.02) and close(float(drums_m["pan"]), drums_pan, 0.02):
            fail("reduce_masking should separate pan", {"bass": bass_m, "drums": drums_m})
        if not (fx_has(bass_m, "ReaEQ") or fx_has(drums_m, "ReaEQ")):
            fail("reduce_masking should insert ReaEQ", masked)
        require(client.request("undo"), "undo masking")

        require(
            client.request("apply_mix", {"intent": "increase_clarity", "trackId": vocal["id"], "amount": 0.6}),
            "increase_clarity",
        )
        clear = require(client.request("get_project_state"), "after clarity")
        vocal_c = find_named(clear, "Vocal")
        if not fx_has(vocal_c, "ReaEQ"):
            fail("increase_clarity should insert ReaEQ", vocal_c)
        require(client.request("undo"), "undo clarity")

        require(
            client.request("apply_mix", {"intent": "compress", "trackId": vocal["id"], "amount": 0.6}),
            "compress",
        )
        compressed = require(client.request("get_project_state"), "after compress")
        if not fx_has(find_named(compressed, "Vocal"), "ReaComp"):
            fail("compress should insert ReaComp", compressed)
        require(client.request("undo"), "undo compress")

        require(
            client.request("apply_mix", {"intent": "set_reverb", "trackId": guitar["id"], "amount": 0.6}),
            "set_reverb",
        )
        wet = require(client.request("get_project_state"), "after reverb")
        bus2 = find_named(wet, "AI Reverb")
        guitar_w = find_named(wet, "Guitar")
        if not bus2 or not send_to(guitar_w, bus2["id"]):
            fail("set_reverb should create a send to AI Reverb", wet)
        require(client.request("undo"), "undo reverb")

        require(
            client.request(
                "apply_mix",
                {"intent": "create_send", "trackId": guitar["id"], "destTrackId": drums["id"], "amount": 0.6},
            ),
            "create_send",
        )
        sent = require(client.request("get_project_state"), "after send")
        if not send_to(find_named(sent, "Guitar"), drums["id"]):
            fail("create_send should send guitar to drums", sent)
        require(client.request("undo"), "undo send")

        require(client.request("apply_mix", {"intent": "balance", "amount": 0.6}), "balance")
        balanced = require(client.request("get_project_state"), "after balance")
        guitar_b = find_named(balanced, "Guitar")
        if not guitar_b or close(float(guitar_b["volume"]), 1.0, 0.001):
            fail("balance should move guitar toward its role target", guitar_b)
        require(client.request("undo"), "undo balance")

        agent = ConversationAgent(client, provider=MockLlmProvider())
        try:
            nl = agent.say("The guitar is too forward. Move it back slightly.")
        except AgentError as exc:
            fail(f"NL mix failed: {exc}", getattr(exc, "payload", None))
        if nl["plan"]["intents"][0]["type"] != "MoveInstrumentBackward":
            fail("NL should plan MoveInstrumentBackward", nl)
        if nl["commands"][0]["type"] != "apply_mix":
            fail("NL should compile to apply_mix", nl)
        verified = require(client.request("get_project_state"), "after NL mix")
        guitar_nl = find_named(verified, "Guitar")
        if not guitar_nl or float(guitar_nl["volume"]) >= guitar_vol:
            fail("NL mix should lower guitar volume", guitar_nl)
        try:
            agent.say("Undo that.")
        except AgentError as exc:
            fail(f"NL undo failed: {exc}", getattr(exc, "payload", None))

        restored = require(client.request("get_project_state"), "restore")
        while track_ids(restored) - baseline_tracks:
            undone_one = client.request("undo")
            if not undone_one.get("success"):
                fail("could not restore baseline tracks", restored)
            restored = require(client.request("get_project_state"), "restore loop")

        print("PASS: mix move-backward / pan / masking / clarity / compress / reverb / send / balance / NL / undo")
        return 0


if __name__ == "__main__":
    raise SystemExit(main())
