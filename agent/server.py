"""Local agent HTTP server: UI + JSON API on loopback.

    python -m agent.server
"""

from __future__ import annotations

import argparse
import mimetypes
import os
import sys
import threading
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Any
from urllib.parse import unquote, urlparse

ROOT = Path(__file__).resolve().parent.parent
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from agent.http_api import CORS_HEADERS, MAX_BODY_BYTES, dispatch_api, internal_error  # noqa: E402
from agent.providers import MockLlmProvider, OpenAICompatProvider  # noqa: E402
from agent.session import AgentSession  # noqa: E402

DEFAULT_HOST = "127.0.0.1"
DEFAULT_PORT = 19848


def _provider(use_llm: bool, use_mock: bool):
    if use_mock:
        return MockLlmProvider()
    if use_llm or os.environ.get("RPOS_LLM_API_KEY"):
        return OpenAICompatProvider()
    return None


def static_root() -> Path:
    dist = ROOT / "frontend" / "app" / "dist"
    if (dist / "index.html").is_file():
        return dist
    return ROOT / "frontend" / "static"


def _safe_file(root: Path, url_path: str) -> Path | None:
    relative = unquote(urlparse(url_path).path)
    if relative in {"", "/"}:
        relative = "/index.html"
    relative = relative.lstrip("/")
    root = root.resolve()
    candidate = (root / relative).resolve()
    try:
        candidate.relative_to(root)
    except ValueError:
        return None
    if candidate.is_file():
        return candidate
    if candidate.is_dir() and (candidate / "index.html").is_file():
        return candidate / "index.html"
    if Path(relative).suffix:
        return None
    index = root / "index.html"
    if index.is_file() and not relative.startswith("api/"):
        return index
    return None


def make_handler(session: AgentSession, files: Path, quiet: bool = False) -> type[BaseHTTPRequestHandler]:
    class Handler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, format: str, *args: Any) -> None:
            if quiet:
                return
            super().log_message(format, *args)

        def _write(self, status: int, headers: dict[str, str], body: bytes) -> None:
            self.send_response(status)
            for key, value in headers.items():
                self.send_header(key, value)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Connection", "close")
            self.end_headers()
            if self.command != "HEAD" and body:
                self.wfile.write(body)

        def _body(self) -> bytes:
            try:
                length = int(self.headers.get("Content-Length") or 0)
            except ValueError:
                return b""
            if length <= 0:
                return b""
            if length > MAX_BODY_BYTES:
                self.rfile.read(min(length, 65536))
                return b"x" * (MAX_BODY_BYTES + 1)
            return self.rfile.read(length)

        def _dispatch_api(self) -> None:
            try:
                body = self._body() if self.command in {"POST", "PUT", "PATCH"} else b""
                status, headers, payload = dispatch_api(session, self.command, self.path, body)
            except Exception as exc:
                status, headers, payload = internal_error(str(exc))
            self._write(status, headers, payload)

        def _dispatch_static(self) -> None:
            target = _safe_file(files, self.path)
            if target is None:
                self._write(
                    404,
                    {"Content-Type": "text/plain; charset=utf-8", **CORS_HEADERS},
                    b"Not found.\n",
                )
                return
            mime, _ = mimetypes.guess_type(str(target))
            data = target.read_bytes()
            headers = {
                "Content-Type": mime or "application/octet-stream",
                "Cache-Control": "no-store",
            }
            self._write(200, headers, data)

        def do_OPTIONS(self) -> None:  # noqa: N802
            if _is_api(self.path):
                self._dispatch_api()
                return
            self._write(204, dict(CORS_HEADERS), b"")

        def do_GET(self) -> None:  # noqa: N802
            if _is_api(self.path):
                self._dispatch_api()
                return
            self._dispatch_static()

        def do_HEAD(self) -> None:  # noqa: N802
            self.do_GET()

        def do_POST(self) -> None:  # noqa: N802
            if _is_api(self.path):
                self._dispatch_api()
                return
            self._write(404, {"Content-Type": "text/plain; charset=utf-8"}, b"Not found.\n")

    return Handler


def _is_api(path: str) -> bool:
    parsed = urlparse(path).path
    return parsed == "/api" or parsed.startswith("/api/")


class LoopbackHTTPServer(ThreadingHTTPServer):
    allow_reuse_address = True
    daemon_threads = True


def serve(
    session: AgentSession,
    host: str = DEFAULT_HOST,
    port: int = DEFAULT_PORT,
    files: Path | None = None,
    quiet: bool = False,
) -> ThreadingHTTPServer:
    root = files if files is not None else static_root()
    handler = make_handler(session, root, quiet=quiet)
    server = LoopbackHTTPServer((host, port), handler)
    return server


def start_background(
    session: AgentSession,
    host: str = DEFAULT_HOST,
    port: int = 0,
    files: Path | None = None,
    quiet: bool = True,
) -> tuple[ThreadingHTTPServer, int]:
    server = serve(session, host=host, port=port, files=files, quiet=quiet)
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    bound = int(server.server_address[1])
    return server, bound


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Local web UI for the reaper-ai agent.")
    parser.add_argument("--host", default=DEFAULT_HOST)
    parser.add_argument("--port", type=int, default=DEFAULT_PORT)
    parser.add_argument("--reaper-host", default="127.0.0.1")
    parser.add_argument("--reaper-port", type=int, default=19847)
    parser.add_argument("--llm", action="store_true", help="use RPOS_LLM_* OpenAI-compatible provider")
    parser.add_argument("--mock", action="store_true", help="use canned Production IR fixtures")
    parser.add_argument("--open", action="store_true", help="open the UI in a browser")
    parsed = parser.parse_args(argv)

    if parsed.host not in {"127.0.0.1", "localhost", "::1"}:
        print("Refusing to bind off loopback.", file=sys.stderr)
        return 2

    provider = _provider(parsed.llm, parsed.mock)
    session = AgentSession(host=parsed.reaper_host, port=parsed.reaper_port, provider=provider)
    files = static_root()
    server = serve(session, host=parsed.host, port=parsed.port, files=files)
    url = f"http://{parsed.host}:{parsed.port}/"
    print(f"reaper-ai frontend on {url}")
    print(f"static root: {files}")
    print(f"REAPER IPC: {parsed.reaper_host}:{parsed.reaper_port}")
    print(f"planner: {_provider_label(provider)}")
    if parsed.open:
        webbrowser.open(url)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print()
    finally:
        server.shutdown()
        session.close()
    return 0


def _provider_label(provider: object | None) -> str:
    if provider is None:
        return "matcher"
    return type(provider).__name__


if __name__ == "__main__":
    raise SystemExit(main())
