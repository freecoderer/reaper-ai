#!/usr/bin/env python3
"""Phase 24: DSP Graph IR validation. Invalid graphs fail; never emit JSFX."""

from __future__ import annotations

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "clients" / "cli"))

from reaper_cmd import ReaperClient, wait_for_server  # noqa: E402

FIXTURES = ROOT / "tests" / "fixtures" / "dsp"
FORBIDDEN_KEYS = {
    "jsfx",
    "eel",
    "cpp",
    "c++",
    "pluginsource",
    "generatedsource",
    "shader",
}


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
    path = FIXTURES / name
    return json.loads(path.read_text(encoding="utf-8"))


def collect_keys(value: object, found: list[str]) -> None:
    if isinstance(value, dict):
        for key, nested in value.items():
            found.append(str(key))
            collect_keys(nested, found)
    elif isinstance(value, list):
        for nested in value:
            collect_keys(nested, found)


def assert_no_jsfx_source(payload: object, label: str) -> None:
    keys: list[str] = []
    collect_keys(payload, keys)
    for key in keys:
        folded = "".join(ch for ch in key.lower() if ch.isalnum())
        if key == "emittedJsfx":
            continue
        if folded in FORBIDDEN_KEYS:
            fail(f"{label} must not contain executable field {key}", payload)
    blob = json.dumps(payload)
    if "@sample" in blob or "desc:" in blob:
        fail(f"{label} must not contain JSFX source", payload)


def main() -> int:
    wait_for_server("127.0.0.1", 19847, seconds=10)

    with ReaperClient(timeout=8.0) as client:
        ping = require(client.request("ping"), "ping")
        if ping.get("version") != "0.18.0":
            fail("extension version should be 0.18.0", ping)

        melting = require(
            client.request("validate_dsp_graph", {"graph": load_fixture("pass_melting_echo.json")}),
            "melting echo",
        )
        if melting.get("ok") is not True:
            fail("Melting Echo fixture must pass", melting)
        if melting.get("emittedJsfx") is not False:
            fail("validation must never emit JSFX", melting)
        if int(melting.get("nodeCount") or 0) != 4:
            fail("Melting Echo should report 4 nodes", melting)
        assert_no_jsfx_source(melting, "melting echo")

        delay_cycle = require(
            client.request("validate_dsp_graph", {"graph": load_fixture("pass_delay_cycle.json")}),
            "delay cycle",
        )
        if delay_cycle.get("ok") is not True:
            fail("delay cycle fixture must pass", delay_cycle)
        assert_no_jsfx_source(delay_cycle, "delay cycle")

        unknown = client.request("validate_dsp_graph", {"graph": load_fixture("fail_unknown_type.json")})
        if unknown.get("success"):
            fail("unknown node type must be rejected", unknown)
        code = (unknown.get("error") or {}).get("code")
        if code != "DSP_GRAPH_INVALID":
            fail("unknown type should be DSP_GRAPH_INVALID", unknown)
        assert_no_jsfx_source(unknown, "unknown type")

        sneaky = client.request("validate_dsp_graph", {"graph": load_fixture("fail_jsfx_field.json")})
        if sneaky.get("success"):
            fail("executable jsfx field must be rejected", sneaky)
        if (sneaky.get("error") or {}).get("code") != "DSP_GRAPH_INVALID":
            fail("jsfx field should be DSP_GRAPH_INVALID", sneaky)
        assert_no_jsfx_source(sneaky, "jsfx field")

        cycle = client.request("validate_dsp_graph", {"graph": load_fixture("fail_silent_cycle.json")})
        if cycle.get("success"):
            fail("silent audio cycle must be rejected", cycle)
        if (cycle.get("error") or {}).get("code") != "DSP_GRAPH_INVALID":
            fail("silent cycle should be DSP_GRAPH_INVALID", cycle)

    print("PASS: DSP graph validation rejects invalid graphs and never emits JSFX")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
