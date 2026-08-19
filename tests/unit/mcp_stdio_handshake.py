#!/usr/bin/env python3
"""Protocol-level MCP stdio handshake for python -m agent.mcp.

Spawns the server as a subprocess and speaks newline-delimited JSON-RPC,
the same framing Hermes v0.20.x uses via mcp.client.stdio.
"""

from __future__ import annotations

import json
import os
import subprocess
import sys
import threading
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[2]
EXPECTED_TOOLS = {
    "get_project_snapshot",
    "get_selected_context",
    "get_section_context",
    "analyze_selected_midi",
    "analyze_selected_audio",
    "resolve_target",
    "resolve_musical_context",
    "advise_project",
    "list_project_versions",
    "diff_project_versions",
    "analyze_mix",
    "compare_mix",
    "validate_dsp_graph",
    "plan_production_workflow",
    "check_reaper",
    "get_last_observation",
    "list_plugin_allowlist",
    "insert_generated_fx",
    "set_effect_macro",
    "insert_reactive_fx",
    "apply_project_settings",
    "create_track",
    "update_track",
    "create_section",
    "update_section",
    "create_chord_progression",
    "apply_mix",
    "apply_master",
    "apply_sound",
    "apply_effect_automation",
    "apply_arrangement",
    "create_accompaniment",
    "create_midi_part",
    "melody_create",
    "melody_simplify",
    "melody_replace_range",
    "apply_production_plan",
    "apply_production_workflow",
    "install_plugin",
    "apply_advice",
    "capture_project_version",
    "restore_project_version",
    "undo",
    "redo",
}


def fail(message: str, payload: object | None = None) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    if payload is not None:
        print(payload if isinstance(payload, str) else json.dumps(payload, indent=2), file=sys.stderr)
    raise SystemExit(1)


def _send(proc: subprocess.Popen[bytes], message: dict[str, Any]) -> None:
    line = json.dumps(message, ensure_ascii=False, separators=(",", ":")) + "\n"
    assert proc.stdin is not None
    proc.stdin.write(line.encode("utf-8"))
    proc.stdin.flush()


def _read_line(proc: subprocess.Popen[bytes], timeout: float, label: str) -> bytes:
    bucket: list[bytes] = []

    def _run() -> None:
        assert proc.stdout is not None
        bucket.append(proc.stdout.readline())

    thread = threading.Thread(target=_run, daemon=True)
    thread.start()
    thread.join(timeout)
    if thread.is_alive():
        _stop(proc)
        fail(f"timed out waiting for {label}")
    if not bucket or bucket[0] == b"":
        stderr = _drain_stderr(proc)
        _stop(proc)
        fail(f"EOF on stdout while waiting for {label}", stderr.decode("utf-8", errors="replace"))
    return bucket[0]


def _drain_stderr(proc: subprocess.Popen[bytes]) -> bytes:
    if proc.stderr is None:
        return b""
    try:
        return proc.stderr.read() or b""
    except Exception:
        return b""


def _stop(proc: subprocess.Popen[bytes]) -> None:
    if proc.stdin:
        try:
            proc.stdin.close()
        except Exception:
            pass
    try:
        proc.wait(timeout=3)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait(timeout=3)


def _require_jsonrpc_line(raw: bytes, stdout_parts: list[bytes], label: str) -> dict[str, Any]:
    stdout_parts.append(raw)
    text = raw.decode("utf-8")
    if "Content-Length" in text or "content-length" in text.lower():
        fail(f"{label}: Content-Length framing is not MCP stdio", text)
    stripped = text.strip()
    if not stripped:
        fail(f"{label}: empty stdout line", text)
    try:
        message = json.loads(stripped)
    except json.JSONDecodeError:
        fail(f"{label}: stdout is not JSON-RPC", text)
    if not isinstance(message, dict) or message.get("jsonrpc") != "2.0":
        fail(f"{label}: not a JSON-RPC 2.0 object", message)
    return message


def _recv_response(
    proc: subprocess.Popen[bytes],
    msg_id: int,
    timeout: float,
    label: str,
    stdout_parts: list[bytes],
) -> dict[str, Any]:
    while True:
        raw = _read_line(proc, timeout, label)
        message = _require_jsonrpc_line(raw, stdout_parts, label)
        if message.get("id") == msg_id or message.get("id") == str(msg_id):
            return message
        if "id" not in message:
            continue
        fail(f"{label}: unexpected JSON-RPC id {message.get('id')!r}", message)


