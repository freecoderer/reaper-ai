#!/usr/bin/env python3
"""Unit tests for Phase 21 named logical versions. No REAPER required."""

from __future__ import annotations

import copy
import json
import os
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

from agent.advisor import (  # noqa: E402
    advise_snapshot,
    match_advisor_question,
    match_capture_version_utterance,
    match_restore_version_utterance,
)
from agent.loop import ConversationAgent  # noqa: E402
from agent.mcp.tools_read import call_read  # noqa: E402
from agent.mcp.tools_write import call_write  # noqa: E402
from agent.versions import capture_version, diff_versions, list_versions, restore_version  # noqa: E402


def fail(message: str, payload: object | None = None) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    if payload is not None:
        print(json.dumps(payload, indent=2, ensure_ascii=False), file=sys.stderr)
    raise SystemExit(1)


def check(cond: bool, message: str, payload: object | None = None) -> None:
    if not cond:
        fail(message, payload)


def snapshot() -> dict:
    return {
        "tempo": 100.0,
        "tracks": [
            {"id": "track_g", "name": "Guitar", "volume": 1.0, "pan": 0.0, "fx": [], "items": []},
            {"id": "track_p", "name": "Pad", "volume": 2.0, "pan": 0.0, "fx": [], "items": []},
        ],
        "sections": [],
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
            return {"success": True, "result": dict(parameters or {})}
        if command_type == "set_track_pan":
            self.history.append(copy.deepcopy(self.state))
            track = self._track(str((parameters or {}).get("trackId") or ""))
            if track is not None:
                track["pan"] = (parameters or {}).get("pan")
            return {"success": True, "result": dict(parameters or {})}
        if command_type == "set_tempo":
            self.history.append(copy.deepcopy(self.state))
            self.state["tempo"] = (parameters or {}).get("bpm")
            return {"success": True, "result": {"tempo": (parameters or {}).get("bpm")}}
        if command_type == "execute_transaction":
            self.history.append(copy.deepcopy(self.state))
            for item in (parameters or {}).get("commands") or []:
                if isinstance(item, dict):
                    self.request(str(item.get("type") or ""), item.get("parameters") if isinstance(item.get("parameters"), dict) else {})
                    self.history.pop()
            return {"success": True, "result": {"instruction": (parameters or {}).get("instruction")}}
        if command_type == "undo":
            if self.history:
                self.state = self.history.pop()
            return {"success": True, "result": {"label": "undo"}}
        return {"success": False, "error": {"code": "UNEXPECTED", "message": command_type}}


def main() -> int:
    handle = tempfile.NamedTemporaryFile(prefix="reaper-ai-versions-", suffix=".json", delete=False)
    handle.close()
    os.environ["REAPER_AI_VERSIONS_PATH"] = handle.name
    try:
        check(match_capture_version_utterance("save this as A") == "a", "capture matcher")
        check(match_capture_version_utterance("이 버전 저장") == "", "capture ko unnamed")
        check(match_restore_version_utterance("I like B. Use that.") == "b", "restore like b")
        check(match_restore_version_utterance("use version B") == "b", "restore use version")
        check(match_restore_version_utterance("use the guitar") is None, "use guitar is not restore")
        check(match_advisor_question("Give me three versions.") is not None, "three versions is advisor")
        check(match_advisor_question("That mix was better before.") is not None, "history still advisor")

        empty = advise_snapshot(snapshot(), question="That mix was better before.").to_dict()
        check(empty["focus"] == "history", "history focus", empty)
        check(any("No named logical versions" in row["text"] for row in empty["observations"]), "empty store FACT", empty)
        check(not any("Phase 21" in row["text"] for row in empty["observations"]), "not a gap anymore", empty)

        fake = FakeReaper(snapshot())
        agent = ConversationAgent(fake)
        saved = agent.say("save this as Z")
        check(saved["verified"]["mutated"] is False, "loop capture not mutated", saved)
        fake.state["tracks"][1]["volume"] = 0.5
        used = agent.say("I like Z. Use that.")
        check(used["verified"]["mutated"] is True, "loop restore mutates", used)
        check(fake._track("track_p")["volume"] == 2.0, "loop restored pad", fake.state)

        state = snapshot()
        a = capture_version(state, name="A", notes="before pad drop")
        check(a["name"] == "A" and a["notes"] == "before pad drop", "capture A", a)
        quieter = copy.deepcopy(state)
        quieter["tracks"][1]["volume"] = 1.0
        b = capture_version(quieter, name="B", notes="after pad drop")
        check(b["name"] == "B", "capture B", b)
        listed = list_versions(state)
        names = [row["name"] for row in listed]
        check("A" in names and "B" in names, "list A B", listed)
        diff = diff_versions(quieter, source="A", target="B")
        check(diff["changed"] is True, "diff changed", diff)
        check(any("volume" in str(row.get("path")) for row in diff["diffs"]), "volume in diff", diff)
        notes = {row["name"]: row.get("notes") for row in listed}
        check(notes.get("A") == "before pad drop" and notes.get("B") == "after pad drop", "notes survive", listed)

        three = advise_snapshot(quieter, question="Give me three versions.").to_dict()
        check(any("A" in row["text"] and "B" in row["text"] for row in three["observations"]), "three lists stored", three)

        history = advise_snapshot(quieter, question="That mix was better before.").to_dict()
        check(any(row.get("kind") == "INFERENCE" for row in history["observations"]), "balance inference", history)
        check(any(row.get("restoreVersion") for row in history["suggestions"]), "suggest restore", history)

        rest_fake = FakeReaper(quieter)
        restored = restore_version(copy.deepcopy(rest_fake.state), "A", rest_fake.request)
        check(restored["applied"] is True, "restore applied", restored)
        check(rest_fake._track("track_p")["volume"] == 2.0, "pad volume restored", rest_fake.state)
        check(a["notes"] == "before pad drop", "notes still on A after restore", a)

        mcp_fake = FakeReaper(state)
        captured = call_write("capture_project_version", {"name": "C", "notes": "mcp"}, mcp_fake.request)
        check(captured.get("mutated") is False, "capture does not claim REAPER mutation", captured)
        check(captured["version"]["name"] == "C", "mcp capture name", captured)
        listed_mcp = call_read("list_project_versions", {}, mcp_fake.request)
        check(any(row.get("name") == "C" for row in listed_mcp.get("versions") or []), "mcp list", listed_mcp)
        mcp_diff = call_read("diff_project_versions", {"from": "A", "to": "B"}, mcp_fake.request)
        check(mcp_diff.get("changed") is True, "mcp diff", mcp_diff)
    finally:
        try:
            os.unlink(handle.name)
        except OSError:
            pass

    print("PASS: Phase 21 versions unit tests")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
