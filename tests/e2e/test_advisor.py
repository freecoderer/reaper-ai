#!/usr/bin/env python3
"""Acceptance: Phase 19 advisor is read-only against a running REAPER."""

from __future__ import annotations

import json
import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "clients" / "cli"))

from agent.mcp.tools_read import call_read  # noqa: E402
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


def ids(rows: list | None) -> set[str]:
    found: set[str] = set()
    for row in rows or []:
        if isinstance(row, dict) and isinstance(row.get("id"), str):
            found.add(row["id"])
    return found


def fingerprint(snapshot: dict) -> dict:
    return {
        "undo": snapshot.get("undo"),
        "tempo": snapshot.get("tempo"),
        "tracks": sorted(ids(snapshot.get("tracks"))),
        "sections": sorted(ids(snapshot.get("sections"))),
    }


def main() -> int:
    os.environ["REAPER_HOST"] = os.environ.get("REAPER_HOST") or "127.0.0.1"
    os.environ["REAPER_PORT"] = os.environ.get("REAPER_PORT") or "19847"
    host = os.environ["REAPER_HOST"]
    port = int(os.environ["REAPER_PORT"])
    wait_for_server(host, port, seconds=10)

    def request_fn(command_type: str, parameters: dict | None = None) -> dict:
        with ReaperClient(host, port, timeout=25.0) as client:
            return client.request(command_type, parameters)

    ping = require(request_fn("ping"), "ping")
    if ping.get("version") != "0.18.0":
        fail("extension version should be 0.18.0", ping)

    before = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
    fp_before = fingerprint(before)

    advice = call_read("advise_project", {"question": "What key is this?", "attachAnalysis": True}, request_fn)
    if advice.get("mutated") is not False or advice.get("readOnly") is not True:
        fail("advise_project must be read-only", advice)
    if not any(row.get("kind") in {"FACT", "INFERENCE"} for row in advice.get("observations") or []):
        fail("key advice should label FACT or INFERENCE", advice)
    if any(row.get("apply") is True for row in advice.get("suggestions") or []):
        fail("suggestions must not be applied", advice)

    after_key = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
    if fingerprint(after_key) != fp_before:
        fail("what key is this? must not change the project", {"before": fp_before, "after": fingerprint(after_key)})

    review = call_read("advise_project", {"question": "Analyze this project."}, request_fn)
    if review.get("mutated") is not False:
        fail("analyze must not mutate", review)
    kinds = {row.get("kind") for row in (review.get("observations") or []) + (review.get("problems") or []) + (review.get("suggestions") or [])}
    if not kinds.issubset({"FACT", "INFERENCE", "SUGGESTION"}):
        fail("advice kinds must be FACT/INFERENCE/SUGGESTION", review)

    after = call_read("get_project_snapshot", {"attachAnalysis": False}, request_fn)
    if fingerprint(after) != fp_before:
        fail("advisor must leave snapshot unchanged", {"before": fp_before, "after": fingerprint(after)})

    print("PASS: Phase 19 advisor e2e")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
