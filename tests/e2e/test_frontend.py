#!/usr/bin/env python3
"""Acceptance test: Phase 12 local frontend API against a running REAPER."""

from __future__ import annotations

import json
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "clients" / "cli"))

from reaper_cmd import ReaperClient, wait_for_server  # noqa: E402

from agent.providers import MockLlmProvider  # noqa: E402
from agent.server import start_background, static_root  # noqa: E402
from agent.session import AgentSession  # noqa: E402


def fail(message: str, payload: object | None = None) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    if payload is not None:
        print(json.dumps(payload, indent=2, ensure_ascii=False, default=str), file=sys.stderr)
    raise SystemExit(1)


def close(actual: float, expected: float, tol: float = 0.05) -> bool:
    return abs(float(actual) - expected) <= tol


def http_json(port: int, path: str, method: str = "GET", payload: dict | None = None):
    data = None
    headers = {"Accept": "application/json"}
    if payload is not None or method == "POST":
        data = json.dumps(payload or {}).encode("utf-8")
        headers["Content-Type"] = "application/json"
    request = urllib.request.Request(
        f"http://127.0.0.1:{port}{path}",
        data=data,
        headers=headers,
        method=method,
    )
    try:
        with urllib.request.urlopen(request, timeout=25) as response:
            raw = response.read().decode("utf-8")
            ctype = response.headers.get("Content-Type") or ""
            if "application/json" in ctype:
                return response.status, json.loads(raw)
            return response.status, raw
    except urllib.error.HTTPError as exc:
        raw = exc.read().decode("utf-8")
        try:
            return exc.code, json.loads(raw)
        except json.JSONDecodeError:
            return exc.code, raw


def main() -> int:
    wait_for_server("127.0.0.1", 19847, seconds=10)

    with ReaperClient() as probe:
        ping = probe.request("ping")
        if not ping.get("success"):
            fail("ping failed", ping)
        probe.request("stop")
        baseline = probe.request("get_project_state")
        if not baseline.get("success"):
            fail("baseline state", baseline)
        baseline_tempo = float((baseline.get("result") or {}).get("tempo") or 120.0)
        baseline_tracks = {track["id"] for track in (baseline.get("result") or {}).get("tracks") or []}

    session = AgentSession(provider=MockLlmProvider())
    server, port = start_background(session, files=static_root(), quiet=True)
    try:
        deadline = time.time() + 2.0
        last_error: Exception | None = None
        while time.time() < deadline:
            try:
                http_json(port, "/api/status")
                last_error = None
                break
            except OSError as exc:
                last_error = exc
                time.sleep(0.05)
        if last_error is not None:
            fail(f"frontend HTTP server did not start: {last_error}")
        code, page = http_json(port, "/")
        if code != 200 or not isinstance(page, str) or "reaper-ai" not in page:
            fail("UI did not load", {"code": code, "page": page if isinstance(page, str) else page})
        if 'id="utterance"' not in page or "Undo" not in page:
            fail("UI missing chat/undo controls", page)

        code, status = http_json(port, "/api/status")
        if code != 200 or not isinstance(status, dict) or not status.get("connected"):
            fail("frontend is not connected to REAPER", status)
        if not status.get("extension"):
            fail("status should include the extension name", status)
        if not status.get("version"):
            fail("status should include the loaded extension version", status)

        code, tempo = http_json(port, "/api/chat", "POST", {"utterance": "Set tempo to 92."})
        if code != 200 or not isinstance(tempo, dict) or not tempo.get("success"):
            fail("Set tempo to 92. via frontend", tempo)
        if (tempo.get("commands") or [{}])[0].get("type") != "set_tempo":
            fail("plan should compile to set_tempo", tempo)
        if not close((tempo.get("project") or {}).get("tempo", -1), 92.0):
            fail("project summary tempo should be 92", tempo)

        code, project = http_json(port, "/api/project")
        if code != 200 or not isinstance(project, dict) or not close((project.get("project") or {}).get("tempo", -1), 92.0):
            fail("GET /api/project after tempo", project)

        code, piano = http_json(port, "/api/chat", "POST", {"utterance": "Create a piano track."})
        if code != 200 or not isinstance(piano, dict) or not piano.get("success"):
            fail("Create a piano track. via frontend", piano)
        names = [track.get("name") for track in (piano.get("project") or {}).get("tracks") or []]
        if "Piano" not in names:
            fail("project summary should list Piano", piano)

        code, undone = http_json(port, "/api/undo", "POST", {})
        if code != 200 or not isinstance(undone, dict) or not undone.get("success"):
            fail("POST /api/undo", undone)
        names = [track.get("name") for track in (undone.get("project") or {}).get("tracks") or []]
        if "Piano" in names:
            fail("undo should remove the piano track", undone)

        code, bad = http_json(port, "/api/chat", "POST", {"utterance": "synthesize a custom tape delay"})
        if code != 200 or not isinstance(bad, dict) or bad.get("success") is not False:
            fail("unsupported utterance should return an error payload", bad)
        error = bad.get("error") or {}
        if error.get("code") != "UNSUPPORTED_INTENT":
            fail("unsupported utterance code", bad)

        code, turns = http_json(port, "/api/turns")
        if code != 200 or not isinstance(turns, dict):
            fail("GET /api/turns", turns)
        if not any(turn.get("status") == "error" for turn in turns.get("turns") or []):
            fail("history should include the failed turn", turns)

        code, retry_empty = http_json(port, "/api/retry", "POST", {})
        if code != 200 or not isinstance(retry_empty, dict) or retry_empty.get("success") is not False:
            fail("retry of unsupported utterance should fail", retry_empty)
    finally:
        server.shutdown()
        server.server_close()
        session.close()

    with ReaperClient() as cleanup:
        restored = False
        for _ in range(8):
            state = cleanup.request("get_project_state")
            result = state.get("result") or {}
            track_ids = {track["id"] for track in result.get("tracks") or []}
            tempo_ok = close(float(result.get("tempo") or 0), baseline_tempo)
            if tempo_ok and track_ids == baseline_tracks:
                restored = True
                break
            undone = cleanup.request("undo")
            if not undone.get("success"):
                break
        if not restored:
            fail("could not restore baseline after frontend test", result)

    print("PASS: frontend UI + status + chat plan/result + undo + errors")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
