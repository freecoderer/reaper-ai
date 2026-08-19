#!/usr/bin/env python3
"""Phase 23: mastering MVP. Streaming+dynamic must measure before/after and undo."""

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


def fx_names(rows: object) -> list[str]:
    if not isinstance(rows, list):
        return []
    names: list[str] = []
    for row in rows:
        if isinstance(row, dict):
            names.append(str(row.get("name") or "").lower())
    return names


def has_limit(names: list[str]) -> bool:
    return any("limit" in name or "realimit" in name for name in names)


def lufs_of(payload: dict) -> float:
    loudness = payload.get("loudness") if isinstance(payload.get("loudness"), dict) else {}
    value = loudness.get("integratedLufs")
    if not isinstance(value, (int, float)):
        fail("missing integratedLufs", payload)
    return float(value)


def main() -> int:
    wait_for_server("127.0.0.1", 19847, seconds=10)

    with ReaperClient(timeout=190.0) as client:
        ping = require(client.request("ping"), "ping")
        if ping.get("version") != "0.18.0":
            fail("extension version should be 0.18.0", ping)

        require(client.request("stop"), "stop")
        empty = client.request(
            "apply_master",
            {"intent": "streaming", "scope": "range", "startSeconds": 80000.0, "lengthSeconds": 1.0},
        )
        if empty.get("success"):
            fail("empty far-future range must not report master success", empty)
        code = (empty.get("error") or {}).get("code")
        if code not in {"SILENT_RENDER", "RENDER_FAILED", "AUDIO_READ_ERROR", "VALIDATION_ERROR"}:
            fail("empty range should fail closed", empty)

        baseline = require(client.request("get_project_state"), "baseline")
        tempo = float(baseline.get("tempo") or 120.0)
        length = float(baseline.get("lengthSeconds") or 0.0)
        bar_seconds = 4.0 * (60.0 / tempo)
        start = length + bar_seconds
        end = start + 4 * bar_seconds
        before_master = baseline.get("master") if isinstance(baseline.get("master"), dict) else {}
        volume_before = float(before_master.get("volume") or 1.0)
        fx_before = fx_names(before_master.get("fx"))

        created = require(client.request("create_track", {"name": "AI Master Probe"}), "create_track")
        track_id = created.get("trackId")
        if not isinstance(track_id, str) or not track_id.startswith("track_"):
            fail("create_track should return trackId", created)
        require(client.request("set_track_volume", {"trackId": track_id, "volume": 0.35}), "volume")

        fx = require(client.request("insert_fx", {"trackId": track_id, "name": "ReaSynth"}), "insert ReaSynth")
        if "reasynth" not in str(fx.get("name") or "").lower() and "synth" not in str(fx.get("name") or "").lower():
            fail("expected ReaSynth on master probe track", fx)

        item = require(
            client.request(
                "create_midi_item",
                {"trackId": track_id, "startSeconds": start, "lengthBars": 4},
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
                        "velocity": 48,
                        "startSeconds": start + bar * bar_seconds,
                        "lengthBeats": 2,
                    },
                ),
                f"note {bar}",
            )

        mastered = require(
            client.request(
                "apply_master",
                {
                    "intent": "streaming",
                    "keepDynamic": True,
                    "scope": "range",
                    "startSeconds": start,
                    "endSeconds": end,
                },
            ),
            "apply_master streaming",
        )
        if mastered.get("executed") is not True:
            fail("apply_master should execute", mastered)
        if mastered.get("dryRun") is True:
            fail("apply_master should not be dryRun", mastered)
        if mastered.get("intentPassed") is not True and mastered.get("verified") is not True:
            fail("streaming master should pass verification", mastered)

        before = mastered.get("before") if isinstance(mastered.get("before"), dict) else {}
        after = mastered.get("after") if isinstance(mastered.get("after"), dict) else {}
        before_lufs = lufs_of(before)
        after_lufs = lufs_of(after)
        if after_lufs + 0.05 < before_lufs and abs(after_lufs - (-14.0)) > abs(before_lufs - (-14.0)) + 0.05:
            fail("after loudness should move toward streaming target", mastered)

        peak = after.get("peak") if isinstance(after.get("peak"), dict) else {}
        true_peak = peak.get("truePeakDb")
        sample_db = peak.get("sampleDb")
        clipped = peak.get("clipped")
        if clipped is True:
            fail("mastered render must not clip", mastered)
        tp_ok = (isinstance(true_peak, (int, float)) and float(true_peak) <= -0.15) or (
            isinstance(sample_db, (int, float)) and float(sample_db) <= -0.15
        )
        if not tp_ok:
            fail("mastered true peak should stay below clipping", mastered)

        after_fx = fx_names(mastered.get("masterFxAfter"))
        if not has_limit(after_fx):
            fail("master chain should include ReaLimit", mastered)

        state_after = require(client.request("get_project_state"), "state after master")
        master_after = state_after.get("master") if isinstance(state_after.get("master"), dict) else {}
        if not has_limit(fx_names(master_after.get("fx"))):
            fail("inspector master.fx should include limiter", state_after)

        undone = require(client.request("undo"), "undo master")
        if undone.get("undone") is not True:
            fail("undo should restore mastering", undone)

        restored = require(client.request("get_project_state"), "state after undo")
        master_restored = restored.get("master") if isinstance(restored.get("master"), dict) else {}
        volume_restored = float(master_restored.get("volume") or 1.0)
        if abs(volume_restored - volume_before) > 0.02:
            fail("undo should restore master volume", {"before": volume_before, "after": volume_restored})
        fx_restored = fx_names(master_restored.get("fx"))
        if has_limit(fx_restored) != has_limit(fx_before):
            fail("undo should restore master FX", {"before": fx_before, "after": fx_restored})

        print("PASS: mastering e2e (streaming+dynamic measures and undoes)")
        return 0


if __name__ == "__main__":
    raise SystemExit(main())
