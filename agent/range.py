"""CB-02 authoring ranges: bars 1–8, Verse, current selection, last N bars.

Resolves natural-language range fields into Command IR TimeSpec pieces.
Track-name TargetResolver lives in agent.targets. Ambiguous section names still fail.
"""

from __future__ import annotations

from typing import Any

_RANGE_KEYS = {
    "startBar",
    "endBar",
    "lengthBars",
    "startSeconds",
    "lengthSeconds",
    "lastBars",
    "useSelection",
    "currentSelection",
    "sectionId",
    "sectionType",
    "sectionName",
    "occurrence",
}


class RangeError(ValueError):
    def __init__(self, message: str) -> None:
        super().__init__(message)
        self.message = message


def has_range_fields(arguments: dict[str, Any]) -> bool:
    return any(key in arguments and arguments[key] is not None for key in _RANGE_KEYS)


def seconds_per_bar(snapshot: dict[str, Any]) -> float:
    tempo = float(snapshot.get("tempo") or 120.0)
    if tempo <= 0:
        tempo = 120.0
    ts = snapshot.get("timeSignature") or {}
    numerator = float(ts.get("numerator") or 4)
    denominator = float(ts.get("denominator") or 4)
    if numerator <= 0:
        numerator = 4.0
    if denominator <= 0:
        denominator = 4.0
    return (60.0 / tempo) * numerator * (4.0 / denominator)


def _sections(snapshot: dict[str, Any]) -> list[dict[str, Any]]:
    rows = snapshot.get("sections") or []
    return [row for row in rows if isinstance(row, dict)]


def find_authoring_section(
    snapshot: dict[str, Any],
    *,
    section_id: str | None = None,
    section_type: str | None = None,
    section_name: str | None = None,
    occurrence: int | None = None,
) -> dict[str, Any]:
    sections = _sections(snapshot)
    if section_id:
        for row in sections:
            if row.get("id") == section_id:
                return row
        raise RangeError(f"Section {section_id} does not exist.")

    matched: list[dict[str, Any]] = []
    name_key = (section_name or "").strip().lower()
    type_key = (section_type or "").strip().lower().replace("-", "_").replace(" ", "_")
    for row in sections:
        if name_key and str(row.get("name") or "").strip().lower() == name_key:
            matched.append(row)
            continue
        if type_key and str(row.get("type") or "").strip().lower() == type_key:
            matched.append(row)
    # Dedup by id while preserving order.
    seen: set[str] = set()
    unique: list[dict[str, Any]] = []
    for row in matched:
        ident = str(row.get("id") or "")
        if ident and ident in seen:
            continue
        if ident:
            seen.add(ident)
        unique.append(row)
    unique.sort(key=lambda row: float(row.get("startSeconds") or 0.0))

    label = name_key or type_key or "section"
    if not unique:
        raise RangeError(f"No {label} section exists in the project.")
    if occurrence is None:
        if len(unique) > 1:
            raise RangeError(
                f"Ambiguous {label}: {len(unique)} matches. Pass occurrence (1-based) or sectionId."
            )
        return unique[0]
    if occurrence == -1:
        return unique[-1]
    if occurrence < 1 or occurrence > len(unique):
        raise RangeError(f"occurrence {occurrence} is out of range for {len(unique)} {label} section(s).")
    return unique[occurrence - 1]


def next_section_start_bar(snapshot: dict[str, Any]) -> int:
    end_bar = 1
    for row in _sections(snapshot):
        start = int(row.get("startBar") or 1)
        length = float(row.get("lengthBars") or 0.0)
        candidate = start + int(round(length))
        if candidate > end_bar:
            end_bar = candidate
    return max(1, end_bar)


def _selection_span(snapshot: dict[str, Any]) -> tuple[float, float]:
    selection = snapshot.get("selection") or {}
    if isinstance(selection, dict) and selection.get("hasTimeSelection"):
        start = float(selection.get("timeStartSeconds") or 0.0)
        end = float(selection.get("timeEndSeconds") or 0.0)
        if end > start:
            return start, end

    starts: list[float] = []
    ends: list[float] = []
    item_ids = set()
    if isinstance(selection, dict):
        for item_id in selection.get("itemIds") or []:
            if isinstance(item_id, str):
                item_ids.add(item_id)
    for track in snapshot.get("tracks") or []:
        if not isinstance(track, dict):
            continue
        for item in track.get("items") or []:
            if not isinstance(item, dict):
                continue
            if item_ids and item.get("id") not in item_ids:
                continue
            if not item_ids:
                continue
            start = float(item.get("startSeconds") or 0.0)
            length = float(item.get("lengthSeconds") or 0.0)
            starts.append(start)
            ends.append(start + length)
    if starts and ends:
        return min(starts), max(ends)
    raise RangeError("current selection is empty (no time selection and no selected items).")


