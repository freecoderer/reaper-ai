#!/usr/bin/env python3
"""Unit tests for Phase 28 reliability. No REAPER required."""

from __future__ import annotations

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

from agent.loop import ConversationAgent  # noqa: E402
from agent.observe import last_observation, reset_observations  # noqa: E402
from agent.planner import match_mvp_utterance  # noqa: E402
from agent.reliability import (  # noqa: E402
    ConfirmRequired,
    check_reaper_status,
    match_check_reaper_utterance,
    require_confirm,
)
from agent.workflow import match_workflow_utterance  # noqa: E402


def fail(message: str, payload: object | None = None) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    if payload is not None:
        print(json.dumps(payload, indent=2, ensure_ascii=False), file=sys.stderr)
    raise SystemExit(1)


def check(cond: bool, message: str, payload: object | None = None) -> None:
    if not cond:
        fail(message, payload)


class FakePing:
    def request(self, command_type: str, parameters: dict | None = None) -> dict:
        if command_type == "ping":
            return {"success": True, "result": {"ok": True, "version": "0.18.0"}}
        return {"success": False, "error": {"code": "UNEXPECTED", "message": command_type}}


class FakeDown:
    def request(self, command_type: str, parameters: dict | None = None) -> dict:
        raise ConnectionRefusedError("simulated down")


def main() -> int:
    reset_observations()
    check(match_check_reaper_utterance("Check whether REAPER is connected."), "canonical EN")
    check(match_check_reaper_utterance("is reaper connected?"), "short EN")
    check(match_check_reaper_utterance("리퍼 연결됐어?"), "korean connected")
    check(match_check_reaper_utterance("리퍼 연결 확인"), "korean check")
    check(match_check_reaper_utterance("연결 확인"), "korean short")
    check(not match_check_reaper_utterance("Create a piano track."), "create track is not connectivity")
    check(not match_check_reaper_utterance("Work this up."), "workflow is not connectivity")
    check(not match_check_reaper_utterance("I like B. Use that."), "restore is not connectivity")
    check(match_mvp_utterance("Check whether REAPER is connected.") is None, "mvp does not steal")
    check(match_workflow_utterance("Check whether REAPER is connected.") is None, "workflow does not steal")

    require_confirm("create_track", {})
    require_confirm("apply_master", {"dryRun": True})
    require_confirm("apply_master", {"confirm": True})
    require_confirm("apply_master", {"confirm": "true"})
    require_confirm("restore_project_version", {"confirmed": True})
    try:
        require_confirm("apply_master", {})
        fail("apply_master without confirm must raise")
    except ConfirmRequired as exc:
        check(exc.code == "CONFIRM_REQUIRED", "confirm code", str(exc))
        check("apply_master" in str(exc), "confirm names tool", str(exc))
    try:
        require_confirm("install_plugin", {"id": "allowlist_passthrough"})
        fail("install_plugin without confirm must raise")
    except ConfirmRequired as exc:
        check(exc.code == "CONFIRM_REQUIRED", "install confirm code", str(exc))
    require_confirm("install_plugin", {"id": "allowlist_passthrough", "dryRun": True})
    require_confirm("install_plugin", {"id": "allowlist_passthrough", "confirm": True})
    try:
        require_confirm("restore_project_version", {"version": "A"})
        fail("restore without confirm must raise")
    except ConfirmRequired as exc:
        check(exc.code == "CONFIRM_REQUIRED", "restore confirm code", str(exc))

    ping_calls: list[str] = []

    def ping_ok(command_type: str, _parameters: dict | None = None) -> dict:
        ping_calls.append(command_type)
        if command_type != "ping":
            fail(f"connectivity must not invent a session via {command_type}")
        return {"success": True, "result": {"ok": True, "version": "0.18.0"}}

    up = check_reaper_status(ping_ok)
    check(up.get("connected") is True, "status connected", up)
    check(up.get("version") == "0.18.0", "status version", up)
    check(ping_calls == ["ping"], "status only pings", ping_calls)

    def ping_fail(_command_type: str, _parameters: dict | None = None) -> dict:
        raise ConnectionRefusedError("refused")

    down = check_reaper_status(ping_fail)
    check(down.get("connected") is False, "honest disconnect", down)
    check((down.get("error") or {}).get("code") == "REAPER_DISCONNECTED", "disconnect code", down)
    check("tracks" not in down, "disconnect does not invent tracks", down)

    def ping_error(_command_type: str, _parameters: dict | None = None) -> dict:
        return {"success": False, "error": {"code": "REAPER_DISCONNECTED", "message": "no listener"}}

    empty = check_reaper_status(ping_error)
    check(empty.get("connected") is False, "failed ping is disconnected", empty)
    check(empty.get("version") is None, "failed ping has no version", empty)

    reset_observations()
    connected = ConversationAgent(FakePing()).say("Check whether REAPER is connected.")
    check(connected.get("connected") is True, "loop connected", connected)
    check(connected["verified"]["mutated"] is False, "loop connectivity is read-only", connected)
    check(connected.get("commands") == [], "loop connectivity has no Command IR writes", connected)
    check((last_observation() or {}).get("tool") == "conversation_agent", "loop records observation")

    korean = ConversationAgent(FakePing()).say("리퍼 연결 확인")
    check(korean.get("connected") is True, "loop korean connected", korean)

    reset_observations()
    unreachable = ConversationAgent(FakeDown()).say("Check whether REAPER is connected.")
    check(unreachable.get("connected") is False, "loop honest disconnect", unreachable)
    check((unreachable.get("error") or {}).get("code") == "REAPER_DISCONNECTED", "loop disconnect code", unreachable)
    check(unreachable["verified"]["mutated"] is False, "loop disconnect does not mutate", unreachable)

    print("PASS: Phase 28 reliability unit tests")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
