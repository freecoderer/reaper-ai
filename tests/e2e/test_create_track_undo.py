#!/usr/bin/env python3
"""Acceptance test: create_track → get_project_state → undo → restore."""

from __future__ import annotations

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "clients" / "cli"))

from reaper_cmd import ReaperClient, wait_for_server  # noqa: E402


def track_ids(state: dict) -> set[str]:
    return {track["id"] for track in state.get("tracks", [])}


def fail(message: str, payload: object | None = None) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    if payload is not None:
        print(json.dumps(payload, indent=2, ensure_ascii=False), file=sys.stderr)
    raise SystemExit(1)


def main() -> int:
    wait_for_server("127.0.0.1", 19847, seconds=10)

    with ReaperClient() as client:
        ping = client.request("ping")
        if not ping.get("success") or not ping.get("result", {}).get("ok"):
            fail("ping failed", ping)

        baseline = client.request("get_project_state")
        if not baseline.get("success"):
            fail("baseline get_project_state failed", baseline)
        baseline_ids = track_ids(baseline["result"])

        created = client.request("create_track", {"name": "AI Test Track"})
        if not created.get("success"):
            fail("create_track failed", created)
        track_id = created["result"].get("trackId")
        if not track_id:
            fail("create_track did not return trackId", created)
        if created["result"].get("name") != "AI Test Track":
            fail("create_track name mismatch", created)

        after_create = client.request("get_project_state")
        if not after_create.get("success"):
            fail("get_project_state after create failed", after_create)
        after_ids = track_ids(after_create["result"])
        if track_id not in after_ids:
            fail("created track missing from project state", after_create)
        names = {t["id"]: t["name"] for t in after_create["result"]["tracks"]}
        if names.get(track_id) != "AI Test Track":
            fail("created track name missing from project state", after_create)

        undone = client.request("undo")
        if not undone.get("success") or not undone.get("result", {}).get("undone"):
            fail("undo failed", undone)

        after_undo = client.request("get_project_state")
        if not after_undo.get("success"):
            fail("get_project_state after undo failed", after_undo)
        restored_ids = track_ids(after_undo["result"])
        if track_id in restored_ids:
            fail("track still present after undo", after_undo)
        if restored_ids != baseline_ids:
            fail(
                f"track id set after undo {sorted(restored_ids)} != baseline {sorted(baseline_ids)}",
                after_undo,
            )

    print("PASS: create_track -> get_project_state -> undo restored project tracks")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
