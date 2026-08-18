#!/usr/bin/env python3
"""Acceptance test: section/timeline FX automation (Phase 16)."""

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


def automation_points(track: dict | None) -> list[dict]:
    if not track:
        return []
    points: list[dict] = []
    for envelope in track.get("automation") or []:
        for point in envelope.get("points") or []:
            points.append(point)
    return points


def rising_envelope(track: dict | None) -> dict | None:
    if not track:
        return None
    for envelope in track.get("automation") or []:
        points = list(envelope.get("points") or [])
        if len(points) < 2:
            continue
        ordered = sorted(points, key=lambda row: float(row.get("timeSeconds") or 0.0))
        first = float(ordered[0].get("value") or 0.0)
        last = float(ordered[-1].get("value") or 0.0)
        peak = max(float(row.get("value") or 0.0) for row in ordered)
        if last > first + 0.05 or peak > first + 0.05:
            return envelope
    return None


def main() -> int:
    wait_for_server("127.0.0.1", 19847, seconds=10)

    with ReaperClient(timeout=25.0) as client:
        ping = require(client.request("ping"), "ping")
        if ping.get("version") != "0.18.0":
            fail("extension version should be 0.18.0", ping)

        require(client.request("stop"), "stop")
        stale = require(client.request("get_project_state"), "wipe inspect")
        for section in list(stale.get("sections") or []):
            sid = section.get("id")
            if isinstance(sid, str):
                client.request("delete_section", {"sectionId": sid})
        stale = require(client.request("get_project_state"), "wipe regions")
        for region in list(stale.get("regions") or []):
            rid = region.get("id")
            if isinstance(rid, str):
                client.request("delete_region", {"regionId": rid})
        baseline = require(client.request("get_project_state"), "baseline")
        baseline_tracks = track_ids(baseline)

        require(
            client.request(
                "execute_transaction",
                {
                    "instruction": "Phase 16 automation fixture",
                    "commands": [
                        {"type": "create_track", "parameters": {"name": "Guitar"}},
                        {
                            "type": "create_section",
                            "parameters": {
                                "name": "Verse",
                                "type": "verse",
                                "start": {"bar": 1, "beat": 1, "tick": 0},
                                "lengthBars": 4,
                            },
                        },
                        {
                            "type": "create_section",
                            "parameters": {
                                "name": "Chorus",
                                "type": "chorus",
                                "start": {"bar": 5, "beat": 1, "tick": 0},
                                "lengthBars": 8,
                            },
                        },
                        {
                            "type": "create_section",
                            "parameters": {
                                "name": "Bridge",
                                "type": "bridge",
                                "start": {"bar": 13, "beat": 1, "tick": 0},
                                "lengthBars": 4,
                            },
                        },
                    ],
                },
            ),
            "fixture",
        )

        missing = client.request(
            "apply_effect_automation",
            {
                "intent": "increase_reverb",
                "target": "does-not-exist",
                "start": {"bar": 1},
                "lengthBars": 4,
            },
        )
        if missing.get("success") or missing.get("error", {}).get("code") != "TRACK_NOT_FOUND":
            fail("expected TRACK_NOT_FOUND for missing automation target", missing)

        unknown = client.request(
            "apply_effect_automation",
            {"intent": "not_an_automation_intent", "target": "guitar", "start": {"bar": 1}, "lengthBars": 4},
        )
        if unknown.get("success"):
            fail("apply_effect_automation must reject unknown intents", unknown)

        before = require(client.request("get_project_state"), "before range")
        guitar = find_named(before, "Guitar")
        if not guitar:
            fail("fixture guitar missing", before)
        points_before = automation_points(guitar)

        ranged = require(
            client.request(
                "apply_effect_automation",
                {
                    "intent": "increase_reverb",
                    "target": "guitar",
                    "amount": 0.6,
                    "start": {"bar": 1, "beat": 1, "tick": 0},
                    "lengthBars": 4,
                },
            ),
            "increase_reverb 4-bar range",
        )
        if ranged.get("intent") != "increase_reverb":
            fail("range result intent", ranged)
        envelope = ranged.get("envelope") or {}
        written = envelope.get("points") or []
        if len(written) < 2:
            fail("automation result should include inspectable points", ranged)

        after = require(client.request("get_project_state"), "after range")
        guitar = find_named(after, "Guitar")
        env = rising_envelope(guitar)
        if not env:
            listed = require(client.request("get_automation", {"trackId": guitar["id"]}), "get_automation")
            fail("guitar should have a rising FX envelope across the 4-bar range", {"state": guitar, "get": listed})
        ordered = sorted(env.get("points") or [], key=lambda row: float(row.get("timeSeconds") or 0.0))
        if float(ordered[-1]["value"]) <= float(ordered[0]["value"]):
            fail("automation should rise across the range", env)

        require(client.request("undo"), "undo range")
        undone = require(client.request("get_project_state"), "after undo range")
        guitar = find_named(undone, "Guitar")
        if len(automation_points(guitar)) != len(points_before):
            fail("undo should restore previous automation", guitar)

        into_chorus = require(
            client.request(
                "apply_effect_automation",
                {"intent": "increase_reverb", "target": "guitar", "sectionType": "chorus", "bars": 4},
            ),
            "increase_reverb into chorus",
        )
        if into_chorus.get("intent") != "increase_reverb":
            fail("chorus result intent", into_chorus)
        after_chorus = require(client.request("get_project_state"), "after chorus")
        guitar = find_named(after_chorus, "Guitar")
        if not rising_envelope(guitar):
            fail("chorus automation should be inspectable", guitar)

        gated = require(
            client.request(
                "apply_effect_automation",
                {"intent": "only_in_section", "target": "guitar", "sectionType": "bridge"},
            ),
            "only_in_section bridge",
        )
        if gated.get("intent") != "only_in_section":
            fail("gate result intent", gated)
        after_gate = require(client.request("get_project_state"), "after gate")
        guitar = find_named(after_gate, "Guitar")
        if not (guitar.get("automation") or []):
            fail("gated effect should leave inspectable automation", guitar)

        delay_plugins = require(client.request("get_installed_plugins", {"query": "delay"}), "delay plugins")
        if delay_plugins.get("plugins"):
            feedback = require(
                client.request(
                    "apply_effect_automation",
                    {"intent": "rise_feedback", "target": "guitar", "bars": 2},
                ),
                "rise_feedback",
            )
            if feedback.get("intent") != "rise_feedback":
                fail("feedback result intent", feedback)
        else:
            missing_cap = client.request(
                "apply_effect_automation",
                {"intent": "rise_feedback", "target": "guitar", "bars": 2},
            )
            if missing_cap.get("success") or missing_cap.get("error", {}).get("code") != "CAPABILITY_NOT_FOUND":
                fail("expected CAPABILITY_NOT_FOUND when no delay plugin is installed", missing_cap)

        agent = ConversationAgent(client, provider=MockLlmProvider())
        guitar = find_named(require(client.request("get_project_state"), "nl context"), "Guitar")
        if not guitar:
            fail("fixture guitar missing before NL", after_gate)
        agent.context.last_track_id = guitar["id"]
        try:
            nl = agent.say("Increase reverb into the chorus.")
        except AgentError as exc:
            fail(f"NL reverb into chorus failed: {exc}", getattr(exc, "payload", None))
        if nl["commands"][0]["type"] != "apply_effect_automation":
            fail("NL reverb into chorus should compile to apply_effect_automation", nl)

        restored = require(client.request("get_project_state"), "restore")
        while track_ids(restored) - baseline_tracks:
            undone_one = client.request("undo")
            if not undone_one.get("success"):
                fail("could not restore baseline tracks", restored)
            restored = require(client.request("get_project_state"), "restore loop")

        print("PASS: Phase 16 effect automation")
        return 0


if __name__ == "__main__":
    raise SystemExit(main())
