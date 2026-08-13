#!/usr/bin/env python3
"""Send one structured command to the REAPER production OS extension."""

from __future__ import annotations

import argparse
import json
import socket
import sys
import time
import uuid

HOST = "127.0.0.1"
PORT = 19847
MAX_MESSAGE = 1024 * 1024


class ReaperClient:
    def __init__(self, host: str = HOST, port: int = PORT, timeout: float = 6.0) -> None:
        self.sock = socket.create_connection((host, port), timeout=timeout)
        self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self._buf = b""

    def close(self) -> None:
        try:
            self.sock.close()
        except OSError:
            pass

    def __enter__(self) -> "ReaperClient":
        return self

    def __exit__(self, *args: object) -> None:
        self.close()

    def request(self, command_type: str, parameters: dict | None = None, request_id: str | None = None) -> dict:
        envelope = {
            "requestId": request_id or f"req_{uuid.uuid4().hex[:12]}",
            "command": {"type": command_type},
        }
        if parameters is not None:
            envelope["command"]["parameters"] = parameters
        payload = (json.dumps(envelope, ensure_ascii=False) + "\n").encode("utf-8")
        self.sock.sendall(payload)
        return self._recv_json()

    def _recv_json(self) -> dict:
        while b"\n" not in self._buf:
            chunk = self.sock.recv(4096)
            if not chunk:
                raise ConnectionError("connection closed before a complete response")
            self._buf += chunk
            if len(self._buf) > MAX_MESSAGE:
                raise ValueError("response exceeded 1 MiB")
        line, _, self._buf = self._buf.partition(b"\n")
        return json.loads(line.decode("utf-8"))


def wait_for_server(host: str, port: int, seconds: float = 10.0) -> None:
    deadline = time.time() + seconds
    last_error: Exception | None = None
    while time.time() < deadline:
        try:
            with ReaperClient(host, port, timeout=1.0) as client:
                response = client.request("ping")
                if response.get("success") and response.get("result", {}).get("ok"):
                    return
                last_error = RuntimeError(f"unexpected ping response: {response}")
        except OSError as exc:
            last_error = exc
            time.sleep(0.2)
    raise ConnectionError(
        "could not reach reaper_production_os on "
        f"{host}:{port}. Is REAPER running with the extension loaded? ({last_error})"
    )


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Send a command to reaper_production_os")
    parser.add_argument("type", choices=["ping", "create_track", "get_project_state", "undo"])
    parser.add_argument("name", nargs="?", help="track name for create_track")
    parser.add_argument("--host", default=HOST)
    parser.add_argument("--port", type=int, default=PORT)
    args = parser.parse_args(argv)

    parameters = None
    if args.type == "create_track":
        if not args.name:
            parser.error("create_track requires a track name")
        parameters = {"name": args.name}

    with ReaperClient(args.host, args.port) as client:
        response = client.request(args.type, parameters)
    json.dump(response, sys.stdout, indent=2, ensure_ascii=False)
    sys.stdout.write("\n")
    return 0 if response.get("success") else 1


if __name__ == "__main__":
    raise SystemExit(main())
