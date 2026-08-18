#!/usr/bin/env python3
"""Unit tests for Phase 19 read-only advisor. No REAPER required."""

from __future__ import annotations

import json
import os
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

from agent.advisor import advise_snapshot, match_advisor_question, match_apply_advice_utterance  # noqa: E402
from agent.loop import ConversationAgent  # noqa: E402
from agent.planner import match_mvp_utterance  # noqa: E402


def fail(message: str, payload: object | None = None) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    if payload is not None:
        print(json.dumps(payload, indent=2, ensure_ascii=False), file=sys.stderr)
    raise SystemExit(1)


def check(cond: bool, message: str, payload: object | None = None) -> None:
    if not cond:
        fail(message, payload)


def kinds(rows: list[dict]) -> set[str]:
    return {str(row.get("kind")) for row in rows}


def snapshot() -> dict:
    notes = [{"pitch": 60 + index, "startQn": float(index), "lengthQn": 0.5} for index in range(8)]
    return {
        "tempo": 100.0,
        "timeSignature": {"numerator": 4, "denominator": 4},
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
        self.state = state
        self.calls: list[tuple[str, dict | None]] = []

    def request(self, command_type: str, parameters: dict | None = None, request_id: str | None = None) -> dict:
        self.calls.append((command_type, parameters))
        if command_type in {"get_project_snapshot", "get_project_state"}:
            return {"success": True, "result": dict(self.state)}
        return {"success": False, "error": {"code": "UNEXPECTED", "message": command_type}}


def main() -> int:
    handle = tempfile.NamedTemporaryFile(prefix="reaper-ai-advisor-versions-", suffix=".json", delete=False)
    handle.close()
    os.environ["REAPER_AI_VERSIONS_PATH"] = handle.name
    try:
        _run_advisor_checks()
    finally:
        try:
            os.unlink(handle.name)
        except OSError:
            pass
    print("PASS: Phase 19 advisor unit tests")
    return 0


def _run_advisor_checks() -> None:
    check(match_advisor_question("What key is this?") is not None, "key matcher")
    check(match_advisor_question("키가 뭐야") is not None, "key matcher ko")
    check(match_advisor_question("Analyze this project.") is not None, "analyze matcher")
    check(match_advisor_question("Why does the chorus feel weak?") is not None, "chorus matcher")
    check(match_advisor_question("What are the three biggest production problems?") is not None, "problems matcher")
    check(match_advisor_question("Review this from a producer perspective.") is not None, "producer matcher")
    check(match_advisor_question("Review this from a mix engineer perspective.") is not None, "mix matcher")
    check(match_advisor_question("That mix was better before.") is not None, "history matcher")
    check(match_advisor_question("The bass is too busy only in the verse.") is not None, "bass verse matcher")
    check(match_apply_advice_utterance("apply that"), "apply that matcher")
    check(match_apply_advice_utterance("그 제안 적용해"), "apply ko matcher")
    check(not match_apply_advice_utterance("Make the chorus bigger."), "chorus bigger is not apply-that")
    check(match_advisor_question("Make the chorus bigger.") is None, "write chorus is not advisor")
    check(match_advisor_question("create an 8-bar verse") is None, "section create is not advisor")
    check(match_mvp_utterance("What key is this?") is None, "key is not a production plan")
    check(match_mvp_utterance("Make the chorus bigger.") is not None, "chorus bigger still plans")

    key = advise_snapshot(snapshot(), question="What key is this?").to_dict()
    check(key["readOnly"] is True and key["mutated"] is False and key["apply"] is False, "key is read-only", key)
    check(key["focus"] == "key", "key focus", key)
    check(any(row["kind"] == "FACT" and "A minor" in row["text"] for row in key["observations"]), "key FACT", key)
    check(not any(row["kind"] == "FACT" and "default" in row["text"].lower() for row in key["observations"]), "default is not FACT", key)

    chords = advise_snapshot(snapshot(), question="What chords are being played?").to_dict()
    check(any("Am" in row["text"] for row in chords["observations"]), "chord symbols", chords)

    unlabeled = advise_snapshot({}, question="What key is this?").to_dict()
    check(unlabeled["musical"]["kind"] == "DEFAULT", "empty project default musical", unlabeled)
    check(all(row["kind"] != "FACT" or "C major" not in row["text"] for row in unlabeled["observations"]), "default key is not FACT", unlabeled)
    check(any(row["kind"] == "INFERENCE" for row in unlabeled["observations"]), "default labeled inference", unlabeled)

    chorus = advise_snapshot(snapshot(), question="Why does the chorus feel weak?").to_dict()
    check(any(row.get("topic") == "chorus_energy" for row in chorus["problems"]), "chorus problem", chorus)
    check(all(row.get("apply") is False for row in chorus["suggestions"]), "suggestions not applied", chorus)
    energy = next(row for row in chorus["suggestions"] if row.get("topic") == "chorus_energy")
    check(energy.get("applyable") is True, "chorus suggestion is applyable", energy)
    check((energy.get("plan") or {}).get("intents"), "chorus suggestion has a plan", energy)
    check(chorus.get("proposedPlans"), "advice lists proposedPlans", chorus)

    bass = advise_snapshot(snapshot(), question="The bass is too busy only in the verse.").to_dict()
    check(bass["focus"] == "bass_verse", "bass focus", bass)
    check(all(row.get("applyable") is not True for row in bass["suggestions"]), "no bass track means not applyable", bass)

    problems = advise_snapshot(snapshot(), question="What are the three biggest production problems?").to_dict()
    check(1 <= len(problems["problems"]) <= 3, "top problems capped", problems)
    check("SUGGESTION" in kinds(problems["suggestions"]), "problems include suggestions", problems)

    history = advise_snapshot(snapshot(), question="That mix was better before.").to_dict()
    check(history["focus"] == "history", "history focus", history)
    check(any("No named logical versions" in row["text"] for row in history["observations"]), "history empty store", history)

    fake = FakeReaper(snapshot())
    agent = ConversationAgent(fake)
    result = agent.say("What key is this?")
    check(result["commands"] == [], "loop emits no commands", result)
    check(result["verified"]["mutated"] is False, "loop marks not mutated", result)
    mutating = {name for name, _params in fake.calls if name not in {"get_project_snapshot", "get_project_state"}}
    check(not mutating, "loop advisor only reads", fake.calls)
    check(result["advice"]["observations"], "loop returns advice", result)


if __name__ == "__main__":
    raise SystemExit(main())
