"""stdio MCP server: Hermes/Codex adapter over existing Command IR.

Framing is MCP stdio (Content-Length headers). This process never talks to
raw REAPER APIs.
"""

from __future__ import annotations

import json
import sys
from typing import Any, BinaryIO

from agent.mcp.reaper_client import ReaperConfigError, request
from agent.mcp.tools_read import READ_TOOLS, call_read
from agent.mcp.tools_write import WRITE_TOOLS, call_write

SERVER_VERSION = "0.16.0"
PROTOCOL_VERSION = "2024-11-05"
READ_NAMES = {tool["name"] for tool in READ_TOOLS}
WRITE_NAMES = {tool["name"] for tool in WRITE_TOOLS}


def all_tools() -> list[dict[str, Any]]:
    return [*READ_TOOLS, *WRITE_TOOLS]


def handle_request(message: dict[str, Any]) -> dict[str, Any] | None:
    method = message.get("method")
    msg_id = message.get("id")
    params = message.get("params") if isinstance(message.get("params"), dict) else {}

    if method in {"notifications/initialized", "initialized", "notifications/cancelled"}:
        return None
    if msg_id is None:
        return None

    try:
        if method == "initialize":
            result: Any = {
                "protocolVersion": PROTOCOL_VERSION,
                "capabilities": {"tools": {"listChanged": False}},
                "serverInfo": {"name": "reaper-ai", "version": SERVER_VERSION},
                "instructions": (
                    "REAPER production tools. Read ProjectSnapshot before edits. "
                    "Read-only tools must never mutate. Action tools compile through "
                    "existing Command IR."
                ),
            }
        elif method == "ping":
            result = {}
        elif method == "tools/list":
            result = {"tools": all_tools()}
        elif method == "tools/call":
            name = str(params.get("name") or "")
            arguments = params.get("arguments") if isinstance(params.get("arguments"), dict) else {}
            if name in READ_NAMES:
                payload = call_read(name, arguments, request)
            elif name in WRITE_NAMES:
                payload = call_write(name, arguments, request)
            else:
                raise RuntimeError(f"Unknown tool: {name}")
            result = {
                "content": [{"type": "text", "text": json.dumps(payload, ensure_ascii=False)}],
                "structuredContent": payload,
                "isError": False,
            }
        else:
            return {
                "jsonrpc": "2.0",
                "id": msg_id,
                "error": {"code": -32601, "message": f"Method not found: {method}"},
            }
        return {"jsonrpc": "2.0", "id": msg_id, "result": result}
    except ReaperConfigError as exc:
        return _tool_or_error(method, msg_id, str(exc))
    except Exception as exc:
        return _tool_or_error(method, msg_id, str(exc))


def _tool_or_error(method: Any, msg_id: Any, text: str) -> dict[str, Any]:
    if method == "tools/call":
        return {
            "jsonrpc": "2.0",
            "id": msg_id,
            "result": {
                "content": [{"type": "text", "text": text}],
                "isError": True,
            },
        }
    return {"jsonrpc": "2.0", "id": msg_id, "error": {"code": -32000, "message": text}}


def _read_message(stdin: BinaryIO) -> dict[str, Any] | None:
    headers: dict[str, str] = {}
    while True:
        line = stdin.readline()
        if line == b"":
            return None
        if line in (b"\n", b"\r\n"):
            break
        decoded = line.decode("ascii", errors="replace")
        if ":" in decoded:
            key, value = decoded.split(":", 1)
            headers[key.strip().lower()] = value.strip()
    length_raw = headers.get("content-length")
    if not length_raw:
        return None
    raw = stdin.read(int(length_raw))
    if not raw:
        return None
    payload = json.loads(raw.decode("utf-8"))
    if not isinstance(payload, dict):
        raise ValueError("MCP message must be a JSON object")
    return payload


def _write_message(stdout: BinaryIO, message: dict[str, Any]) -> None:
    body = json.dumps(message, ensure_ascii=False).encode("utf-8")
    stdout.write(f"Content-Length: {len(body)}\r\n\r\n".encode("ascii"))
    stdout.write(body)
    stdout.flush()


def serve(stdin: BinaryIO | None = None, stdout: BinaryIO | None = None) -> int:
    stdin_buf = stdin or sys.stdin.buffer
    stdout_buf = stdout or sys.stdout.buffer
    while True:
        try:
            message = _read_message(stdin_buf)
        except Exception as exc:
            _write_message(
                stdout_buf,
                {"jsonrpc": "2.0", "id": None, "error": {"code": -32700, "message": str(exc)}},
            )
            continue
        if message is None:
            return 0
        response = handle_request(message)
        if response is not None:
            _write_message(stdout_buf, response)


def main() -> int:
    return serve()


if __name__ == "__main__":
    raise SystemExit(main())
