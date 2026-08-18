#!/usr/bin/env python3
"""Unit tests for Phase 20 advice apply / verify / undo. No REAPER required."""

from __future__ import annotations

import copy
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

from agent.advisor import advise_snapshot, match_apply_advice_utterance  # noqa: E402
from agent.apply_advice import apply_advice  # noqa: E402
from agent.loop import AgentError, ConversationAgent  # noqa: E402
from agent.mcp.tools_write import call_write  # noqa: E402
from agent.verify import diff_digests, snapshot_digest, verification_report  # noqa: E402
from agent.schemas import parse_production_plan  # noqa: E402


def fail(message: str, payload: object | None = None) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    if payload is not None:
        print(json.dumps(payload, indent=2, ensure_ascii=False), file=sys.stderr)
    raise SystemExit(1)


def check(cond: bool, message: str, payload: object | None = None) -> None:
    if not cond:
        fail(message, payload)


def snapshot() -> dict:
    notes = [{"pitch": 60 + index, "startQn": float(index), "lengthQn": 0.5} for index in range(8)]
    return {
        "tempo": 100.0,
        "timeSignature": {"numerator": 4, "denominator": 4},
        "undo": {"label": "baseline"},
        "tracks": [
            {
                "id": "track_g",
                "name": "Guitar",
                "index": 0,
                "volume": 1.0,
                "fx": [],
                "items": [
                    {
                        "id": "item_g",
                        "type": "midi",
                        "startSeconds": 0.0,
                        "lengthSeconds": 16.0,
                        "notes": notes,
                        "noteCount": 8,
                    }
                ],
            },
            {
                "id": "track_p",
                "name": "Pad",
                "index": 1,
                "volume": 2.0,
                "fx": [],
                "items": [
                    {
                        "id": "item_p",
                        "type": "midi",
                        "startSeconds": 0.0,
                        "lengthSeconds": 8.0,
                        "notes": notes[:3],
                        "noteCount": 3,
                    }
                ],
            },
            {
                "id": "track_b",
                "name": "Bass",
                "index": 2,
                "volume": 1.0,
                "fx": [],
                "items": [
                    {
                        "id": "item_b",
                        "type": "midi",
                        "startSeconds": 0.0,
                        "lengthSeconds": 16.0,
                        "notes": notes,
                        "noteCount": 8,
                    }
                ],
            },
        ],
        "sections": [
            {
                "id": "section_v",
                "name": "Verse",
                "type": "verse",
                "startBar": 1,
                "lengthBars": 8,
                "startSeconds": 0.0,
                "endSeconds": 16.0,
            },
            {
                "id": "section_c",
                "name": "Chorus",
                "type": "chorus",
                "startBar": 9,
                "lengthBars": 8,
                "startSeconds": 16.0,
                "endSeconds": 32.0,
            },
        ],
        "analysis": {
            "sourceKind": "midi",
            "harmony": {
                "key": {"root": "A", "mode": "minor", "confidence": 1.0},
                "chords": [{"symbol": "Am"}, {"symbol": "F"}],
            },
        },
    }


class FakeReaper:
    def __init__(self, state: dict) -> None:
        self.state = copy.deepcopy(state)
        self.history: list[dict] = []
        self.calls: list[tuple[str, dict | None]] = []

    def _track(self, track_id: str) -> dict | None:
        for track in self.state.get("tracks") or []:
            if track.get("id") == track_id:
                return track
        return None

    def request(self, command_type: str, parameters: dict | None = None, request_id: str | None = None) -> dict:
        self.calls.append((command_type, parameters))
        if command_type in {"get_project_snapshot", "get_project_state"}:
            return {"success": True, "result": copy.deepcopy(self.state)}
        if command_type == "set_track_volume":
            self.history.append(copy.deepcopy(self.state))
            track = self._track(str((parameters or {}).get("trackId") or ""))
            if track is not None:
                track["volume"] = (parameters or {}).get("volume")
            self.state["undo"] = {"label": "AI: Set track volume"}
            return {"success": True, "result": {"trackId": (parameters or {}).get("trackId"), "volume": (parameters or {}).get("volume")}}
        if command_type == "execute_transaction":
            self.history.append(copy.deepcopy(self.state))
            nested = (parameters or {}).get("commands") or []
            last: dict = {"instruction": (parameters or {}).get("instruction"), "results": []}
            for item in nested:
                if not isinstance(item, dict):
                    continue
                nested_type = str(item.get("type") or "")
                nested_params = item.get("parameters") if isinstance(item.get("parameters"), dict) else {}
                if nested_type == "set_track_volume":
                    track = self._track(str(nested_params.get("trackId") or ""))
                    if track is not None:
                        track["volume"] = nested_params.get("volume")
            self.state["undo"] = {"label": "AI: Production plan"}
            return {"success": True, "result": last}
        if command_type == "undo":
            if self.history:
                self.state = self.history.pop()
            return {"success": True, "result": {"label": "AI: undo"}}
        if command_type == "transform_section":
            self.history.append(copy.deepcopy(self.state))
            self.state["undo"] = {"label": "AI: Transform section"}
            return {"success": True, "result": {"transform": (parameters or {}).get("transform")}}
        return {"success": False, "error": {"code": "UNEXPECTED", "message": command_type}}


