"""Phase 28: process-local observation of a production turn.

Records utterance/tool, compiled Command IR, verification, errors, and latency.
Does not mutate REAPER. Not a second execution stack.
"""

from __future__ import annotations

import time
from collections import deque
from typing import Any, Callable

_MAX = 8
_HISTORY: deque[dict[str, Any]] = deque(maxlen=_MAX)


def reset_observations() -> None:
    _HISTORY.clear()


def last_observation() -> dict[str, Any] | None:
    return _HISTORY[-1] if _HISTORY else None


def classify_error(exc: BaseException) -> dict[str, str]:
    code = str(getattr(exc, "code", "") or "").strip()
    message = str(exc)
    if not code:
        upper = message.upper()
        for token in (
            "REAPER_DISCONNECTED",
            "CONFIRM_REQUIRED",
            "CAPABILITY_GAP",
            "NO_SOURCE",
            "TRACK_NOT_FOUND",
            "VALIDATION_ERROR",
            "DSP_GRAPH_INVALID",
            "INVALID_PLAN",
        ):
            if upper.startswith(token) or f"{token}:" in upper or f"({token}" in upper:
                code = token
                break
    if not code:
        code = "TOOL_ERROR"
    return {"code": code, "message": message}


def record_observation(
    *,
    utterance: str | None = None,
    tool: str | None = None,
    targets: list[Any] | None = None,
    plan: Any | None = None,
    commands: list[Any] | None = None,
    verification: dict[str, Any] | None = None,
    error: dict[str, str] | None = None,
    latency_ms: float | None = None,
    mutated: bool = False,
    read_only: bool = False,
) -> dict[str, Any]:
    row: dict[str, Any] = {
        "kind": "Observation",
        "utterance": utterance,
        "tool": tool,
        "targets": targets or [],
        "plan": plan,
        "commands": commands or [],
        "verification": verification,
        "error": error,
        "latencyMs": latency_ms,
        "mutated": bool(mutated),
        "readOnly": bool(read_only),
    }
    _HISTORY.append(row)
    return row


def _infer_mutated(kind: str, arguments: dict[str, Any], result: dict[str, Any]) -> bool:
    if kind != "write":
        return False
    if bool(arguments.get("dryRun") or arguments.get("dry_run")):
        return False
    if result.get("readOnly") is True or result.get("mutated") is False or result.get("applied") is False:
        return False
    if result.get("mutated") is True or result.get("applied") is True:
        return True
    return True


def observe_call(
    kind: str,
    name: str,
    arguments: dict[str, Any] | None,
    fn: Callable[[], dict[str, Any]],
) -> dict[str, Any]:
    arguments = arguments or {}
    if name == "get_last_observation":
        return fn()
    started = time.perf_counter()
    try:
        result = fn()
    except Exception as exc:
        record_observation(
            tool=name,
            error=classify_error(exc),
            latency_ms=round((time.perf_counter() - started) * 1000, 2),
            mutated=False,
            read_only=kind == "read",
        )
        raise
    if not isinstance(result, dict):
        result = {"result": result}
    latency = round((time.perf_counter() - started) * 1000, 2)
    mutated = _infer_mutated(kind, arguments, result)
    read_only = kind == "read" or result.get("readOnly") is True or not mutated
    observation = record_observation(
        tool=name,
        plan=result.get("plan"),
        commands=result.get("commands") if isinstance(result.get("commands"), list) else [],
        verification=result.get("verification") if isinstance(result.get("verification"), dict) else None,
        latency_ms=latency,
        mutated=mutated,
        read_only=read_only,
        error=result.get("error") if isinstance(result.get("error"), dict) else None,
    )
    result["observation"] = observation
    return result
