"""HTTP JSON API for the local frontend. Loopback agent service, not REAPER Command IR."""

from __future__ import annotations

import json
from typing import Any
from urllib.parse import urlparse

from agent.loop import AgentError
from agent.session import AgentSession

MAX_BODY_BYTES = 1024 * 1024

CORS_HEADERS = {
    "Access-Control-Allow-Origin": "*",
    "Access-Control-Allow-Methods": "GET, POST, OPTIONS",
    "Access-Control-Allow-Headers": "Content-Type",
}


def _json_response(status: int, payload: dict[str, Any]) -> tuple[int, dict[str, str], bytes]:
    body = json.dumps(payload, ensure_ascii=False).encode("utf-8")
    headers = {
        "Content-Type": "application/json; charset=utf-8",
        "Cache-Control": "no-store",
        **CORS_HEADERS,
    }
    return status, headers, body


def _error(status: int, code: str, message: str) -> tuple[int, dict[str, str], bytes]:
    return _json_response(status, {"success": False, "error": {"code": code, "message": message}})


def internal_error(message: str) -> tuple[int, dict[str, str], bytes]:
    return _error(500, "INTERNAL_ERROR", message)


def _normalize_path(raw_path: str) -> str:
    path = urlparse(raw_path).path
    if not path:
        return "/"
    if path != "/" and path.endswith("/"):
        path = path.rstrip("/")
    return path


def _read_utterance(body: bytes) -> str:
    if not body:
        raise AgentError("Request body is required.", "INVALID_REQUEST")
    try:
        payload = json.loads(body.decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError) as exc:
        raise AgentError(f"Body is not JSON: {exc}.", "INVALID_JSON") from exc
    if not isinstance(payload, dict):
        raise AgentError("Body must be a JSON object.", "INVALID_REQUEST")
    utterance = payload.get("utterance")
    if not isinstance(utterance, str):
        raise AgentError("utterance must be a string.", "INVALID_REQUEST")
    return utterance


def dispatch_api(
    session: AgentSession,
    method: str,
    path: str,
    body: bytes = b"",
) -> tuple[int, dict[str, str], bytes]:
    method = method.upper()
    path = _normalize_path(path)

    if method == "OPTIONS":
        return 204, dict(CORS_HEADERS), b""

    if len(body) > MAX_BODY_BYTES:
        return _error(413, "INVALID_REQUEST", "Request body exceeded 1 MiB.")

    if path == "/api/status":
        if method != "GET":
            return _error(405, "INVALID_REQUEST", "GET /api/status only.")
        return _json_response(200, {"success": True, **session.status()})

    if path == "/api/project":
        if method != "GET":
            return _error(405, "INVALID_REQUEST", "GET /api/project only.")
        status = session.status()
        if not status.get("connected"):
            return _json_response(
                200,
                {
                    "success": False,
                    "connected": False,
                    "project": status.get("project"),
                    "error": status.get("error")
                    or {"code": "REAPER_DISCONNECTED", "message": "REAPER is not connected."},
                },
            )
        return _json_response(200, {"success": True, "connected": True, "project": status.get("project")})

    if path in {"/api/turns", "/api/history"}:
        if method != "GET":
            return _error(405, "INVALID_REQUEST", "GET /api/turns only.")
        return _json_response(200, {"success": True, **session.history()})

    if path == "/api/chat":
        if method != "POST":
            return _error(405, "INVALID_REQUEST", "POST /api/chat only.")
        try:
            utterance = _read_utterance(body)
            result = session.chat(utterance)
        except AgentError as exc:
            return _error(400, exc.code, str(exc))
        return _json_response(200, result)

    if path == "/api/undo":
        if method != "POST":
            return _error(405, "INVALID_REQUEST", "POST /api/undo only.")
        return _json_response(200, session.undo())

    if path == "/api/redo":
        if method != "POST":
            return _error(405, "INVALID_REQUEST", "POST /api/redo only.")
        return _json_response(200, session.redo())

    if path == "/api/retry":
        if method != "POST":
            return _error(405, "INVALID_REQUEST", "POST /api/retry only.")
        try:
            result = session.retry()
        except AgentError as exc:
            return _error(400, exc.code, str(exc))
        return _json_response(200, result)

    if path.startswith("/api/"):
        return _error(404, "UNKNOWN_COMMAND", f"Unknown API path {path}.")

    return _error(404, "UNKNOWN_COMMAND", f"Not an API path: {path}.")
