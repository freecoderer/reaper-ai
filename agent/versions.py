"""Phase 21 named logical versions. Sidecar JSON, not Git and not undo history.

Captures compact snapshot digests + notes. Restore writes tempo/volume/pan
through existing Command IR. Missing tracks, MIDI, and FX are not reconstructed.
"""

from __future__ import annotations

import json
import os
import re
import uuid
from datetime import datetime, timezone
from pathlib import Path
from typing import Any, Callable

from agent.verify import diff_digests, snapshot_digest

RequestFn = Callable[[str, dict[str, Any] | None], dict[str, Any]]

SCHEMA = 1
MAX_VERSIONS = 32
_NAME_RE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9._-]{0,31}$")


def versions_path() -> Path:
    override = os.environ.get("REAPER_AI_VERSIONS_PATH")
    if override and override.strip():
        return Path(override.strip())
    appdata = os.environ.get("APPDATA")
    if appdata:
        return Path(appdata) / "REAPER" / "reaper-ai" / "versions.json"
    xdg = os.environ.get("XDG_CONFIG_HOME")
    base = Path(xdg) if xdg else Path.home() / ".config"
    return base / "REAPER" / "reaper-ai" / "versions.json"


def project_key(snapshot: dict[str, Any] | None) -> str:
    snapshot = snapshot if isinstance(snapshot, dict) else {}
    project = snapshot.get("project") if isinstance(snapshot.get("project"), dict) else {}
    for field in ("projectPath", "path", "file"):
        raw = project.get(field)
        if isinstance(raw, str) and raw.strip():
            return str(Path(raw.strip()))
    ids = [
        str(track.get("id"))
        for track in (snapshot.get("tracks") or [])
        if isinstance(track, dict) and isinstance(track.get("id"), str)
    ]
    if ids:
        return "tracks:" + ",".join(sorted(ids)[:32])
    return "unsaved"


def _empty_store() -> dict[str, Any]:
    return {"schema": SCHEMA, "projects": {}}


