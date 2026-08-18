#!/usr/bin/env python3
"""Unit tests for the Phase 12 agent HTTP frontend. No REAPER required."""

from __future__ import annotations

import json
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

from agent.http_api import dispatch_api  # noqa: E402
from agent.server import start_background, static_root  # noqa: E402
from agent.session import AgentSession  # noqa: E402
from agent.summary import summarize_project  # noqa: E402


def fail(message: str, payload: object | None = None) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    if payload is not None:
        print(json.dumps(payload, indent=2, ensure_ascii=False, default=str), file=sys.stderr)
    raise SystemExit(1)


def check(cond: bool, message: str, payload: object | None = None) -> None:
    if not cond:
        fail(message, payload)


class FakeReaper:
    def __init__(self) -> None:
        self.tempo = 120.0
        self.tracks: list[dict] = []
        self.history: list[tuple[str, object]] = []

    def request(self, command_type: str, parameters: dict | None = None, request_id: str | None = None) -> dict:
        parameters = parameters or {}
        if command_type == "ping":
            return {
                "success": True,
                "result": {"ok": True, "extension": "reaper_production_os", "version": "0.18.0"},
            }
        if command_type == "get_project_state":
            return {
                "success": True,
                "result": {
                    "tempo": self.tempo,
                    "timeSignature": {"numerator": 4, "denominator": 4},
                    "lengthSeconds": 0.0,
                    "transport": {"playing": False, "paused": False, "recording": False},
                    "tracks": self.tracks,
                    "sections": [],
                    "markers": [],
                    "regions": [],
                },
            }
        if command_type == "set_tempo":
            self.history.append(("tempo", self.tempo))
            self.tempo = float(parameters["bpm"])
            return {"success": True, "result": {"tempo": self.tempo}}
        if command_type == "create_track":
            self.history.append(("tracks", [dict(track) for track in self.tracks]))
            track = {
                "id": f"track_{len(self.tracks) + 1:03d}",
                "index": len(self.tracks),
                "name": parameters["name"],
                "volume": 1.0,
                "pan": 0.0,
                "mute": False,
                "solo": False,
                "items": [{"id": "item_hidden", "notes": [{"pitch": 60}]}],
            }
            self.tracks.append(track)
            result = dict(track)
            result["trackId"] = track["id"]
            return {"success": True, "result": result}
        if command_type == "undo":
            if not self.history:
                return {
                    "success": False,
                    "error": {"code": "NOTHING_TO_UNDO", "message": "Nothing to undo."},
                }
            kind, value = self.history.pop()
            if kind == "tempo":
                self.tempo = float(value)  # type: ignore[arg-type]
            else:
                self.tracks = list(value)  # type: ignore[arg-type]
            return {"success": True, "result": {"undone": True, "label": "AI: Undo"}}
        if command_type == "redo":
            return {
                "success": False,
                "error": {"code": "NOTHING_TO_REDO", "message": "Nothing to redo."},
            }
        return {"success": False, "error": {"code": "UNKNOWN_COMMAND", "message": command_type}}


class DeadReaper:
    def request(self, command_type: str, parameters: dict | None = None, request_id: str | None = None) -> dict:
        raise ConnectionError("refused")


def _decode(status: int, headers: dict[str, str], body: bytes) -> tuple[int, dict]:
    payload = json.loads(body.decode("utf-8")) if body else {}
    check(isinstance(payload, dict), "API body must be an object", payload)
    return status, payload


def http_json(port: int, path: str, method: str = "GET", payload: dict | None = None) -> tuple[int, dict | str]:
    data = None
    headers = {"Accept": "application/json"}
    if payload is not None:
        data = json.dumps(payload).encode("utf-8")
        headers["Content-Type"] = "application/json"
    request = urllib.request.Request(
        f"http://127.0.0.1:{port}{path}",
        data=data,
        headers=headers,
        method=method,
    )
    try:
        with urllib.request.urlopen(request, timeout=5) as response:
            raw = response.read().decode("utf-8")
            if "application/json" in (response.headers.get("Content-Type") or ""):
                return response.status, json.loads(raw)
            return response.status, raw
    except urllib.error.HTTPError as exc:
        raw = exc.read().decode("utf-8")
        try:
            return exc.code, json.loads(raw)
        except json.JSONDecodeError:
            return exc.code, raw


