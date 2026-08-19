#!/usr/bin/env python3
"""Acceptance test: plugin registry + FX inspection / mutation (Phase 14)."""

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


def close(actual: float, expected: float, tol: float = 1e-4) -> bool:
    return abs(float(actual) - expected) <= tol


def find_track(state: dict, track_id: str) -> dict | None:
    for track in state.get("tracks", []):
        if track.get("id") == track_id:
            return track
    return None


def find_plugin(plugins: list, needle: str) -> dict | None:
    want = needle.lower()
    for plugin in plugins:
        blob = " ".join(
            [
                str(plugin.get("name") or ""),
                str(plugin.get("shortName") or ""),
                str(plugin.get("ident") or ""),
            ]
        ).lower()
        if want in blob:
            return plugin
    return None


def pick_param(params: list) -> dict | None:
    skip = ("bypass", "wet", "delta", "delta/wet")
    for param in params:
        name = str(param.get("name") or "").lower()
        if any(token in name for token in skip):
            continue
        try:
            lo = float(param.get("min", 0.0))
            hi = float(param.get("max", 1.0))
        except (TypeError, ValueError):
            continue
        if hi > lo:
            return param
    return params[0] if params else None


def target_value(param: dict) -> float:
    lo = float(param.get("min", 0.0))
    hi = float(param.get("max", 1.0))
    current = float(param.get("value", lo))
    mid = lo + (hi - lo) * 0.25
    alt = lo + (hi - lo) * 0.75
    return alt if abs(current - mid) < abs(current - alt) else mid


