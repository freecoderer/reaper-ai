"""Line-oriented melody job/result files consumed by write_midi.lua."""

from __future__ import annotations

from pathlib import Path
from typing import Any

from prototype.compose import MelodyNote

JOB_VERSION = "reaper-ai-melody-job v1"


def write_job(
    path: Path,
    *,
    action: str,
    track_name: str,
    bars: int,
    notes: list[MelodyNote],
    keep_bars: int = 0,
    assign_instrument: bool = True,
) -> str:
    lines = [
        f"# {JOB_VERSION}",
        f"action={action}",
        f"trackName={track_name}",
        f"bars={int(bars)}",
        f"keepBars={int(keep_bars)}",
        f"assignInstrument={1 if assign_instrument else 0}",
    ]
    for note in notes:
        lines.append(
            f"NOTE {note.start_qn:.6f} {note.length_qn:.6f} {int(note.pitch)} {int(note.velocity)}"
        )
    text = "\n".join(lines) + "\n"
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")
    return text


def parse_result_text(text: str) -> dict[str, Any]:
    payload: dict[str, Any] = {}
    for raw in text.splitlines():
        line = raw.strip().replace("\r", "")
        if not line or line.startswith("#") or "=" not in line:
            continue
        key, value = line.split("=", 1)
        payload[key] = value
    ok_raw = str(payload.get("ok") or "")
    payload["ok"] = ok_raw == "1" or ok_raw.lower() == "true"
    for numeric in ("inserted", "deleted", "fxIndex", "noteCountPlanned", "instrumentReused", "trackMuted"):
        if numeric in payload:
            try:
                payload[numeric] = int(float(payload[numeric]))
            except ValueError:
                pass
    return payload