def run_handshake(python: str | None = None, cwd: Path | None = None) -> dict[str, Any]:
    root = cwd or ROOT
    exe = python or sys.executable
    env = os.environ.copy()
    env["PYTHONPATH"] = str(root)
    env["PYTHONUNBUFFERED"] = "1"
    env["PYTHONUTF8"] = "1"
    proc = subprocess.Popen(
        [exe, "-m", "agent.mcp"],
        cwd=str(root),
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        env=env,
        bufsize=0,
    )
    stdout_parts: list[bytes] = []
    stderr_box: list[bytes] = []

    def _collect_stderr() -> None:
        assert proc.stderr is not None
        stderr_box.append(proc.stderr.read() or b"")

    stderr_thread = threading.Thread(target=_collect_stderr, daemon=True)
    stderr_thread.start()
    try:
        if proc.poll() is not None:
            fail("MCP subprocess exited before initialize", (stderr_box[0] if stderr_box else b"").decode("utf-8", errors="replace"))

        _send(
            proc,
            {
                "jsonrpc": "2.0",
                "id": 1,
                "method": "initialize",
                "params": {
                    "protocolVersion": "2025-03-26",
                    "capabilities": {},
                    "clientInfo": {"name": "reaper-ai-handshake", "version": "0.0.1"},
                },
            },
        )
        init = _recv_response(proc, 1, 15.0, "initialize", stdout_parts)
        if "error" in init:
            fail("initialize returned JSON-RPC error", init)
        result = init.get("result")
        if not isinstance(result, dict):
            fail("initialize missing result", init)
        server = result.get("serverInfo") if isinstance(result.get("serverInfo"), dict) else {}
        if server.get("name") != "reaper-ai":
            fail("initialize serverInfo.name", init)
        if "protocolVersion" not in result:
            fail("initialize missing protocolVersion", init)

        _send(proc, {"jsonrpc": "2.0", "method": "notifications/initialized", "params": {}})

        _send(proc, {"jsonrpc": "2.0", "id": 2, "method": "tools/list", "params": {}})
        listed = _recv_response(proc, 2, 8.0, "tools/list", stdout_parts)
        if "error" in listed:
            fail("tools/list returned JSON-RPC error", listed)
        tools = listed.get("result", {}).get("tools") if isinstance(listed.get("result"), dict) else None
        if not isinstance(tools, list):
            fail("tools/list missing tools", listed)
        names = {tool.get("name") for tool in tools if isinstance(tool, dict)}
        if names != EXPECTED_TOOLS:
            fail("tools/list names", {"expected": sorted(EXPECTED_TOOLS), "got": sorted(names)})

        if proc.poll() is not None:
            fail("subprocess exited after tools/list", listed)

        _send(proc, {"jsonrpc": "2.0", "id": 3, "method": "ping"})
        pong = _recv_response(proc, 3, 8.0, "ping", stdout_parts)
        if "error" in pong:
            fail("ping returned JSON-RPC error", pong)
        if proc.poll() is not None:
            fail("subprocess exited after ping", pong)
    except Exception:
        if proc.poll() is None:
            _stop(proc)
        stderr_thread.join(timeout=2)
        raise
    else:
        _stop(proc)
        stderr_thread.join(timeout=2)

    stdout = b"".join(stdout_parts)
    stderr = stderr_box[0] if stderr_box else b""
    combined = stdout + stderr
    if b"Content-Length" in combined or b"content-length:" in combined.lower():
        fail("Content-Length appeared on stdio", combined.decode("utf-8", errors="replace"))
    for raw_line in stdout.splitlines():
        if not raw_line.strip():
            continue
        _require_jsonrpc_line(raw_line + b"\n", [], "stdout scan")
    return {
        "tools": sorted(EXPECTED_TOOLS),
        "stdout_messages": len(stdout_parts),
        "stderr_bytes": len(stderr),
    }


def main() -> int:
    info = run_handshake()
    print("PASS: MCP stdio initialize + tools/list handshake")
    print(json.dumps(info, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
