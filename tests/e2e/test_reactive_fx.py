#!/usr/bin/env python3
"""Phase 26: kick-triggered generated FX + sidechain send + undo."""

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


def find_track(state: dict, track_id: str) -> dict | None:
    for track in state.get("tracks") or []:
        if track.get("id") == track_id:
            return track
    return None


def sidechain_send(track: dict | None, dest_track_id: str) -> dict | None:
    for send in (track or {}).get("sends") or []:
        if not isinstance(send, dict):
            continue
        if send.get("destTrackId") == dest_track_id and int(send.get("destChannel") or 0) == 2:
            return send
    return None


def main() -> int:
    wait_for_server("127.0.0.1", 19847, seconds=10)

    with ReaperClient(timeout=25.0) as client:
        ping = require(client.request("ping"), "ping")
        if ping.get("version") != "0.18.0":
            fail("extension version should be 0.18.0", ping)

        kick = require(client.request("create_track", {"name": "Kick"}), "create kick")
        kick_id = kick.get("trackId")
        guitar = require(client.request("create_track", {"name": "Guitar"}), "create guitar")
        guitar_id = guitar.get("trackId")
        if not isinstance(kick_id, str) or not kick_id.startswith("track_"):
            fail("kick should return trackId", kick)
        if not isinstance(guitar_id, str) or not guitar_id.startswith("track_"):
            fail("guitar should return trackId", guitar)

        missing = client.request("insert_generated_fx", {"trackId": guitar_id, "intent": "darken_on_kick"})
        if missing.get("success"):
            fail("sidechain graph without sourceTrackId must fail", missing)
        if (missing.get("error") or {}).get("code") != "VALIDATION_ERROR":
            fail("missing sourceTrackId should be VALIDATION_ERROR", missing)

        inserted = require(
            client.request(
                "insert_generated_fx",
                {"trackId": guitar_id, "intent": "darken_on_kick", "sourceTrackId": kick_id},
            ),
            "insert_generated_fx darken_on_kick",
        )
        fx_id = inserted.get("fxId") or inserted.get("id")
        if not fx_id:
            fail("insert_generated_fx should return fxId", inserted)
        if inserted.get("emittedJsfx") is not True:
            fail("insert should report emittedJsfx true", inserted)
        if inserted.get("reactive") is not True:
            fail("kick darken should be marked reactive", inserted)
        if inserted.get("sourceTrackId") != kick_id:
            fail("result should echo sourceTrackId", inserted)
        if int(inserted.get("destChannel") or -1) != 2:
            fail("sidechain destChannel should be 2 (channels 3/4)", inserted)
        blob = json.dumps(inserted)
        if "@sample" in blob or "desc:" in blob:
            fail("Command IR result must not include JSFX source", inserted)

        state = require(client.request("get_project_state"), "inspector after reactive insert")
        guitar_track = find_track(state, guitar_id)
        match = next((item for item in (guitar_track or {}).get("fx") or [] if item.get("id") == fx_id), None)
        if not match:
            fail("inspector should list the generated FX on guitar", guitar_track)
        kick_track = find_track(state, kick_id)
        send = sidechain_send(kick_track, guitar_id)
        if not send:
            fail("kick should send to guitar destChannel 2", kick_track)

        undone = require(client.request("undo"), "undo reactive insert")
        if "reactive" not in str(undone.get("label") or "").lower():
            fail("undo label should mention reactive FX", undone)

        after = require(client.request("get_project_state"), "after undo reactive insert")
        guitar_after = find_track(after, guitar_id)
        leftover_fx = next((item for item in (guitar_after or {}).get("fx") or [] if item.get("id") == fx_id), None)
        if leftover_fx:
            fail("undo should remove the generated FX", guitar_after)
        kick_after = find_track(after, kick_id)
        leftover_send = sidechain_send(kick_after, guitar_id)
        if leftover_send:
            fail("undo should remove the sidechain send", kick_after)

        require(client.request("undo"), "undo create guitar")
        require(client.request("undo"), "undo create kick")

    print("PASS: reactive generated FX, sidechain send, and undo")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
