#!/usr/bin/env python3
"""Acceptance test: MIDI item + marker + region appear in project state and undo."""

from __future__ import annotations

import json
import sys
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


def find_by_id(rows: list, object_id: str) -> dict | None:
    for row in rows:
        if row.get("id") == object_id:
            return row
    return None


def main() -> int:
    wait_for_server("127.0.0.1", 19847, seconds=10)

    with ReaperClient() as client:
        require(client.request("stop"), "stop")

        created_track = require(client.request("create_track", {"name": "AI Inspector Track"}), "create_track")
        track_id = created_track.get("trackId")
        if not track_id:
            fail("create_track did not return trackId", created_track)

        item = require(
            client.request(
                "create_midi_item",
                {"trackId": track_id, "startSeconds": 0, "lengthSeconds": 8},
            ),
            "create_midi_item",
        )
        item_id = item.get("itemId")
        if not item_id or not str(item_id).startswith("item_"):
            fail("create_midi_item did not return itemId", item)
        if item.get("type") != "midi":
            fail("created item type should be midi", item)
        if abs(float(item.get("lengthSeconds", -1)) - 8.0) > 0.02:
            fail("created item length should be 8 seconds", item)

        missing_item = client.request(
            "create_midi_item",
            {"trackId": "track_does_not_exist", "startSeconds": 0, "lengthSeconds": 4},
        )
        if missing_item.get("success") or missing_item.get("error", {}).get("code") != "TRACK_NOT_FOUND":
            fail("expected TRACK_NOT_FOUND for missing track", missing_item)

        marker = require(
            client.request("create_marker", {"name": "AI Intro", "positionSeconds": 0}),
            "create_marker",
        )
        marker_id = marker.get("markerId")
        if not marker_id or not str(marker_id).startswith("marker_"):
            fail("create_marker did not return markerId", marker)
        if marker.get("name") != "AI Intro":
            fail("marker name mismatch", marker)

        region = require(
            client.request(
                "create_region",
                {"name": "AI Verse", "startSeconds": 0, "endSeconds": 8},
            ),
            "create_region",
        )
        region_id = region.get("regionId")
        if not region_id or not str(region_id).startswith("region_"):
            fail("create_region did not return regionId", region)
        if abs(float(region.get("endSeconds", -1)) - 8.0) > 0.02:
            fail("region end should be 8 seconds", region)

        state = require(client.request("get_project_state"), "get_project_state after creates")
        track = find_track(state, track_id)
        if not track:
            fail("inspector missing created track", state)
        found_item = find_by_id(track.get("items") or [], item_id)
        if not found_item:
            fail("inspector missing MIDI item on track", track)
        if found_item.get("type") != "midi":
            fail("inspector item type should be midi", found_item)
        if abs(float(found_item.get("startSeconds", -1))) > 0.02:
            fail("inspector item start should be 0", found_item)
        if abs(float(found_item.get("lengthSeconds", -1)) - 8.0) > 0.02:
            fail("inspector item length should be 8", found_item)
        if not find_by_id(state.get("markers") or [], marker_id):
            fail("inspector missing marker", state)
        found_region = find_by_id(state.get("regions") or [], region_id)
        if not found_region or found_region.get("name") != "AI Verse":
            fail("inspector missing region", state)
        if float(state.get("lengthSeconds", 0)) + 0.02 < 8.0:
            fail("project lengthSeconds should cover the 8s item/region", state)

        require(client.request("undo"), "undo region")
        state = require(client.request("get_project_state"), "state after undo region")
        if find_by_id(state.get("regions") or [], region_id):
            fail("region should be gone after undo", state)
        if not find_track(state, track_id):
            fail("track disappeared after undoing region", state)

        require(client.request("undo"), "undo marker")
        state = require(client.request("get_project_state"), "state after undo marker")
        if find_by_id(state.get("markers") or [], marker_id):
            fail("marker should be gone after undo", state)
        if not find_track(state, track_id):
            fail("track disappeared after undoing marker", state)

        undone_item = require(client.request("undo"), "undo midi item")
        state = require(client.request("get_project_state"), "state after undo item")
        track = find_track(state, track_id)
        if not track:
            fail(f"track should still exist after undoing item (undo={undone_item})", state)
        if find_by_id(track.get("items") or [], item_id):
            fail("item should be gone after undo", track)

        marker = require(
            client.request("create_marker", {"name": "AI Cue", "positionSeconds": 2}),
            "recreate marker",
        )
        marker_id = marker["markerId"]
        deleted_marker = require(client.request("delete_marker", {"markerId": marker_id}), "delete_marker")
        if not deleted_marker.get("deleted"):
            fail("delete_marker did not report deleted", deleted_marker)
        state = require(client.request("get_project_state"), "state after delete marker")
        if find_by_id(state.get("markers") or [], marker_id):
            fail("deleted marker still present", state)

        missing_marker = client.request("delete_marker", {"markerId": "marker_999999"})
        if missing_marker.get("success") or missing_marker.get("error", {}).get("code") != "MARKER_NOT_FOUND":
            fail("expected MARKER_NOT_FOUND", missing_marker)

        region = require(
            client.request(
                "create_region",
                {"name": "AI Bridge", "startSeconds": 1, "endSeconds": 3},
            ),
            "recreate region",
        )
        region_id = region["regionId"]
        deleted_region = require(client.request("delete_region", {"regionId": region_id}), "delete_region")
        if not deleted_region.get("deleted"):
            fail("delete_region did not report deleted", deleted_region)
        state = require(client.request("get_project_state"), "state after delete region")
        if find_by_id(state.get("regions") or [], region_id):
            fail("deleted region still present", state)

        missing_region = client.request("delete_region", {"regionId": "region_999999"})
        if missing_region.get("success") or missing_region.get("error", {}).get("code") != "REGION_NOT_FOUND":
            fail("expected REGION_NOT_FOUND", missing_region)

        require(client.request("delete_track", {"trackId": track_id}), "cleanup delete track")

    print("PASS: inspector items/markers/regions + undo")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