def main() -> int:
    wait_for_server("127.0.0.1", 19847, seconds=10)

    with ReaperClient(timeout=25.0) as client:
        ping = require(client.request("ping"), "ping")
        if ping.get("version") != "0.19.0":
            fail("extension version should be 0.19.0", ping)

        require(client.request("stop"), "stop")
        baseline = require(client.request("get_project_state"), "baseline")
        baseline_ids = {track["id"] for track in baseline.get("tracks", [])}

        plugins = require(client.request("get_installed_plugins", {"query": "ReaEQ"}), "get_installed_plugins")
        reaeq = find_plugin(plugins.get("plugins") or [], "reaeq")
        if not reaeq:
            all_plugins = require(client.request("get_installed_plugins"), "get_installed_plugins all")
            reaeq = find_plugin(all_plugins.get("plugins") or [], "reaeq")
        if not reaeq:
            fail("installed plugins should include ReaEQ", plugins)
        if not str(reaeq.get("pluginId") or "").startswith("plugin_"):
            fail("ReaEQ pluginId should be plugin_...", reaeq)
        if "eq" not in (reaeq.get("capabilities") or []):
            fail("ReaEQ should be tagged with eq capability", reaeq)

        missing_plugin = client.request(
            "insert_fx",
            {"trackId": "track_does_not_exist", "name": "ReaEQ"},
        )
        if missing_plugin.get("success") or missing_plugin.get("error", {}).get("code") != "TRACK_NOT_FOUND":
            fail("expected TRACK_NOT_FOUND for insert_fx on missing track", missing_plugin)

        created = require(client.request("create_track", {"name": "AI FX Track"}), "create_track")
        track_id = created.get("trackId")
        if not track_id:
            fail("create_track did not return trackId", created)

        unknown = client.request(
            "insert_fx",
            {"trackId": track_id, "name": "DefinitelyNotARealPluginXYZ"},
        )
        if unknown.get("success") or unknown.get("error", {}).get("code") != "PLUGIN_NOT_FOUND":
            fail("expected PLUGIN_NOT_FOUND for unknown FX", unknown)

        inserted = require(
            client.request("insert_fx", {"trackId": track_id, "name": "ReaEQ"}),
            "insert_fx ReaEQ",
        )
        fx_id = inserted.get("fxId") or inserted.get("id")
        if not fx_id or not str(fx_id).startswith("fx_"):
            fail("insert_fx should return fxId", inserted)
        if "reaeq" not in str(inserted.get("name") or "").lower():
            fail("inserted FX should be ReaEQ", inserted)
        if inserted.get("enabled") is False:
            fail("inserted FX should be enabled", inserted)

        state = require(client.request("get_project_state"), "after insert")
        track = find_track(state, track_id)
        if not track:
            fail("created track missing from inspector", state)
        inspector_fx = None
        for item in track.get("fx") or []:
            if item.get("id") == fx_id or "reaeq" in str(item.get("name") or "").lower():
                inspector_fx = item
                break
        if not inspector_fx:
            fail("get_project_state should include inserted ReaEQ", track)
        if inspector_fx.get("id") != fx_id:
            fail("inspector FX id should match insert_fx", inspector_fx)
        if not inspector_fx.get("pluginId"):
            fail("inspector FX should include pluginId", inspector_fx)

        chain = require(client.request("get_fx_chain", {"trackId": track_id}), "get_fx_chain")
        if not any(item.get("fxId") == fx_id or item.get("id") == fx_id for item in chain.get("fx") or []):
            fail("get_fx_chain should list the inserted FX", chain)

        params_result = require(
            client.request("get_fx_parameters", {"trackId": track_id, "fxId": fx_id}),
            "get_fx_parameters",
        )
        param = pick_param(params_result.get("parameters") or [])
        if not param:
            fail("ReaEQ should expose parameters", params_result)
        original = float(param["value"])
        wanted = target_value(param)
        if close(wanted, original):
            wanted = float(param["max"]) if not close(original, float(param["max"])) else float(param["min"])

        missing_fx = client.request(
            "set_fx_parameter",
            {"trackId": track_id, "fxId": "fx_does_not_exist", "paramIndex": 0, "value": wanted},
        )
        if missing_fx.get("success") or missing_fx.get("error", {}).get("code") != "FX_NOT_FOUND":
            fail("expected FX_NOT_FOUND for missing fxId", missing_fx)

        missing_param = client.request(
            "set_fx_parameter",
            {"trackId": track_id, "fxId": fx_id, "paramName": "no_such_parameter_zzz", "value": wanted},
        )
        if missing_param.get("success") or missing_param.get("error", {}).get("code") != "PARAM_NOT_FOUND":
            fail("expected PARAM_NOT_FOUND for unknown parameter", missing_param)

        changed = require(
            client.request(
                "set_fx_parameter",
                {
                    "trackId": track_id,
                    "fxId": fx_id,
                    "paramIndex": param["index"],
                    "value": wanted,
                },
            ),
            "set_fx_parameter",
        )
        if close(float(changed.get("value")), original) and not close(wanted, original):
            fail("set_fx_parameter should change the value", changed)

        after_set = require(
            client.request("get_fx_parameters", {"trackId": track_id, "fxId": fx_id}),
            "get_fx_parameters after set",
        )
        updated = None
        for item in after_set.get("parameters") or []:
            if item.get("index") == param["index"]:
                updated = item
                break
        if not updated or close(float(updated["value"]), original):
            fail("parameter value should persist in get_fx_parameters", after_set)

        undone = require(client.request("undo"), "undo parameter")
        if "FX parameter" not in str(undone.get("label") or ""):
            fail("undo label should mention FX parameter", undone)

        restored_params = require(
            client.request("get_fx_parameters", {"trackId": track_id, "fxId": fx_id}),
            "get_fx_parameters after undo",
        )
        restored = None
        for item in restored_params.get("parameters") or []:
            if item.get("index") == param["index"]:
                restored = item
                break
        if not restored or not close(float(restored["value"]), original, tol=0.02):
            fail("undo should restore the previous FX parameter", restored_params)

        disabled = require(
            client.request("disable_fx", {"trackId": track_id, "fxId": fx_id}),
            "disable_fx",
        )
        if disabled.get("enabled") is not False:
            fail("disable_fx should set enabled false", disabled)
        state_disabled = require(client.request("get_project_state"), "after disable")
        track_disabled = find_track(state_disabled, track_id)
        match = next((item for item in (track_disabled or {}).get("fx") or [] if item.get("id") == fx_id), None)
        if not match or match.get("enabled") is not False:
            fail("inspector should show FX disabled", track_disabled)

        enabled = require(
            client.request("enable_fx", {"trackId": track_id, "fxId": fx_id}),
            "enable_fx",
        )
        if enabled.get("enabled") is False:
            fail("enable_fx should set enabled true", enabled)

        if reaeq.get("pluginId"):
            by_id = require(
                client.request(
                    "insert_fx",
                    {"trackId": track_id, "pluginId": reaeq["pluginId"]},
                ),
                "insert_fx by pluginId",
            )
            if not str(by_id.get("fxId") or "").startswith("fx_"):
                fail("pluginId insert should return fxId", by_id)
            require(client.request("undo"), "undo pluginId insert")

        removed = require(
            client.request("remove_fx", {"trackId": track_id, "fxId": fx_id}),
            "remove_fx",
        )
        if not removed.get("deleted"):
            fail("remove_fx should report deleted", removed)
        after_remove = require(client.request("get_fx_chain", {"trackId": track_id}), "chain after remove")
        if any(item.get("id") == fx_id or item.get("fxId") == fx_id for item in after_remove.get("fx") or []):
            fail("removed FX should be gone from the chain", after_remove)

        require(client.request("undo"), "undo remove")
        restored_chain = require(client.request("get_fx_chain", {"trackId": track_id}), "chain after undo remove")
        if not any("reaeq" in str(item.get("name") or "").lower() for item in restored_chain.get("fx") or []):
            fail("undo should restore the removed FX", restored_chain)

        restored_state = require(client.request("get_project_state"), "cleanup")
        while {track["id"] for track in restored_state.get("tracks", [])} - baseline_ids:
            undone_one = client.request("undo")
            if not undone_one.get("success"):
                fail("could not restore baseline tracks", restored_state)
            restored_state = require(client.request("get_project_state"), "cleanup loop")

        print("PASS: plugin registry / insert FX / inspect / set parameter / enable / remove / undo")
        return 0


if __name__ == "__main__":
    raise SystemExit(main())