def main() -> int:
    state = snapshot()
    before = snapshot_digest(state)
    quieter = copy.deepcopy(state)
    quieter["tracks"][1]["volume"] = 1.0
    diffs = diff_digests(before, snapshot_digest(quieter))
    check(any(row["path"] == "tracks.track_p.volume" for row in diffs), "volume diff", diffs)
    plan = parse_production_plan(
        {"plan": "Lower Pad.", "intents": [{"type": "MakeQuieter", "target": "Pad", "factor": 0.5}]}
    )
    report = verification_report(state, quieter, plan, applied=True)
    check(report["changed"] is True and report["matched"] is True, "verification matches quieter pad", report)

    advice = advise_snapshot(state, question="Analyze this project.").to_dict()
    check(advice["apply"] is False and advice["mutated"] is False, "advice is not apply", advice)
    loud = next(row for row in advice["suggestions"] if row.get("topic") == "loud_track")
    check(loud.get("apply") is False and loud.get("applyable") is True, "loud suggestion gated", loud)
    check(loud["plan"]["intents"][0]["type"] == "MakeQuieter", "loud plan", loud)

    bass = advise_snapshot(state, question="The bass is too busy only in the verse.").to_dict()
    check(bass["focus"] == "bass_verse", "bass focus", bass)
    bass_sug = next(row for row in bass["suggestions"] if row.get("topic") == "bass_verse")
    check(bass_sug.get("applyable") is True, "bass suggestion applyable", bass_sug)
    check(bass_sug["plan"]["intents"][0]["target"] == "Bass", "bass target", bass_sug)

    fake = FakeReaper(state)
    dry = apply_advice(
        fake.request,
        intents=loud["plan"]["intents"],
        plan_label=loud["plan"]["plan"],
        dry_run=True,
        snapshot=copy.deepcopy(state),
    )
    check(dry["applied"] is False, "dry not applied", dry)
    check(dry["verification"]["changed"] is False, "dry no diffs", dry)
    check(fake._track("track_p")["volume"] == 2.0, "dry leaves volume", fake.state)
    mutating = {name for name, _params in fake.calls if name not in {"get_project_snapshot", "get_project_state"}}
    check(not mutating, "dryRun must not write", fake.calls)

    applied = apply_advice(
        fake.request,
        intents=loud["plan"]["intents"],
        plan_label=loud["plan"]["plan"],
        snapshot=copy.deepcopy(fake.state),
    )
    check(applied["applied"] is True, "applied", applied)
    check(applied["verification"]["changed"] is True, "after differs", applied["verification"])
    check(applied["verification"]["matched"] is True, "matched quieter", applied["verification"])
    check(fake._track("track_p")["volume"] != 2.0, "pad volume dropped", fake.state)

    fake.request("undo")
    check(fake._track("track_p")["volume"] == 2.0, "one undo restores pad", fake.state)

    question = apply_advice(
        fake.request,
        question="Analyze this project.",
        topic="loud_track",
        snapshot=copy.deepcopy(fake.state),
    )
    check(question["applied"] is True, "question apply", question)
    check(question["verification"]["changed"] is True, "question changed", question["verification"])
    fake.request("undo")

    agent_fake = FakeReaper(state)
    agent = ConversationAgent(agent_fake)
    try:
        agent.say("apply that")
        fail("apply that without advice must fail")
    except AgentError as exc:
        check("pending advice" in str(exc).lower(), "pending advice error", str(exc))

    advised = agent.say("Analyze this project.")
    check(advised["commands"] == [], "advise still emits no commands", advised)
    check(advised["verified"]["mutated"] is False, "advise not mutated", advised)
    check(match_apply_advice_utterance("apply that"), "loop apply matcher")
    applied_loop = agent.say("apply that")
    check(applied_loop["verified"]["mutated"] is True, "loop apply mutates", applied_loop)
    check(agent_fake._track("track_p")["volume"] != 2.0, "loop lowered pad", agent_fake.state)
    agent_fake.request("undo")
    check(agent_fake._track("track_p")["volume"] == 2.0, "loop undo restores", agent_fake.state)

    mcp_fake = FakeReaper(state)
    mcp = call_write(
        "apply_advice",
        {"plan": loud["plan"], "dryRun": True},
        mcp_fake.request,
    )
    check(mcp["applied"] is False, "mcp dry", mcp)
    mcp_apply = call_write("apply_advice", {"plan": loud["plan"]}, mcp_fake.request)
    check(mcp_apply["applied"] is True, "mcp apply", mcp_apply)
    check(mcp_apply["verification"]["matched"] is True, "mcp matched", mcp_apply["verification"])

    print("PASS: Phase 20 apply advice unit tests")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
