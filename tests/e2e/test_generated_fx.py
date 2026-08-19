#!/usr/bin/env python3
"""Phase 25: DSP Graph → JSFX compiler → insert generated FX → SetEffectMacro → undo."""

from __future__ import annotations

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "clients" / "cli"))

from reaper_cmd import ReaperClient, wait_for_server  # noqa: E402

FIXTURES = ROOT / "tests" / "fixtures" / "dsp"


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


def load_fixture(name: str) -> dict:
    return json.loads((FIXTURES / name).read_text(encoding="utf-8"))


def find_track(state: dict, track_id: str) -> dict | None:
    for track in state.get("tracks") or []:
        if track.get("id") == track_id:
            return track
    return None


def macro_names(payload: dict) -> set[str]:
    names = set()
    for item in payload.get("macros") or []:
        if isinstance(item, dict) and item.get("name"):
            names.add(str(item["name"]))
    for item in payload.get("parameters") or []:
        if isinstance(item, dict) and item.get("name"):
            names.add(str(item["name"]))
    return names


def find_named_param(payload: dict, name: str) -> dict | None:
    want = name.lower()
    for item in payload.get("parameters") or []:
        if isinstance(item, dict) and want in str(item.get("name") or "").lower():
            return item
    return None


def main() -> int:
    wait_for_server("127.0.0.1", 19847, seconds=10)

    with ReaperClient(timeout=25.0) as client:
        ping = require(client.request("ping"), "ping")
        if ping.get("version") != "0.18.0":
            fail("extension version should be 0.18.0", ping)

        validated = require(
            client.request("validate_dsp_graph", {"graph": load_fixture("pass_melting_echo.json")}),
            "validate_dsp_graph still offline",
        )
        if validated.get("emittedJsfx") is not False:
            fail("validate_dsp_graph must keep emittedJsfx false", validated)
        blob = json.dumps(validated)
        if "@sample" in blob or "desc:" in blob:
            fail("validate_dsp_graph must not return JSFX source", validated)

        created = require(client.request("create_track", {"name": "AI Generated FX"}), "create_track")
        track_id = created.get("trackId")
        if not isinstance(track_id, str) or not track_id.startswith("track_"):
            fail("create_track should return trackId", created)

        sneaky = client.request(
            "insert_generated_fx",
            {"trackId": track_id, "graph": load_fixture("fail_jsfx_field.json")},
        )
        if sneaky.get("success"):
            fail("executable jsfx field must not insert", sneaky)
        if (sneaky.get("error") or {}).get("code") != "DSP_GRAPH_INVALID":
            fail("invalid graph should be DSP_GRAPH_INVALID", sneaky)

        inserted = require(
            client.request("insert_generated_fx", {"trackId": track_id, "intent": "dark_tape_delay"}),
            "insert_generated_fx dark tape delay",
        )
        fx_id = inserted.get("fxId") or inserted.get("id")
        if not fx_id:
            fail("insert_generated_fx should return fxId", inserted)
        if inserted.get("emittedJsfx") is not True:
            fail("insert should report emittedJsfx true (file written, source not in payload)", inserted)
        if "@sample" in json.dumps(inserted) or "desc:" in json.dumps(inserted):
            fail("Command IR result must not include JSFX source", inserted)
        if not inserted.get("sourceHash"):
            fail("insert should return sourceHash", inserted)
        names = macro_names(inserted)
        for expected in ("Melt", "Instability", "Darkness", "Feedback", "Mix"):
            if expected not in names:
                fail(f"generated FX should expose {expected}", inserted)

        state = require(client.request("get_project_state"), "inspector after insert")
        track = find_track(state, track_id)
        match = next((item for item in (track or {}).get("fx") or [] if item.get("id") == fx_id), None)
        if not match:
            fail("inspector should list the generated FX", track)

        params = require(
            client.request("get_fx_parameters", {"trackId": track_id, "fxId": fx_id}),
            "get_fx_parameters",
        )
        instability = find_named_param(params, "Instability")
        if not instability:
            fail("Instability slider should be inspectable", params)

        before = float(instability["value"])
        raised = require(
            client.request(
                "set_effect_macro",
                {"trackId": track_id, "fxId": fx_id, "macro": "Instability", "amount": 0.15},
            ),
            "set_effect_macro Instability",
        )
        after = float(raised.get("value"))
        previous = float(raised.get("previousValue", before))
        if after <= previous:
            fail("increase instability should raise the slider", raised)

        undone_macro = require(client.request("undo"), "undo macro")
        if "macro" not in str(undone_macro.get("label") or "").lower() and "parameter" not in str(
            undone_macro.get("label") or ""
        ).lower():
            fail("undo label should mention effect macro", undone_macro)

        restored = require(
            client.request("get_fx_parameters", {"trackId": track_id, "fxId": fx_id}),
            "parameters after undo macro",
        )
        restored_inst = find_named_param(restored, "Instability")
        if not restored_inst:
            fail("Instability should still exist after undo", restored)
        if abs(float(restored_inst["value"]) - previous) > 0.05:
            fail("undo should restore Instability", restored)

        require(client.request("undo"), "undo insert")
        after_insert_undo = require(client.request("get_project_state"), "after undo insert")
        track_after = find_track(after_insert_undo, track_id)
        leftover = next((item for item in (track_after or {}).get("fx") or [] if item.get("id") == fx_id), None)
        if leftover:
            fail("undo should remove the generated FX", track_after)

        require(client.request("undo"), "undo create_track")

    print("PASS: generated JSFX insert, macros, and undo")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
