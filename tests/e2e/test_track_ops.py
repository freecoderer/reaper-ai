#!/usr/bin/env python3
"""Acceptance test: rename, volume, pan, redo, delete, play/stop."""

from __future__ import annotations

import json
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "clients" / "cli"))

from reaper_cmd import ReaperClient, wait_for_server  # noqa: E402


def fail(message: str, payload: object | None = None) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    if payload is not None:
        print(json.dumps(payload, indent=2, ensure_ascii=False), file=sys.stderr)
    raise SystemExit(1)


def require(response: dict, label: str) -> dict:
    if not response.get("success"):
        fail(f"{label} failed", response)
    return response["result"]


def find_track(state: dict, track_id: str) -> dict | None:
    for track in state.get("tracks", []):
        if track.get("id") == track_id:
            return track
    return None


def main() -> int:
    wait_for_server("127.0.0.1", 19847, seconds=10)

    with ReaperClient() as client:
        require(client.request("stop"), "stop")

        created = require(client.request("create_track", {"name": "AI Phase1 Track"}), "create_track")
        track_id = created.get("trackId")
        if not track_id:
            fail("create_track did not return trackId", created)

        renamed = require(
            client.request("rename_track", {"trackId": track_id, "name": "AI Renamed Track"}),
            "rename_track",
        )
        if renamed.get("name") != "AI Renamed Track":
            fail("rename_track name mismatch", renamed)

        state = require(client.request("get_project_state"), "get_project_state after rename")
        track = find_track(state, track_id)
        if not track or track.get("name") != "AI Renamed Track":
            fail("renamed track missing from project state", state)

        vol = require(
            client.request("set_track_volume", {"trackId": track_id, "volume": 0.5}),
            "set_track_volume",
        )
        if abs(float(vol.get("volume", -1)) - 0.5) > 0.001:
            fail("volume not set to 0.5", vol)

        pan = require(
            client.request("set_track_pan", {"trackId": track_id, "pan": -0.25}),
            "set_track_pan",
        )
        if abs(float(pan.get("pan", 99)) + 0.25) > 0.001:
            fail("pan not set to -0.25", pan)

        state = require(client.request("get_project_state"), "get_project_state after mix")
        track = find_track(state, track_id)
        if not track:
            fail("track missing after volume/pan", state)
        if abs(float(track["volume"]) - 0.5) > 0.001 or abs(float(track["pan"]) + 0.25) > 0.001:
            fail("project state volume/pan mismatch", track)

        undone = require(client.request("undo"), "undo pan")
        if not undone.get("undone"):
            fail("undo pan did not report undone", undone)

        state = require(client.request("get_project_state"), "get_project_state after undo pan")
        track = find_track(state, track_id)
        if not track or abs(float(track["pan"]) + 0.25) <= 0.001:
            fail("pan should have been restored by undo", state)

        redone = require(client.request("redo"), "redo pan")
        if not redone.get("redone"):
            fail("redo did not report redone", redone)

        state = require(client.request("get_project_state"), "get_project_state after redo")
        track = find_track(state, track_id)
        if not track or abs(float(track["pan"]) + 0.25) > 0.001:
            fail("pan should be -0.25 after redo", state)

        missing = client.request("rename_track", {"trackId": "track_does_not_exist", "name": "Nope"})
        if missing.get("success") or missing.get("error", {}).get("code") != "TRACK_NOT_FOUND":
            fail("expected TRACK_NOT_FOUND", missing)

        deleted = require(client.request("delete_track", {"trackId": track_id}), "delete_track")
        if not deleted.get("deleted"):
            fail("delete_track did not report deleted", deleted)

        state = require(client.request("get_project_state"), "get_project_state after delete")
        if find_track(state, track_id):
            fail("deleted track still present", state)

        require(client.request("undo"), "undo delete")
        state = require(client.request("get_project_state"), "get_project_state after undelete")
        if not find_track(state, track_id):
            fail("track should return after undoing delete", state)

        played = require(client.request("play"), "play")
        time.sleep(0.2)
        state = require(client.request("get_project_state"), "get_project_state while playing")
        if not state.get("transport", {}).get("playing") and not played.get("playing"):
            fail("transport should be playing", {"play": played, "state": state})

        stopped = require(client.request("stop"), "stop")
        time.sleep(0.2)
        state = require(client.request("get_project_state"), "get_project_state after stop")
        if state.get("transport", {}).get("playing") or stopped.get("playing"):
            fail("transport should be stopped", {"stop": stopped, "state": state})

        require(client.request("delete_track", {"trackId": track_id}), "cleanup delete")

    print("PASS: rename/volume/pan/redo/delete/play/stop")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
