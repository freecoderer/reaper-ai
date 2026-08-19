"""Phase 20 before/after snapshot verification.

Compares compact ProjectSnapshot digests. Does not mutate REAPER and is not
named version history.
"""

from __future__ import annotations

from typing import Any

from agent.schemas import ProductionPlan

_INTENT_EXPECT = {
    "SetTempo": "tempo",
    "MakeQuieter": "track_volume",
    "BalanceTracks": "track_volume",
    "MoveInstrumentBackward": "track_mix",
    "MoveInstrumentForward": "track_mix",
    "MoveBackward": "track_mix",
    "SetPan": "track_mix",
    "MakeDreamier": "track_fx",
    "IncreaseReverb": "track_fx",
    "IncreaseDistortion": "track_fx",
    "CreateTelephoneEffect": "track_fx",
    "CopyFxChain": "track_fx",
    "InsertGeneratedFX": "track_fx",
    "InsertReactiveFX": "track_fx",
    "SetEffectMacro": "track_fx",
    "IncreaseSectionEnergy": "arrangement",
    "DecreaseSectionEnergy": "arrangement",
    "AddLayer": "arrangement",
    "RemoveLayer": "arrangement",
    "AddTransition": "arrangement",
    "CreateSection": "new_section",
    "UpdateSection": "section",
    "CreateMidiPart": "new_midi",
    "CreateChordProgression": "new_midi",
    "CreateAccompaniment": "new_midi",
    "CreateTrack": "new_track",
    "RenameTrack": "track_name",
}


def _fx_count(track: dict[str, Any]) -> int:
    fx = track.get("fx")
    if isinstance(fx, list):
        return len(fx)
    try:
        return int(track.get("fxCount") or 0)
    except (TypeError, ValueError):
        return 0


def _note_count(track: dict[str, Any]) -> int:
    total = 0
    items = track.get("items") or []
    if not isinstance(items, list):
        return 0
    for item in items:
        if not isinstance(item, dict):
            continue
        notes = item.get("notes") or []
        count = len(notes) if isinstance(notes, list) else 0
        if item.get("noteCount"):
            try:
                count = max(count, int(item["noteCount"]))
            except (TypeError, ValueError):
                pass
        total += count
    return total


def _item_count(track: dict[str, Any]) -> int:
    items = track.get("items") or []
    return len(items) if isinstance(items, list) else 0


def snapshot_digest(snapshot: dict[str, Any] | None) -> dict[str, Any]:
    snapshot = snapshot if isinstance(snapshot, dict) else {}
    tracks: list[dict[str, Any]] = []
    for track in snapshot.get("tracks") or []:
        if not isinstance(track, dict):
            continue
        row: dict[str, Any] = {
            "id": track.get("id"),
            "name": track.get("name"),
            "volume": track.get("volume"),
            "pan": track.get("pan"),
            "fxCount": _fx_count(track),
            "itemCount": _item_count(track),
            "noteCount": _note_count(track),
        }
        tracks.append(row)
    sections: list[dict[str, Any]] = []
    for section in snapshot.get("sections") or []:
        if not isinstance(section, dict):
            continue
        sections.append(
            {
                "id": section.get("id"),
                "name": section.get("name"),
                "type": section.get("type") or section.get("sectionType"),
                "startBar": section.get("startBar"),
                "lengthBars": section.get("lengthBars"),
            }
        )
    return {
        "undo": snapshot.get("undo"),
        "tempo": snapshot.get("tempo"),
        "tracks": tracks,
        "sections": sections,
    }


def _index(rows: list[dict[str, Any]]) -> dict[str, dict[str, Any]]:
    found: dict[str, dict[str, Any]] = {}
    for row in rows:
        key = row.get("id")
        if isinstance(key, str) and key:
            found[key] = row
    return found