def main() -> int:
    summary = summarize_project(
        {
            "tempo": 92,
            "timeSignature": {"numerator": 4, "denominator": 4},
            "tracks": [
                {
                    "id": "track_1",
                    "name": "Piano",
                    "volume": 1.0,
                    "items": [{"id": "item_1", "notes": [{"pitch": 62}]}],
                }
            ],
            "sections": [{"id": "section_1", "name": "Chorus", "type": "chorus", "startBar": 1, "lengthBars": 8}],
        }
    )
    check(summary["tempo"] == 92, "summary tempo", summary)
    check(summary["timeSignature"] == "4/4", "summary meter", summary)
    check(summary["tracks"][0]["itemCount"] == 1, "summary itemCount", summary)
    check("items" not in summary["tracks"][0], "summary must omit MIDI notes", summary)
    check(summary["sections"][0]["type"] == "chorus", "summary section", summary)

    session = AgentSession(client=FakeReaper(), provider=None)
    status_code, status = _decode(*dispatch_api(session, "GET", "/api/status"))
    check(status_code == 200, "status http", status)
    check(status.get("connected") is True, "fake reaper connected", status)
    check(status.get("version") == "0.18.0", "status version", status)
    check(status.get("project", {}).get("tempo") == 120.0, "status tempo", status)

    _, chat = _decode(*dispatch_api(session, "POST", "/api/chat", json.dumps({"utterance": "Set tempo to 92."}).encode()))
    check(chat.get("success") is True, "tempo chat", chat)
    check(chat.get("commands", [{}])[0].get("type") == "set_tempo", "tempo command in result", chat)
    check((chat.get("plan") or {}).get("intents", [{}])[0].get("type") == "SetTempo", "tempo plan", chat)
    check(chat.get("project", {}).get("tempo") == 92.0, "project after tempo", chat)

    _, piano = _decode(
        *dispatch_api(session, "POST", "/api/chat", json.dumps({"utterance": "Create a piano track."}).encode())
    )
    check(piano.get("success") is True, "piano chat", piano)
    check(piano.get("results", [{}])[0].get("name") == "Piano", "piano result", piano)
    tracks = (piano.get("project") or {}).get("tracks") or []
    check(len(tracks) == 1 and tracks[0]["name"] == "Piano", "piano in summary", piano)
    check("notes" not in tracks[0], "frontend summary hides notes", tracks)

    _, undone = _decode(*dispatch_api(session, "POST", "/api/undo", b""))
    check(undone.get("success") is True, "undo", undone)
    check((undone.get("project") or {}).get("trackCount") == 0, "undo removes piano", undone)

    _, unknown = _decode(
        *dispatch_api(
            session,
            "POST",
            "/api/chat",
            json.dumps({"utterance": "synthesize a custom tape delay"}).encode(),
        )
    )
    check(unknown.get("success") is False, "unknown utterance fails", unknown)
    check((unknown.get("error") or {}).get("code") == "UNSUPPORTED_INTENT", "unsupported code", unknown)

    _, retry = _decode(*dispatch_api(session, "POST", "/api/retry", b"{}"))
    check(retry.get("success") is False, "retry unknown still fails", retry)
    check(retry.get("utterance") == "synthesize a custom tape delay", "retry repeats last utterance", retry)

    _, empty = _decode(*dispatch_api(session, "POST", "/api/chat", json.dumps({"utterance": "  "}).encode()))
    check(empty.get("success") is False, "empty utterance", empty)
    check((empty.get("error") or {}).get("code") == "INVALID_PLAN", "empty code", empty)

    _, missing = _decode(*dispatch_api(session, "POST", "/api/chat", b"{}"))
    check(missing.get("success") is False, "missing utterance", missing)

    dead = AgentSession(client=DeadReaper(), provider=None)
    _, down = _decode(*dispatch_api(dead, "GET", "/api/status"))
    check(down.get("connected") is False, "dead client disconnected", down)
    check((down.get("error") or {}).get("code") == "REAPER_DISCONNECTED", "disconnect code", down)

    live = AgentSession(client=FakeReaper(), provider=None)
    server, port = start_background(live, files=static_root(), quiet=True)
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
            fail(f"http server did not start: {last_error}")
        code, page = http_json(port, "/")
        check(code == 200, "ui http", page)
        check(isinstance(page, str) and "reaper-ai" in page, "ui title", page)
        check(isinstance(page, str) and 'id="utterance"' in page, "ui chat input", page)
        check(isinstance(page, str) and "Undo" in page, "ui undo", page)

        code, payload = http_json(port, "/api/status")
        check(code == 200 and isinstance(payload, dict) and payload.get("connected"), "http status", payload)

        code, payload = http_json(port, "/api/chat", "POST", {"utterance": "Set tempo to 92."})
        check(code == 200 and isinstance(payload, dict) and payload.get("success"), "http chat", payload)
        check(isinstance(payload, dict) and payload.get("project", {}).get("tempo") == 92.0, "http tempo", payload)

        code, payload = http_json(port, "/api/project")
        check(code == 200 and isinstance(payload, dict) and payload.get("project", {}).get("tempo") == 92.0, "http project", payload)

        code, payload = http_json(port, "/api/undo", "POST", {})
        check(code == 200 and isinstance(payload, dict) and payload.get("success"), "http undo", payload)

        code, payload = http_json(port, "/api/turns")
        check(code == 200 and isinstance(payload, dict), "http turns", payload)
        assert isinstance(payload, dict)
        roles = [turn.get("role") for turn in payload.get("turns") or []]
        check("user" in roles and "assistant" in roles, "turns include both roles", payload)
    finally:
        server.shutdown()
        server.server_close()
        live.close()

    print("PASS: Phase 12 frontend API / project summary / static UI")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
