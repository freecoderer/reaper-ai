#!/usr/bin/env python3
"""Acceptance test: sound intents compile to capability-picked FX chains (Phase 15)."""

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


def track_ids(state: dict) -> set[str]:
    return {track["id"] for track in state.get("tracks", [])}


def find_named(state: dict, name: str) -> dict | None:
    lowered = name.lower()
    for track in state.get("tracks", []):
        if str(track.get("name") or "").lower() == lowered:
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


def fx_count(track: dict | None) -> int:
    if not track:
        return 0
    return len(track.get("fx") or [])


def has_reverb_fx(track: dict | None) -> bool:
    blob = fx_blob(track)
    return "reverb" in blob or "verbate" in blob or "verb" in blob


def has_eq_fx(track: dict | None) -> bool:
    blob = fx_blob(track)
    return "reaeq" in blob or " eq" in blob or blob.endswith("eq") or "equalizer" in blob


def find_bus(state: dict, name: str) -> dict | None:
    return find_named(state, name)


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
                    "instruction": "Phase 15 sound design fixture",
                    "commands": [
                        {"type": "create_track", "parameters": {"name": "Guitar"}},
                        {"type": "create_track", "parameters": {"name": "Bass"}},
                        {"type": "create_track", "parameters": {"name": "Drums"}},
                        {"type": "create_track", "parameters": {"name": "Guitar 2"}},
                    ],
                },
            ),
            "fixture tracks",
        )

        missing = client.request("apply_sound", {"intent": "make_dreamier", "target": "does-not-exist"})
        if missing.get("success") or missing.get("error", {}).get("code") != "TRACK_NOT_FOUND":
            fail("expected TRACK_NOT_FOUND for missing sound target", missing)

        unknown = client.request("apply_sound", {"intent": "not_a_sound_intent", "target": "guitar"})
        if unknown.get("success"):
            fail("apply_sound must reject unknown intents", unknown)

        bad_mix = client.request("apply_mix", {"intent": "make_dreamier", "target": "guitar"})
        if bad_mix.get("success"):
            fail("apply_mix must reject make_dreamier", bad_mix)

        constrained = client.request(
            "apply_sound",
            {"intent": "increase_reverb", "target": "guitar", "plugin": "DefinitelyNotInstalledXYZ"},
        )
        if constrained.get("success") or constrained.get("error", {}).get("code") != "PLUGIN_NOT_FOUND":
            fail("expected PLUGIN_NOT_FOUND for unknown plugin constraint", constrained)

        before = require(client.request("get_project_state"), "before dreamier")
        guitar = find_named(before, "Guitar")
        bass = find_named(before, "Bass")
        if not guitar or not bass:
            fail("fixture guitar/bass missing", before)
        guitar_fx_before = fx_count(guitar)
        bass_fx_before = fx_count(bass)
        bass_vol_before = float(bass.get("volume", 1.0))

        dreamier = require(
            client.request("apply_sound", {"intent": "make_dreamier", "target": "guitar", "amount": 0.6}),
            "make_dreamier",
        )
        if dreamier.get("intent") != "make_dreamier":
            fail("make_dreamier result intent", dreamier)
        if dreamier.get("trackId") != guitar.get("id"):
            fail("make_dreamier should target guitar", dreamier)
        slots = (dreamier.get("fxChainPlan") or {}).get("slots") or []
        if not any(slot.get("capability") == "reverb" for slot in slots):
            fail("fxChainPlan should include a reverb slot", dreamier)
        if any("valhalla" in str(slot.get("name") or "").lower() and "decay" in str(dreamier) for slot in slots):
            fail("planner must not hard-code a Valhalla decay table", dreamier)

        after = require(client.request("get_project_state"), "after dreamier")
        guitar = find_named(after, "Guitar")
        bass = find_named(after, "Bass")
        drums = find_named(after, "Drums")
        if not has_reverb_fx(guitar):
            fail("guitar should have a reverb-capable FX after make_dreamier", guitar)
        if fx_count(guitar) <= guitar_fx_before and guitar_fx_before == 0:
            fail("guitar FX chain should grow", guitar)
        if fx_count(bass) != bass_fx_before:
            fail("bass FX should be unchanged", bass)
        if abs(float(bass.get("volume", 1.0)) - bass_vol_before) > 1e-6:
            fail("bass volume should be unchanged", bass)
        if find_bus(after, "AI Reverb"):
            fail("make_dreamier must not create the mix AI Reverb bus", after)

        require(client.request("undo"), "undo dreamier")
        undone = require(client.request("get_project_state"), "after undo dreamier")
        guitar = find_named(undone, "Guitar")
        if fx_count(guitar) != guitar_fx_before:
            fail("undo should restore guitar FX chain", guitar)

        require(
            client.request("apply_sound", {"intent": "make_dreamier", "target": "guitar", "amount": 0.6}),
            "make_dreamier again",
        )
        telephone = require(
            client.request("apply_sound", {"intent": "create_telephone_effect", "target": "guitar"}),
            "telephone",
        )
        if telephone.get("intent") != "create_telephone_effect":
            fail("telephone intent", telephone)
        after_tel = require(client.request("get_project_state"), "after telephone")
        guitar = find_named(after_tel, "Guitar")
        if not has_eq_fx(guitar):
            fail("telephone effect should add/reuse EQ", guitar)

        plugins = require(client.request("get_installed_plugins", {"query": "distortion"}), "distortion plugins")
        dist_plugins = plugins.get("plugins") or []
        if dist_plugins:
            distortion = require(
                client.request("apply_sound", {"intent": "increase_distortion", "target": "guitar"}),
                "increase_distortion",
            )
            if not any(slot.get("capability") == "distortion" for slot in (distortion.get("fxChainPlan") or {}).get("slots") or []):
                fail("distortion plan should pick a distortion-capable plugin", distortion)
        else:
            missing_cap = client.request("apply_sound", {"intent": "increase_distortion", "target": "guitar"})
            if missing_cap.get("success") or missing_cap.get("error", {}).get("code") != "CAPABILITY_NOT_FOUND":
                fail("expected CAPABILITY_NOT_FOUND when no distortion plugin is installed", missing_cap)

        g1 = find_named(after_tel, "Guitar")
        g2 = find_named(after_tel, "Guitar 2")
        if not g1 or not g2:
            fail("guitar copy tracks missing", after_tel)
        src_count = fx_count(g1)
        copied = require(
            client.request(
                "apply_sound",
                {
                    "intent": "copy_fx_chain",
                    "sourceTrackId": g1["id"],
                    "trackId": g2["id"],
                },
            ),
            "copy_fx_chain",
        )
        if copied.get("intent") != "copy_fx_chain":
            fail("copy intent", copied)
        after_copy = require(client.request("get_project_state"), "after copy")
        g2 = find_named(after_copy, "Guitar 2")
        if fx_count(g2) < src_count:
            fail("copied chain should appear on Guitar 2", g2)

        agent = ConversationAgent(client, provider=MockLlmProvider())
        try:
            nl_dreamy = agent.say("Make this guitar more dreamy and washed out.")
        except AgentError as exc:
            fail(f"NL dreamy failed: {exc}", getattr(exc, "payload", None))
        if nl_dreamy["commands"][0]["type"] != "apply_sound":
            fail("NL dreamy should compile to apply_sound", nl_dreamy)

        try:
            nl_distant = agent.say("Make this guitar dreamy and distant.")
        except AgentError as exc:
            fail(f"NL dreamy and distant failed: {exc}", getattr(exc, "payload", None))
        command_types = [row.get("type") for row in nl_distant.get("commands") or []]
        if "apply_sound" not in command_types or "apply_mix" not in command_types:
            fail("dreamy and distant should compile to apply_sound + apply_mix", nl_distant)

        restored = require(client.request("get_project_state"), "restore")
        while track_ids(restored) - baseline_tracks:
            undone_one = client.request("undo")
            if not undone_one.get("success"):
                fail("could not restore baseline tracks", restored)
            restored = require(client.request("get_project_state"), "restore loop")

        print("PASS: Phase 15 sound design / apply_sound")
        return 0


if __name__ == "__main__":
    raise SystemExit(main())
