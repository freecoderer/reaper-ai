#!/usr/bin/env python3
"""Acceptance: CB-02 project authoring — sections update and bar ranges."""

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
    result = response.get("result")
    if not isinstance(result, dict):
        fail(f"{label} missing result", response)
    return result


def find_section(state: dict, section_id: str) -> dict | None:
    for section in state.get("sections") or []:
        if section.get("id") == section_id:
            return section
    return None


def main() -> int:
    wait_for_server("127.0.0.1", 19847)
    with ReaperClient("127.0.0.1", 19847, timeout=8.0) as client:
        ping = require(client.request("ping"), "ping")
        if ping.get("version") != "0.19.0":
            fail("extension version should be 0.19.0", ping)

        created = require(
            client.request(
                "create_section",
                {
                    "name": "Verse",
                    "type": "verse",
                    "start": {"bar": 1, "beat": 1, "tick": 0},
                    "lengthBars": 8,
                },
            ),
            "create_section",
        )
        section_id = created.get("sectionId")
        if not isinstance(section_id, str) or not section_id.startswith("section_"):
            fail("create_section should return sectionId", created)

        updated = require(
            client.request(
                "update_section",
                {"sectionId": section_id, "name": "Dream Verse", "lengthBars": 16},
            ),
            "update_section",
        )
        if updated.get("name") != "Dream Verse":
            fail("update_section should rename", updated)
        if abs(float(updated.get("lengthBars") or 0) - 16.0) > 0.05:
            fail("update_section should resize to 16 bars", updated)

        after = require(client.request("get_project_snapshot", {"attachAnalysis": False}), "snapshot")
        live = find_section(after, section_id)
        if not live or live.get("name") != "Dream Verse":
            fail("snapshot should show renamed section", live)

        require(client.request("undo"), "undo")
        restored = require(client.request("get_project_snapshot", {"attachAnalysis": False}), "snapshot after undo")
        live = find_section(restored, section_id)
        if live and live.get("name") == "Dream Verse":
            fail("undo should restore previous section name", live)

        require(client.request("undo"), "undo create_section")

    print("PASS: CB-02 project authoring")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
