#!/usr/bin/env python3
"""Unit tests for Phase 27 production workflows. No REAPER required."""

from __future__ import annotations

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

from agent.loop import AgentError, ConversationAgent  # noqa: E402
from agent.workflow import (  # noqa: E402
    compile_work_this_up,
    compile_workflow,
    compile_workflow_commands,
    match_workflow_utterance,
    run_workflow,
)
from agent.schemas import UnsupportedIntent  # noqa: E402


def fail(message: str, payload: object | None = None) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    if payload is not None:
        print(json.dumps(payload, indent=2, ensure_ascii=False), file=sys.stderr)
    raise SystemExit(1)


def check(cond: bool, message: str, payload: object | None = None) -> None:
    if not cond:
        fail(message, payload)


def main() -> int:
    check(match_workflow_utterance("Show me a plan to work this up.") == "inspect", "inspect matcher")
    check(
        match_workflow_utterance(
            "Work this up: add drums and bass that fit this, make the guitar dreamy and distant, then verify."
        )
        == "apply",
        "apply matcher",
    )
    check(match_workflow_utterance("Work this up.") == "apply", "short apply matcher")
    check(match_workflow_utterance("작업 계획 보여줘") == "inspect", "korean inspect")
    check(match_workflow_utterance("이거 작업 올려줘") == "apply", "korean apply")
    check(match_workflow_utterance("Check whether REAPER is connected.") is None, "connectivity is not a workflow")
    check(match_workflow_utterance("Make drums that fit this.") is None, "drums-only is not a workflow")
    check(
        match_workflow_utterance("Make this guitar dreamy and distant.") is None,
        "dreamy-distant alone is not a workflow",
    )
    check(match_workflow_utterance("create an 8-bar dream pop verse") is None, "macro is not a workflow")

    from prototype.parse import match_prototype_utterance

    check(
        match_prototype_utterance(
            "Work this up: add drums and bass that fit this, make the guitar dreamy and distant, then verify."
        )
        is None,
        "prototype must not steal the workflow phrase",
    )

    empty = compile_work_this_up({})
    check(empty["workflow"] == "work_this_up", "named workflow")
    check(empty["ready"] is False, "empty project is not ready", empty)
    check("NO_SOURCE" in empty["gaps"] and "TRACK_NOT_FOUND" in empty["gaps"], "empty gaps", empty)
    check(empty["goal"], "goal present")
    check(empty["constraints"] and empty["steps"] and empty["expectedChanges"] and empty["risk"], "envelope")
    stages = [row.get("stage") for row in empty["steps"]]
    check(stages[0] == "analyze" and stages[-1] == "verify", "analyze then verify", stages)
    check("parts" in stages and "sound" in stages and "mix" in stages, "engine stages", stages)

    snapshot = {
        "tempo": 100.0,
        "tracks": [
            {
                "id": "track_g",
                "name": "Guitar",
                "volume": 1.0,
                "items": [{"id": "item_g", "kind": "midi", "noteCount": 4, "notes": [{"pitch": 60}]}],
            }
        ],
        "sections": [],
        "analysis": {
            "sourceKind": "midi",
            "itemId": "item_g",
            "harmony": {"key": {"root": "A", "mode": "minor", "confidence": 1.0}},
        },
    }
    ready = compile_work_this_up(snapshot)
    check(ready["ready"] is True, "guitar + midi is ready", ready)
    check(ready["guitarTrackId"] == "track_g", "guitar id", ready)
    types = [intent["type"] for intent in ready["plan"]["intents"]]
    check(types[0] == "CreateSection", "creates verse when missing", types)
    check("CreateAccompaniment" in types, "accompaniment", types)
    check("MakeDreamier" in types and "MoveInstrumentBackward" in types, "sound+mix", types)
    commands = compile_workflow_commands(ready, snapshot)
    cmd_types = [row["type"] for row in commands]
    check("create_section" in cmd_types, "compiled section", cmd_types)
    check("create_accompaniment" in cmd_types, "compiled accompaniment", cmd_types)
    check("apply_sound" in cmd_types and "apply_mix" in cmd_types, "compiled sound/mix", cmd_types)
    acc = next(row for row in commands if row["type"] == "create_accompaniment")
    check((acc.get("parameters") or {}).get("itemId") == "item_g", "accompaniment uses source item", acc)

    with_verse = dict(snapshot)
    with_verse["sections"] = [{"id": "section_v", "name": "Verse", "type": "verse", "startBar": 1, "lengthBars": 8}]
    skipped = compile_work_this_up(with_verse)
    skipped_types = [intent["type"] for intent in skipped["plan"]["intents"]]
    check("CreateSection" not in skipped_types, "skip existing verse", skipped_types)
    section_step = next(row for row in skipped["steps"] if row.get("id") == "section")
    check(section_step.get("skipped") is True, "section skipped flag", section_step)

    calls: list[tuple[str, dict | None]] = []

    def fake_request(command_type: str, parameters: dict | None = None) -> dict:
        calls.append((command_type, parameters))
        if command_type == "get_project_snapshot":
            return {"success": True, "result": snapshot}
        return {"success": True, "result": {"ok": True}}

    dry = run_workflow(snapshot, fake_request, dry_run=True)
    check(dry.get("applied") is False, "dryRun not applied", dry)
    check(dry.get("readOnly") is True, "dryRun readOnly", dry)
    check(all(row[0] != "execute_transaction" for row in calls), "dryRun does not execute", calls)

    calls.clear()
    applied = run_workflow(snapshot, fake_request, dry_run=False)
    check(applied.get("applied") is True, "apply sets applied", applied)
    check(any(row[0] == "execute_transaction" for row in calls), "apply uses one transaction", calls)
    check(isinstance(applied.get("verification"), dict), "verification present", applied)

    try:
        run_workflow({}, fake_request, dry_run=False)
        fail("unready apply must fail")
    except UnsupportedIntent as exc:
        check(exc.code == "NO_SOURCE", "unready apply code", str(exc))
        check("NO_SOURCE" in str(exc) or "not ready" in str(exc).lower(), "honest gap", str(exc))
    inspect_gap = run_workflow({}, fake_request, dry_run=True)
    check(inspect_gap.get("ready") is False, "inspect unready still returns a plan", inspect_gap)
    check(inspect_gap.get("applied") is False, "inspect does not apply", inspect_gap)
    check(not inspect_gap.get("commands"), "inspect unready skips compile", inspect_gap)

    try:
        compile_workflow({}, workflow="not_a_workflow")
        fail("unknown workflow must fail")
    except UnsupportedIntent:
        pass

    class FakeClient:
        def __init__(self, state: dict) -> None:
            self.state = state
            self.calls: list[tuple[str, dict | None]] = []

        def request(self, command_type: str, parameters: dict | None = None) -> dict:
            self.calls.append((command_type, parameters))
            if command_type in {"get_project_snapshot", "get_project_state"}:
                return {"success": True, "result": self.state}
            return {"success": True, "result": {"ok": True}}

    inspect_client = FakeClient(snapshot)
    inspected = ConversationAgent(inspect_client).say("Show me a plan to work this up.")
    check(inspected.get("verified", {}).get("mutated") is False, "loop inspect does not mutate", inspected)
    check(inspected.get("workflow", {}).get("ready") is True, "loop inspect ready", inspected)
    check(all(row[0] != "execute_transaction" for row in inspect_client.calls), "loop inspect has no write", inspect_client.calls)

    apply_client = FakeClient(snapshot)
    applied_loop = ConversationAgent(apply_client).say(
        "Work this up: add drums and bass that fit this, make the guitar dreamy and distant, then verify."
    )
    check(applied_loop.get("verified", {}).get("mutated") is True, "loop apply mutates", applied_loop)
    check(any(row[0] == "execute_transaction" for row in apply_client.calls), "loop apply one transaction", apply_client.calls)

    empty_client = FakeClient({})
    try:
        ConversationAgent(empty_client).say("Work this up.")
        fail("loop unready apply must fail")
    except AgentError as exc:
        check(exc.code == "NO_SOURCE", "loop maps gap code", str(exc))
    check(all(row[0] != "execute_transaction" for row in empty_client.calls), "loop unready does not execute", empty_client.calls)

    print("PASS: Phase 27 production workflow planner")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
