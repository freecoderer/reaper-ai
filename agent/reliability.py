"""Phase 28: honest failure, confirm for destructive bulk edits, connectivity.

Not a new C++ Command IR type. MCP/loop gates only.
"""

from __future__ import annotations

import re
import time
from typing import Any, Callable

from agent.text import normalize_utterance

RequestFn = Callable[[str, dict[str, Any] | None], dict[str, Any]]

DESTRUCTIVE_BULK = {
    "apply_master": (
        "Applies limiter/comp on the master bus for the whole mix. One undo restores."
    ),
    "restore_project_version": (
        "Writes stored tempo/volume/pan across matching tracks. One undo restores. "
        "Missing tracks/MIDI/FX are not recreated."
    ),
    "install_plugin": (
        "Copies an allowlisted plugin onto this REAPER machine (inbox or pinned https+sha256). "
        "Not undoable via REAPER undo. Does not search the web or click the FX browser."
    ),
}

_CHECK = re.compile(
    r"^(?:please\s+)?(?:check (?:whether |if )?(?:reaper|the daw) is connected|"
    r"is reaper connected|reaper (?:reachable|online|connected))\??$",
    re.IGNORECASE,
)
_CHECK_KO = re.compile(
    r"^(?:(?:리퍼|reaper)(?:가|는|은|이)?\s*)?(?:연결\s*(?:됐|되었|돼|인가|됐어|확인)|접속)\S*$",
)


class ConfirmRequired(RuntimeError):
    def __init__(self, tool: str, risk: str) -> None:
        super().__init__(
            f"CONFIRM_REQUIRED: {tool} is a destructive bulk edit. {risk} "
            "Pass confirm=true after the user agrees. dryRun plans without mutating."
        )
        self.code = "CONFIRM_REQUIRED"
        self.tool = tool
        self.risk = risk


def match_check_reaper_utterance(utterance: str) -> bool:
    text = normalize_utterance(utterance)
    if not text:
        return False
    return bool(_CHECK.match(text) or _CHECK_KO.match(text))


def _flag(arguments: dict[str, Any], *keys: str) -> bool:
    for key in keys:
        value = arguments.get(key)
        if value is True:
            return True
        if isinstance(value, str) and value.strip().lower() in {"true", "yes", "1"}:
            return True
    return False


def require_confirm(name: str, arguments: dict[str, Any] | None) -> None:
    arguments = arguments or {}
    risk = DESTRUCTIVE_BULK.get(name)
    if not risk:
        return
    if _flag(arguments, "dryRun", "dry_run"):
        return
    if _flag(arguments, "confirm", "confirmed"):
        return
    raise ConfirmRequired(name, risk)


def check_reaper_status(request_fn: RequestFn) -> dict[str, Any]:
    """Read-only connectivity. Never reports connected without a successful ping."""
    started = time.perf_counter()
    try:
        response = request_fn("ping", None)
    except Exception as exc:
        code = str(getattr(exc, "code", "") or "")
        name = type(exc).__name__
        disconnected = (
            isinstance(exc, (OSError, ConnectionError, TimeoutError))
            or code == "REAPER_DISCONNECTED"
            or name in {"ReaperDisconnected", "ReaperConfigError"}
        )
        if not disconnected:
            raise
        latency = round((time.perf_counter() - started) * 1000, 2)
        return {
            "connected": False,
            "readOnly": True,
            "mutated": False,
            "version": None,
            "latencyMs": latency,
            "error": {
                "code": "REAPER_DISCONNECTED",
                "message": f"REAPER unreachable. {exc}",
            },
        }
    latency = round((time.perf_counter() - started) * 1000, 2)
    if not isinstance(response, dict) or not response.get("success"):
        error = response.get("error") if isinstance(response, dict) else {}
        message = error.get("message") if isinstance(error, dict) else "ping failed"
        code = error.get("code") if isinstance(error, dict) else "REAPER_DISCONNECTED"
        return {
            "connected": False,
            "readOnly": True,
            "mutated": False,
            "version": None,
            "latencyMs": latency,
            "error": {"code": str(code or "REAPER_DISCONNECTED"), "message": str(message or "REAPER unreachable.")},
        }
    result = response.get("result") if isinstance(response.get("result"), dict) else {}
    return {
        "connected": True,
        "readOnly": True,
        "mutated": False,
        "version": result.get("version"),
        "latencyMs": latency,
        "error": None,
    }