def resolve_range(
    arguments: dict[str, Any],
    snapshot: dict[str, Any] | None = None,
    *,
    bars_are_length: bool = False,
) -> dict[str, Any]:
    """Return Command IR time fields: start and/or startSeconds plus a length."""
    snapshot = snapshot or {}
    use_selection = bool(arguments.get("useSelection") or arguments.get("currentSelection"))
    last_bars = arguments.get("lastBars")
    section_id = arguments.get("sectionId") if isinstance(arguments.get("sectionId"), str) else None
    section_type = arguments.get("sectionType") if isinstance(arguments.get("sectionType"), str) else None
    section_name = arguments.get("sectionName") if isinstance(arguments.get("sectionName"), str) else None
    occurrence = arguments.get("occurrence")
    if occurrence is not None:
        try:
            occurrence = int(occurrence)
        except (TypeError, ValueError) as exc:
            raise RangeError("occurrence must be -1 (last) or 1-32.") from exc

    start_bar = arguments.get("startBar")
    end_bar = arguments.get("endBar")
    length_bars = arguments.get("lengthBars")
    if length_bars is None and bars_are_length and arguments.get("bars") is not None:
        length_bars = arguments.get("bars")
    start_seconds = arguments.get("startSeconds")
    length_seconds = arguments.get("lengthSeconds")

    named = bool(section_id or section_type or section_name)
    explicit = start_bar is not None or end_bar is not None or start_seconds is not None
    modes = sum(bool(x) for x in (use_selection, last_bars is not None, named, explicit))
    if modes > 1:
        raise RangeError("provide only one range: bar numbers, lastBars, useSelection, or a section.")

    result: dict[str, Any] = {}

    if use_selection:
        start, end = _selection_span(snapshot)
        result["startSeconds"] = start
        result["lengthSeconds"] = end - start
        return result

    if last_bars is not None:
        try:
            bars = float(last_bars)
        except (TypeError, ValueError) as exc:
            raise RangeError("lastBars must be a positive number.") from exc
        if bars <= 0:
            raise RangeError("lastBars must be a positive number.")
        spb = seconds_per_bar(snapshot)
        length_seconds_project = float(snapshot.get("lengthSeconds") or 0.0)
        total_bars = length_seconds_project / spb if spb > 0 else 0.0
        if total_bars < 0.5:
            start = 1
        else:
            start = max(1, int(round(total_bars - bars)) + 1)
        result["start"] = {"bar": start, "beat": 1, "tick": 0}
        result["lengthBars"] = bars
        return result

    if named:
        section = find_authoring_section(
            snapshot,
            section_id=section_id.strip() if section_id else None,
            section_type=section_type.strip() if section_type else None,
            section_name=section_name.strip() if section_name else None,
            occurrence=occurrence,
        )
        if section.get("startSeconds") is not None and section.get("endSeconds") is not None:
            start = float(section["startSeconds"])
            end = float(section["endSeconds"])
            if end > start:
                result["startSeconds"] = start
                result["lengthSeconds"] = end - start
                return result
        start = int(section.get("startBar") or 1)
        length = float(section.get("lengthBars") or 8.0)
        result["start"] = {"bar": start, "beat": 1, "tick": 0}
        result["lengthBars"] = length
        return result

    if start_seconds is not None and start_bar is not None:
        raise RangeError("provide startBar or startSeconds, not both.")
    if length_bars is not None and length_seconds is not None:
        raise RangeError("provide lengthBars or lengthSeconds, not both.")
    if end_bar is not None and length_bars is not None:
        raise RangeError("provide endBar or lengthBars, not both.")

    if start_bar is not None:
        start = int(start_bar)
        if start < 1:
            raise RangeError("startBar must be >= 1.")
        result["start"] = {"bar": start, "beat": 1, "tick": 0}
        if end_bar is not None:
            end = int(end_bar)
            if end < start:
                raise RangeError("endBar must be >= startBar.")
            result["lengthBars"] = float(end - start + 1)
        elif length_bars is not None:
            result["lengthBars"] = float(length_bars)
        elif length_seconds is not None:
            result["lengthSeconds"] = float(length_seconds)
        return result

    if start_seconds is not None:
        result["startSeconds"] = float(start_seconds)
        if length_seconds is not None:
            result["lengthSeconds"] = float(length_seconds)
        elif length_bars is not None:
            result["lengthBars"] = float(length_bars)
        return result

    if end_bar is not None:
        raise RangeError("endBar requires startBar.")
    if length_bars is not None:
        result["lengthBars"] = float(length_bars)
    if length_seconds is not None:
        result["lengthSeconds"] = float(length_seconds)
    return result


def snapshot_for_range(request_fn: Any) -> dict[str, Any]:
    response = request_fn("get_project_snapshot", {"attachAnalysis": False})
    if not isinstance(response, dict) or not response.get("success"):
        error = (response or {}).get("error") if isinstance(response, dict) else {}
        message = error.get("message") if isinstance(error, dict) else "get_project_snapshot failed"
        raise RangeError(str(message))
    result = response.get("result")
    return result if isinstance(result, dict) else {}