def load_store(path: Path | None = None) -> dict[str, Any]:
    target = path or versions_path()
    if not target.is_file():
        return _empty_store()
    try:
        raw = json.loads(target.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return _empty_store()
    if not isinstance(raw, dict):
        return _empty_store()
    projects = raw.get("projects")
    if not isinstance(projects, dict):
        projects = {}
    return {"schema": SCHEMA, "projects": projects}


def save_store(store: dict[str, Any], path: Path | None = None) -> Path:
    target = path or versions_path()
    target.parent.mkdir(parents=True, exist_ok=True)
    payload = json.dumps({"schema": SCHEMA, "projects": store.get("projects") or {}}, ensure_ascii=False, indent=2)
    tmp = target.with_suffix(target.suffix + ".tmp")
    tmp.write_text(payload + "\n", encoding="utf-8")
    tmp.replace(target)
    return target


def _records_for(store: dict[str, Any], key: str) -> list[dict[str, Any]]:
    project = (store.get("projects") or {}).get(key)
    if not isinstance(project, dict):
        return []
    rows = project.get("versions")
    return [row for row in rows if isinstance(row, dict)] if isinstance(rows, list) else []


def _set_records(store: dict[str, Any], key: str, rows: list[dict[str, Any]]) -> None:
    projects = store.setdefault("projects", {})
    projects[key] = {"versions": rows}


def list_versions(snapshot: dict[str, Any] | None, path: Path | None = None) -> list[dict[str, Any]]:
    key = project_key(snapshot)
    return [public_record(row) for row in _records_for(load_store(path), key)]


def public_record(row: dict[str, Any]) -> dict[str, Any]:
    return {
        "id": row.get("id"),
        "name": row.get("name"),
        "notes": row.get("notes") or "",
        "createdAt": row.get("createdAt"),
        "digest": row.get("digest") if isinstance(row.get("digest"), dict) else {},
    }


def _next_name(existing: list[dict[str, Any]]) -> str:
    taken = {str(row.get("name") or "").upper() for row in existing}
    for index in range(26):
        letter = chr(ord("A") + index)
        if letter not in taken:
            return letter
    return f"V{len(existing) + 1}"


def _validate_name(name: str) -> str:
    cleaned = name.strip()
    if not _NAME_RE.match(cleaned):
        raise ValueError("Version name must be 1–32 letters, numbers, dot, underscore, or hyphen.")
    return cleaned


def find_version(snapshot: dict[str, Any] | None, query: str, path: Path | None = None) -> dict[str, Any]:
    wanted = (query or "").strip()
    if not wanted:
        raise ValueError("Version name or id is required.")
    rows = _records_for(load_store(path), project_key(snapshot))
    lowered = wanted.lower()
    for row in rows:
        if str(row.get("id") or "").lower() == lowered or str(row.get("name") or "").lower() == lowered:
            return row
    raise ValueError(f"No stored version named {wanted!r}.")


def capture_version(
    snapshot: dict[str, Any],
    *,
    name: str | None = None,
    notes: str = "",
    path: Path | None = None,
) -> dict[str, Any]:
    key = project_key(snapshot)
    store = load_store(path)
    rows = _records_for(store, key)
    label = _validate_name(name) if isinstance(name, str) and name.strip() else _next_name(rows)
    if any(str(row.get("name") or "").lower() == label.lower() for row in rows):
        raise ValueError(f"Version {label!r} already exists. Choose another name.")
    if len(rows) >= MAX_VERSIONS:
        raise ValueError(f"At most {MAX_VERSIONS} named versions are kept per project.")
    digest = snapshot_digest(snapshot)
    record = {
        "id": "ver_" + uuid.uuid4().hex[:12],
        "name": label,
        "notes": (notes or "").strip()[:1024],
        "createdAt": datetime.now(timezone.utc).replace(microsecond=0).isoformat().replace("+00:00", "Z"),
        "digest": digest,
    }
    rows.append(record)
    _set_records(store, key, rows)
    save_store(store, path)
    return public_record(record)


def _require(response: dict[str, Any], label: str) -> dict[str, Any]:
    if not response.get("success"):
        error = response.get("error") or {}
        raise RuntimeError(error.get("message") or f"{label} failed")
    result = response.get("result")
    return result if isinstance(result, dict) else {}


def _close(left: Any, right: Any) -> bool:
    try:
        return abs(float(left) - float(right)) <= 1e-4
    except (TypeError, ValueError):
        return left == right


def restore_commands(stored: dict[str, Any], snapshot: dict[str, Any]) -> tuple[list[dict[str, Any]], list[str]]:
    digest = stored.get("digest") if isinstance(stored.get("digest"), dict) else {}
    current = snapshot_digest(snapshot)
    commands: list[dict[str, Any]] = []
    warnings: list[str] = []
    want_tempo = digest.get("tempo")
    if want_tempo is not None and not _close(want_tempo, current.get("tempo")):
        try:
            bpm = float(want_tempo)
        except (TypeError, ValueError):
            bpm = None
        if bpm is not None and 1.0 <= bpm <= 960.0:
            commands.append({"type": "set_tempo", "parameters": {"bpm": bpm}})

    current_tracks = {
        str(track.get("id")): track
        for track in (current.get("tracks") or [])
        if isinstance(track, dict) and track.get("id")
    }
    for track in digest.get("tracks") or []:
        if not isinstance(track, dict) or not track.get("id"):
            continue
        track_id = str(track["id"])
        live = current_tracks.get(track_id)
        if live is None:
            warnings.append(f"Track {track.get('name') or track_id} is missing; not recreated.")
            continue
        if track.get("volume") is not None and not _close(track.get("volume"), live.get("volume")):
            try:
                volume = max(0.0, min(4.0, float(track["volume"])))
            except (TypeError, ValueError):
                volume = None
            if volume is not None:
                commands.append({"type": "set_track_volume", "parameters": {"trackId": track_id, "volume": volume}})
        if track.get("pan") is not None and not _close(track.get("pan"), live.get("pan")):
            try:
                pan = max(-1.0, min(1.0, float(track["pan"])))
            except (TypeError, ValueError):
                pan = None
            if pan is not None:
                commands.append({"type": "set_track_pan", "parameters": {"trackId": track_id, "pan": pan}})
    extra = sorted(set(current_tracks) - {str(row.get("id")) for row in (digest.get("tracks") or []) if isinstance(row, dict)})
    if extra:
        warnings.append("Extra tracks in the live project were left in place.")
    if len(commands) > 32:
        warnings.append("Restore exceeded 32 commands; later track edits were skipped.")
        commands = commands[:32]
    return commands, warnings


def _run_commands(request_fn: RequestFn, commands: list[dict[str, Any]], label: str) -> dict[str, Any]:
    if not commands:
        return {"applied": False, "commands": []}
    if len(commands) == 1:
        only = commands[0]
        result = _require(request_fn(str(only["type"]), only.get("parameters")), str(only["type"]))
        return {"applied": True, "commands": commands, "result": result}
    nested = []
    for command in commands:
        item: dict[str, Any] = {"type": command["type"]}
        if command.get("parameters") is not None:
            item["parameters"] = command["parameters"]
        nested.append(item)
    result = _require(
        request_fn("execute_transaction", {"instruction": label[:512], "commands": nested}),
        "execute_transaction",
    )
    return {"applied": True, "commands": commands, "result": result}


def restore_version(
    snapshot: dict[str, Any],
    query: str,
    request_fn: RequestFn,
    *,
    path: Path | None = None,
    dry_run: bool = False,
) -> dict[str, Any]:
    stored = find_version(snapshot, query, path)
    commands, warnings = restore_commands(stored, snapshot)
    payload: dict[str, Any] = {
        "version": public_record(stored),
        "commands": commands,
        "warnings": warnings,
        "applied": False,
        "notes": stored.get("notes") or "",
    }
    if dry_run or not commands:
        payload["applied"] = False
        return payload
    ran = _run_commands(request_fn, commands, f"Restore version {stored.get('name')}")
    payload["applied"] = bool(ran.get("applied"))
    payload["result"] = ran.get("result")
    return payload


def resolve_digest(
    snapshot: dict[str, Any],
    query: str,
    path: Path | None = None,
) -> tuple[str, dict[str, Any]]:
    text = (query or "").strip()
    if not text or text.lower() in {"current", "live", "now"}:
        return "current", snapshot_digest(snapshot)
    record = find_version(snapshot, text, path)
    digest = record.get("digest") if isinstance(record.get("digest"), dict) else {}
    return str(record.get("name") or record.get("id")), digest


def diff_versions(
    snapshot: dict[str, Any],
    *,
    source: str = "A",
    target: str = "current",
    path: Path | None = None,
) -> dict[str, Any]:
    left_name, left = resolve_digest(snapshot, source, path)
    right_name, right = resolve_digest(snapshot, target, path)
    diffs = diff_digests(left, right)
    return {
        "from": left_name,
        "to": right_name,
        "changed": bool(diffs),
        "diffs": diffs,
        "balance": balance_report(left, right, left_name, right_name),
    }


def _volumes(digest: dict[str, Any]) -> list[float]:
    values: list[float] = []
    for track in digest.get("tracks") or []:
        if not isinstance(track, dict):
            continue
        try:
            values.append(float(track.get("volume")))
        except (TypeError, ValueError):
            continue
    return values


def balance_score(digest: dict[str, Any]) -> float:
    volumes = _volumes(digest)
    if len(volumes) < 2:
        return 0.0
    spread = max(volumes) - min(volumes)
    score = 0.0
    if not (spread <= 0.05 and all(abs(value - 1.0) <= 0.08 for value in volumes)):
        score += 1.0
    if max(volumes) < 1.6:
        score += 1.0
    if 0.08 <= spread <= 1.2:
        score += 1.0
    return score


def balance_report(left: dict[str, Any], right: dict[str, Any], left_name: str, right_name: str) -> dict[str, Any]:
    left_score = balance_score(left)
    right_score = balance_score(right)
    if left_score > right_score:
        winner = left_name
        text = f"{left_name} has more level contrast / less hot peaks than {right_name}."
    elif right_score > left_score:
        winner = right_name
        text = f"{right_name} has more level contrast / less hot peaks than {left_name}."
    else:
        winner = None
        text = f"{left_name} and {right_name} look similar on a simple level-contrast heuristic."
    return {
        "kind": "INFERENCE",
        "winner": winner,
        "text": text,
        "scores": {left_name: left_score, right_name: right_score},
    }