def diff_digests(before: dict[str, Any], after: dict[str, Any]) -> list[dict[str, Any]]:
    diffs: list[dict[str, Any]] = []
    if before.get("tempo") != after.get("tempo"):
        diffs.append({"path": "tempo", "before": before.get("tempo"), "after": after.get("tempo")})

    before_tracks = _index(list(before.get("tracks") or []))
    after_tracks = _index(list(after.get("tracks") or []))
    added_tracks = sorted(set(after_tracks) - set(before_tracks))
    removed_tracks = sorted(set(before_tracks) - set(after_tracks))
    if added_tracks:
        diffs.append({"path": "tracks.added", "before": [], "after": added_tracks})
    if removed_tracks:
        diffs.append({"path": "tracks.removed", "before": removed_tracks, "after": []})
    for track_id in sorted(set(before_tracks) & set(after_tracks)):
        left = before_tracks[track_id]
        right = after_tracks[track_id]
        for field in ("name", "volume", "pan", "fxCount", "itemCount", "noteCount"):
            if left.get(field) != right.get(field):
                diffs.append(
                    {
                        "path": f"tracks.{track_id}.{field}",
                        "before": left.get(field),
                        "after": right.get(field),
                    }
                )

    before_sections = _index(list(before.get("sections") or []))
    after_sections = _index(list(after.get("sections") or []))
    added_sections = sorted(set(after_sections) - set(before_sections))
    removed_sections = sorted(set(before_sections) - set(after_sections))
    if added_sections:
        diffs.append({"path": "sections.added", "before": [], "after": added_sections})
    if removed_sections:
        diffs.append({"path": "sections.removed", "before": removed_sections, "after": []})
    for section_id in sorted(set(before_sections) & set(after_sections)):
        left = before_sections[section_id]
        right = after_sections[section_id]
        for field in ("name", "type", "startBar", "lengthBars"):
            if left.get(field) != right.get(field):
                diffs.append(
                    {
                        "path": f"sections.{section_id}.{field}",
                        "before": left.get(field),
                        "after": right.get(field),
                    }
                )
    return diffs


def expected_kinds(plan: ProductionPlan | None) -> list[str]:
    if plan is None:
        return []
    kinds: list[str] = []
    seen: set[str] = set()
    for intent in plan.intents:
        kind = _INTENT_EXPECT.get(intent.type)
        if kind and kind not in seen:
            seen.add(kind)
            kinds.append(kind)
    return kinds


def _kinds_from_diffs(diffs: list[dict[str, Any]]) -> set[str]:
    hit: set[str] = set()
    for row in diffs:
        path = str(row.get("path") or "")
        if path == "tempo":
            hit.add("tempo")
        elif path == "tracks.added":
            hit.add("new_track")
            hit.add("arrangement")
            hit.add("new_midi")
        elif path.startswith("tracks.") and path.endswith(".volume"):
            hit.add("track_volume")
            hit.add("track_mix")
        elif path.startswith("tracks.") and path.endswith(".pan"):
            hit.add("track_mix")
        elif path.startswith("tracks.") and path.endswith(".name"):
            hit.add("track_name")
        elif path.startswith("tracks.") and path.endswith(".fxCount"):
            hit.add("track_fx")
        elif path.startswith("tracks.") and (path.endswith(".itemCount") or path.endswith(".noteCount")):
            hit.add("new_midi")
            hit.add("arrangement")
        elif path == "sections.added":
            hit.add("new_section")
            hit.add("section")
            hit.add("arrangement")
        elif path.startswith("sections."):
            hit.add("section")
            hit.add("arrangement")
    return hit


def intents_matched(plan: ProductionPlan | None, diffs: list[dict[str, Any]]) -> bool:
    kinds = expected_kinds(plan)
    if not kinds:
        return bool(diffs)
    observed = _kinds_from_diffs(diffs)
    return all(kind in observed for kind in kinds)


def verification_report(
    before: dict[str, Any] | None,
    after: dict[str, Any] | None,
    plan: ProductionPlan | None,
    *,
    applied: bool,
) -> dict[str, Any]:
    before_digest = snapshot_digest(before)
    after_digest = snapshot_digest(after if applied else before)
    diffs = diff_digests(before_digest, after_digest) if applied else []
    expected = expected_kinds(plan)
    matched = intents_matched(plan, diffs) if applied else None
    return {
        "applied": applied,
        "changed": bool(diffs),
        "before": before_digest,
        "after": after_digest,
        "diffs": diffs,
        "expected": expected,
        "matched": matched,
        "undo": "one undo restores the pre-apply snapshot" if applied else "not applied",
    }
