"""Sidecar session for the last generated prototype melody."""

from __future__ import annotations

import json
import os
from pathlib import Path
from typing import Any

from prototype.compose import MelodyNote


def session_path() -> Path:
    override = os.environ.get("REAPER_AI_PROTOTYPE_PATH")
    if override and override.strip():
        return Path(override.strip())
    appdata = os.environ.get("APPDATA")
    if appdata:
        return Path(appdata) / "REAPER" / "reaper-ai" / "prototype_melody.json"
    xdg = os.environ.get("XDG_CONFIG_HOME")
    base = Path(xdg) if xdg else Path.home() / ".config"
    return base / "REAPER" / "reaper-ai" / "prototype_melody.json"


def log_path() -> Path:
    return session_path().with_name("prototype.log")


def load_session() -> dict[str, Any] | None:
    path = session_path()
    if not path.is_file():
        return None
    try:
        raw = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return None
    return raw if isinstance(raw, dict) else None


def save_session(payload: dict[str, Any]) -> Path:
    path = session_path()
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(payload, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    return path


def notes_from_session(payload: dict[str, Any] | None) -> list[MelodyNote]:
    if not isinstance(payload, dict):
        return []
    out: list[MelodyNote] = []
    for row in payload.get("notes") or []:
        if not isinstance(row, dict):
            continue
        try:
            out.append(
                MelodyNote(
                    float(row["start_qn"]),
                    float(row["length_qn"]),
                    int(row["pitch"]),
                    int(row.get("velocity") or 70),
                )
            )
        except (KeyError, TypeError, ValueError):
            continue
    return out


def append_log(message: str) -> None:
    path = log_path()
    path.parent.mkdir(parents=True, exist_ok=True)
    from datetime import datetime, timezone

    stamp = datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    with path.open("a", encoding="utf-8") as handle:
        handle.write(f"{stamp} {message}\n")
