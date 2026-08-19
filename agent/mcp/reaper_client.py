"""Command IR client for the MCP adapter. Host comes from REAPER_HOST."""

from __future__ import annotations

import os
import sys
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[2]
CLI = ROOT / "clients" / "cli"
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
if str(CLI) not in sys.path:
    sys.path.insert(0, str(CLI))

from reaper_cmd import ReaperClient  # noqa: E402

DEFAULT_PORT = 19847
DEFAULT_TIMEOUT = 25.0
MIX_TIMEOUT = 130.0
COMPARE_MIX_TIMEOUT = 190.0
APPLY_MASTER_TIMEOUT = 190.0
INSTALL_PLUGIN_TIMEOUT = 120.0


class ReaperConfigError(RuntimeError):
    pass


class ReaperDisconnected(RuntimeError):
    def __init__(self, message: str) -> None:
        super().__init__(message)
        self.code = "REAPER_DISCONNECTED"


def _parse_env_file(path: Path) -> None:
    if not path.is_file():
        return
    try:
        text = path.read_text(encoding="utf-8")
    except OSError:
        return
    for raw in text.splitlines():
        line = raw.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue
        key, _, value = line.partition("=")
        key = key.strip()
        value = value.strip().strip('"').strip("'")
        if key and key not in os.environ:
            os.environ[key] = value


def load_reaper_env() -> None:
    """Fill missing REAPER_* keys from isolated profile/env files.

    Never reads the default ~/.hermes/.env (Telegram / personal profile).
    Existing process environment always wins.
    """
    home = Path.home()
    _parse_env_file(home / ".hermes" / "profiles" / "reaper" / ".env")
    _parse_env_file(home / ".config" / "reaper-ai" / "reaper.env")
    _parse_env_file(ROOT / ".env")


def reaper_host(*, load_files: bool = True) -> str:
    if load_files:
        load_reaper_env()
    host = os.environ.get("REAPER_HOST", "").strip()
    if not host:
        raise ReaperConfigError(
            "REAPER_HOST is not set. Point it at the Tailscale (or other private) "
            "address of the Windows REAPER machine. Do not assume localhost."
        )
    return host


def reaper_port() -> int:
    load_reaper_env()
    raw = os.environ.get("REAPER_PORT", str(DEFAULT_PORT)).strip()
    try:
        port = int(raw)
    except ValueError as exc:
        raise ReaperConfigError(f"REAPER_PORT is not an integer: {raw!r}") from exc
    if port < 1 or port > 65535:
        raise ReaperConfigError("REAPER_PORT must be 1–65535.")
    return port


def connect(timeout: float = DEFAULT_TIMEOUT) -> ReaperClient:
    return ReaperClient(reaper_host(), reaper_port(), timeout=timeout)


def request(command_type: str, parameters: dict[str, Any] | None = None, timeout: float = DEFAULT_TIMEOUT) -> dict[str, Any]:
    try:
        with connect(timeout=timeout) as client:
            return client.request(command_type, parameters)
    except ReaperConfigError:
        raise
    except (OSError, ConnectionError, TimeoutError) as exc:
        raise ReaperDisconnected(f"REAPER unreachable: {exc}") from exc
