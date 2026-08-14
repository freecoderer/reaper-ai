#!/usr/bin/env python3
"""Acceptance test: one high-level transaction, multiple edits, one undo."""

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


def track_ids(state: dict) -> set[str]:
    return {track["id"] for track in state.get("tracks", [])}


def section_ids(state: dict) -> set[str]:
    return {section["id"] for section in state.get("sections") or []}


def find_track(state: dict, track_id: str) -> dict | None:
    for track in state.get("tracks", []):
        if track.get("id") == track_id:
            return track
    return None


def find_section(state: dict, section_id: str) -> dict | None:
    for section in state.get("sections") or []:
        if section.get("id") == section_id:
            return section
    return None


def close(actual: float, expected: float, tol: float = 0.05) -> bool:
    return abs(float(actual) - expected) <= tol


def main() -> int:
    wait_for_server("127.0.0.1", 19847, seconds=10)

    with ReaperClient() as client:
        require(client.request("stop"), "stop")
        baseline = require(client.request("get_project_state"), "baseline")
        baseline_tracks = track_ids(baseline)
        baseline_sections = section_ids(baseline)

        created = require(
            client.request(
                "execute_transaction",
                {
                    "instruction": "Create a chorus",
                    "commands": [
                        {"type": "create_track", "parameters": {"name": "AI Chorus Piano"}},
                        {
                            "type": "create_midi_item",
                            "parameters": {
                                "trackId": "$0.trackId",
                                "start": {"bar": 1, "beat": 1, "tick": 0},
                                "lengthBars": 8,
                            },
                        },
                        {
                            "type": "create_section",
                            "parameters": {
                                "name": "Chorus",
                                "type": "chorus",
                                "start": {"bar": 1, "beat": 1, "tick": 0},
                                "lengthBars": 8,
                            },
                        },
                    ],
                },
            ),
            "execute_transaction",
        )

        txn_id = created.get("transactionId")
        if not txn_id or not str(txn_id).startswith("txn_"):
            fail("execute_transaction did not return transactionId", created)
        if created.get("undoLabel") != "AI: Create a chorus":
            fail("undoLabel should be AI: Create a chorus", created)
        results = created.get("results") or []
        if len(results) != 3:
            fail("expected 3 nested results", created)
        track_id = (results[0].get("result") or {}).get("trackId")
        item_id = (results[1].get("result") or {}).get("itemId")
        section_id = (results[2].get("result") or {}).get("sectionId")
        if not track_id or not str(track_id).startswith("track_"):
            fail("nested create_track missing trackId", created)
        if not item_id or not str(item_id).startswith("item_"):
            fail("nested create_midi_item missing itemId", created)
        if not section_id or not str(section_id).startswith("section_"):
            fail("nested create_section missing sectionId", created)
        affected = set(created.get("affectedIds") or [])
        if track_id not in affected or item_id not in affected or section_id not in affected:
            fail("affectedIds should include created objects", created)

        state = require(client.request("get_project_state"), "state after transaction")
        track = find_track(state, track_id)
        if not track or track.get("name") != "AI Chorus Piano":
            fail("inspector missing chorus track", state)
        items = track.get("items") or []
        if not any(item.get("id") == item_id for item in items):
            fail("inspector missing chorus MIDI item", track)
        section = find_section(state, section_id)
        if not section:
            fail("inspector missing chorus section", state)
        if section.get("type") != "chorus" or section.get("name") != "Chorus":
            fail("section type/name mismatch", section)
        if int(section.get("startBar", -1)) != 1:
            fail("section startBar should be 1", section)
        if not close(section.get("lengthBars", -1), 8.0, 0.05):
            fail("section lengthBars should be 8", section)
        if not str(section.get("regionId", "")).startswith("region_"):
            fail("section should reference a region", section)

        history = require(client.request("get_history"), "get_history")
        transactions = history.get("transactions") or []
        if not transactions:
            fail("history should contain the transaction", history)
        latest = transactions[-1]
        if latest.get("transactionId") != txn_id or latest.get("status") != "committed":
            fail("history should show committed Create a chorus", history)
        if latest.get("instruction") != "Create a chorus":
            fail("history instruction mismatch", latest)

        undone = require(client.request("undo"), "undo transaction")
        if undone.get("label") != "AI: Create a chorus":
            fail("one undo should reverse the whole transaction", undone)

        state = require(client.request("get_project_state"), "state after one undo")
        if find_track(state, track_id):
            fail("track should be gone after one undo", state)
        if find_section(state, section_id):
            fail("section should be gone after one undo", state)
        if track_ids(state) != baseline_tracks:
            fail("track id set should match baseline after one undo", state)
        if section_id in section_ids(state):
            fail("section id should not remain after one undo", state)
        leftover_chorus = [
            section for section in state.get("sections") or [] if section.get("name") == "Chorus"
        ]
        if leftover_chorus and leftover_chorus[0].get("id") not in baseline_sections:
            fail("chorus section leaked after undo", state)

        history = require(client.request("get_history"), "history after undo")
        latest = (history.get("transactions") or [{}])[-1]
        if latest.get("transactionId") != txn_id or latest.get("status") != "undone":
            fail("history should mark the transaction undone", history)

        redone = require(client.request("redo"), "redo transaction")
        if redone.get("label") != "AI: Create a chorus":
            fail("redo should restore the transaction", redone)
        state = require(client.request("get_project_state"), "state after redo")
        if not find_track(state, track_id) or not find_section(state, section_id):
            fail("redo should restore track and section", state)

        require(client.request("undo"), "cleanup undo after redo")
        state = require(client.request("get_project_state"), "state after cleanup undo")
        if find_track(state, track_id) or find_section(state, section_id):
            fail("cleanup undo should remove transaction objects", state)

        standalone = require(
            client.request(
                "create_section",
                {
                    "name": "Verse",
                    "start": {"bar": 9, "beat": 1},
                    "lengthBars": 8,
                },
            ),
            "create_section standalone",
        )
        verse_id = standalone.get("sectionId")
        if not verse_id or standalone.get("type") != "verse":
            fail("standalone create_section should infer type=verse", standalone)
        state = require(client.request("get_project_state"), "state after standalone section")
        if not find_section(state, verse_id):
            fail("inspector missing verse section", state)
        deleted = require(client.request("delete_section", {"sectionId": verse_id}), "delete_section")
        if not deleted.get("deleted"):
            fail("delete_section did not report deleted", deleted)
        state = require(client.request("get_project_state"), "state after delete_section")
        if find_section(state, verse_id):
            fail("deleted section still present", state)

        missing = client.request("delete_section", {"sectionId": "section_does-not-exist"})
        if missing.get("success") or missing.get("error", {}).get("code") != "SECTION_NOT_FOUND":
            fail("expected SECTION_NOT_FOUND", missing)

        before_rollback = track_ids(require(client.request("get_project_state"), "before rollback"))
        rolled = client.request(
            "execute_transaction",
            {
                "instruction": "Should roll back",
                "commands": [
                    {"type": "create_track", "parameters": {"name": "AI Rollback Track"}},
                    {
                        "type": "set_track_volume",
                        "parameters": {"trackId": "track_does_not_exist", "volume": 0.5},
                    },
                ],
            },
        )
        if rolled.get("success") or rolled.get("error", {}).get("code") != "TRACK_NOT_FOUND":
            fail("failed transaction should surface TRACK_NOT_FOUND", rolled)
        after_rollback = require(client.request("get_project_state"), "after rollback")
        if track_ids(after_rollback) != before_rollback:
            fail("failed transaction should not leave the created track", after_rollback)
        leftover = [track for track in after_rollback.get("tracks", []) if track.get("name") == "AI Rollback Track"]
        if leftover:
            fail("AI Rollback Track should not remain", after_rollback)

    print("PASS: transaction grouping + sections + history + rollback")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
