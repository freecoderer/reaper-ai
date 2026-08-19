#!/usr/bin/env python3
"""Phase 22: native render + mix analysis. Chorus must measure bigger than verse."""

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


def main() -> int:
    wait_for_server("127.0.0.1", 19847, seconds=10)

    with ReaperClient(timeout=190.0) as client:
        ping = require(client.request("ping"), "ping")
        if ping.get("version") != "0.18.0":
            fail("extension version should be 0.18.0", ping)

        require(client.request("stop"), "stop")
        baseline = require(client.request("get_project_state"), "baseline")
        tempo = float(baseline.get("tempo") or 120.0)
        length = float(baseline.get("lengthSeconds") or 0.0)
        bar_seconds = 4.0 * (60.0 / tempo)
        start = length + bar_seconds

        created = require(client.request("create_track", {"name": "AI Mix Probe"}), "create_track")
        track_id = created.get("trackId")
        if not isinstance(track_id, str) or not track_id.startswith("track_"):
            fail("create_track should return trackId", created)
        require(client.request("set_track_volume", {"trackId": track_id, "volume": 1.0}), "volume")

        fx = require(client.request("insert_fx", {"trackId": track_id, "name": "ReaSynth"}), "insert ReaSynth")
        if "reasynth" not in str(fx.get("name") or "").lower() and "synth" not in str(fx.get("name") or "").lower():
            fail("expected ReaSynth on mix probe track", fx)

        verse = require(
            client.request(
                "create_section",
                {
                    "name": "MixAnalysisVerse",
                    "type": "verse",
                    "startSeconds": start,
                    "lengthBars": 4,
                },
            ),
            "create verse",
        )
        chorus = require(
            client.request(
                "create_section",
                {
                    "name": "MixAnalysisChorus",
                    "type": "chorus",
                    "startSeconds": start + 4 * bar_seconds,
                    "lengthBars": 4,
                },
            ),
            "create chorus",
        )
        verse_id = verse.get("sectionId")
        chorus_id = chorus.get("sectionId")
        if not isinstance(verse_id, str) or not isinstance(chorus_id, str):
            fail("sections should return ids", {"verse": verse, "chorus": chorus})

        item = require(
            client.request(
                "create_midi_item",
                {"trackId": track_id, "startSeconds": start, "lengthBars": 8},
            ),
            "midi item",
        )
        item_id = item.get("itemId")
        if not isinstance(item_id, str):
            fail("create_midi_item should return itemId", item)

        for bar in range(4):
            require(
                client.request(
                    "insert_midi_note",
                    {
                        "itemId": item_id,
                        "pitch": 60,
                        "velocity": 36,
                        "startSeconds": start + bar * bar_seconds,
                        "lengthBeats": 2,
                    },
                ),
                f"verse note {bar}",
            )
            require(
                client.request(
                    "insert_midi_note",
                    {
                        "itemId": item_id,
                        "pitch": 60,
                        "velocity": 112,
                        "startSeconds": start + (4 + bar) * bar_seconds,
                        "lengthBeats": 2,
                    },
                ),
                f"chorus note {bar}",
            )

        compared = require(
            client.request(
                "compare_mix",
                {
                    "a": {"scope": "section", "sectionId": verse_id},
                    "b": {"scope": "section", "sectionId": chorus_id},
                    "intent": "bigger",
                },
            ),
            "compare_mix verse vs chorus",
        )
        if compared.get("ok") is not True:
            fail("compare_mix should succeed", compared)
        if compared.get("intentPassed") is not True:
            fail("chorus should measure bigger than verse", compared)
        delta = (compared.get("delta") or {}).get("integratedLufs")
        if not isinstance(delta, (int, float)) or float(delta) < 0.8:
            fail("chorus should be at least 0.8 LU louder", compared)
        evidence = compared.get("evidence") or []
        if not evidence:
            fail("bigger intent should include evidence", compared)

        verse_mix = require(
            client.request("analyze_mix", {"scope": "section", "sectionId": verse_id}),
            "analyze verse",
        )
        if verse_mix.get("ok") is not True or verse_mix.get("silent"):
            fail("verse render should be audible", verse_mix)

        silent = client.request(
            "analyze_mix",
            {"scope": "range", "startSeconds": 80000.0, "lengthSeconds": 1.0},
        )
        if silent.get("success"):
            fail("empty far-future range must not report mix success", silent)
        code = (silent.get("error") or {}).get("code")
        if code not in {"SILENT_RENDER", "RENDER_FAILED", "AUDIO_READ_ERROR", "VALIDATION_ERROR"}:
            fail("empty range should fail closed", silent)

        print("PASS: mix analysis e2e (chorus measures bigger than verse)")
        return 0


if __name__ == "__main__":
    raise SystemExit(main())
