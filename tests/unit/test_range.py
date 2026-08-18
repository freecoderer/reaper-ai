#!/usr/bin/env python3
"""Unit tests for CB-02 authoring range resolution. No REAPER required."""

from __future__ import annotations

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

from agent.range import RangeError, find_authoring_section, next_section_start_bar, resolve_range  # noqa: E402


def fail(message: str, payload: object | None = None) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    if payload is not None:
        print(json.dumps(payload, indent=2, ensure_ascii=False), file=sys.stderr)
    raise SystemExit(1)


def check(cond: bool, message: str, payload: object | None = None) -> None:
    if not cond:
        fail(message, payload)


def main() -> int:
    empty = {
        "tempo": 120.0,
        "timeSignature": {"numerator": 4, "denominator": 4},
        "lengthSeconds": 0.0,
        "sections": [],
        "tracks": [],
        "selection": {"hasTimeSelection": False, "itemIds": [], "trackIds": []},
    }
    resolved = resolve_range({"startBar": 1, "endBar": 8}, empty)
    check(resolved["start"]["bar"] == 1, "bars 1-8 start", resolved)
    check(resolved["lengthBars"] == 8.0, "bars 1-8 length", resolved)

    last = resolve_range({"lastBars": 4}, empty)
    check(last["start"]["bar"] == 1, "empty project last 4 bars start at 1", last)
    check(last["lengthBars"] == 4.0, "last 4 bars length", last)

    check(next_section_start_bar(empty) == 1, "empty next start")

    snapshot = {
        "tempo": 120.0,
        "timeSignature": {"numerator": 4, "denominator": 4},
        "lengthSeconds": 32.0,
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
        "tracks": [
            {
                "id": "track_1",
                "items": [{"id": "item_1", "startSeconds": 2.0, "lengthSeconds": 4.0}],
            }
        ],
        "selection": {
            "hasTimeSelection": True,
            "timeStartSeconds": 4.0,
            "timeEndSeconds": 12.0,
            "itemIds": ["item_1"],
            "trackIds": ["track_1"],
        },
    }
    check(next_section_start_bar(snapshot) == 17, "append after chorus")
    verse = resolve_range({"sectionName": "Verse"}, snapshot)
    check(verse["startSeconds"] == 0.0 and verse["lengthSeconds"] == 16.0, "verse span", verse)
    second = find_authoring_section(snapshot, section_type="chorus", occurrence=1)
    check(second["id"] == "section_c", "chorus by type")
    selected = resolve_range({"useSelection": True}, snapshot)
    check(selected["startSeconds"] == 4.0 and selected["lengthSeconds"] == 8.0, "time selection", selected)

    try:
        find_authoring_section(
            {
                "sections": [
                    {"id": "section_a", "name": "Verse", "type": "verse", "startSeconds": 0},
                    {"id": "section_b", "name": "Verse 2", "type": "verse", "startSeconds": 16},
                ]
            },
            section_type="verse",
        )
        fail("two verses must be ambiguous without occurrence")
    except RangeError as exc:
        check("Ambiguous" in str(exc), "ambiguous verse", str(exc))

    print("PASS: CB-02 range resolver")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
