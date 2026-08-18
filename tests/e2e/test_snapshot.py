#!/usr/bin/env python3
"""Acceptance: read-only ProjectSnapshot + compact context + undo (Phase 17)."""

from __future__ import annotations

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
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


def track_ids(state: dict) -> set[str]:
    return {track["id"] for track in state.get("tracks", [])}


def undo_fingerprint(client: ReaperClient) -> dict:
    history = require(client.request("get_history"), "history")
    snap = require(client.request("get_project_snapshot", {"attachAnalysis": False}), "snap fp")
    return {
        "historyCount": len((history.get("transactions") or [])),
        "undo": snap.get("undo"),
        "trackIds": sorted(track_ids(snap)),
        "tempo": snap.get("tempo"),
    }


def main() -> int:
    wait_for_server("127.0.0.1", 19847, seconds=10)
    with ReaperClient(timeout=25.0) as client:
        ping = require(client.request("ping"), "ping")
        if ping.get("version") != "0.18.0":
            fail("extension version should be 0.18.0", ping)

        require(client.request("stop"), "stop")
        first = undo_fingerprint(client)
        snap = require(client.request("get_project_snapshot", {"attachAnalysis": False, "pluginLimit": 32}), "snapshot")
        if snap.get("kind") != "ProjectSnapshot" or snap.get("readOnly") is not True:
            fail("snapshot kind/readOnly", snap)
        if "selection" not in snap or "tracks" not in snap or "history" not in snap:
            fail("snapshot missing composed fields", snap)
        context = snap.get("context") if isinstance(snap.get("context"), dict) else {}
        if context.get("kind") != "ProjectContext" or context.get("readOnly") is not True:
            fail("snapshot must include compact ProjectContext", snap)
        if snap.get("tracks") and context.get("tracks"):
            first_item = ((context["tracks"][0].get("items") or [{}])[0])
            if "notes" in first_item:
                fail("compact context must not embed full MIDI notes", first_item)
        second = undo_fingerprint(client)
        if first != second:
            fail("repeated snapshot must not mutate undo/history/tracks", {"first": first, "second": second})

        selected = require(client.request("get_selected_context"), "selected context")
        if selected.get("kind") != "SelectedContext":
            fail("selected context kind", selected)

        missing = client.request("get_section_context", {"sectionType": "chorus", "occurrence": 32})
        if missing.get("success") or (missing.get("error") or {}).get("code") != "SECTION_NOT_FOUND":
            fail("missing section should be SECTION_NOT_FOUND", missing)

        created = require(client.request("create_track", {"name": "AI Snapshot Probe"}), "create probe")
        track_id = created["trackId"]
        before_vol = require(client.request("get_project_snapshot", {"attachAnalysis": False}), "before vol")
        probe = next(t for t in before_vol["tracks"] if t["id"] == track_id)
        require(client.request("set_track_volume", {"trackId": track_id, "volume": 0.5}), "set volume")
        after_vol = require(client.request("get_project_snapshot", {"attachAnalysis": False}), "after vol")
        changed = next(t for t in after_vol["tracks"] if t["id"] == track_id)
        if abs(float(changed.get("volume") or 0) - 0.5) > 1e-6:
            fail("snapshot should show new volume", changed)
        require(client.request("undo"), "undo volume")
        restored = require(client.request("get_project_snapshot", {"attachAnalysis": False}), "restored vol")
        back = next(t for t in restored["tracks"] if t["id"] == track_id)
        if abs(float(back.get("volume") or 0) - float(probe.get("volume") or 1)) > 1e-4:
            fail("undo should restore volume in snapshot", {"before": probe, "after": back})
        require(client.request("undo"), "undo create")
        final = require(client.request("get_project_state"), "final")
        if track_id in track_ids(final):
            fail("probe track should be gone", final)

    print("PASS: Phase 17 project snapshot / context / read-only / undo")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
