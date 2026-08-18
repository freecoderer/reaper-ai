"""CB-03 musical context: key/mode/progression with FACT vs DEFAULT labels.

Priority: explicit user constraints → project harmony → nearby MIDI → audio
harmony → generated chords → deterministic default.
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Any

DEFAULT_KEY = "C"
DEFAULT_MODE = "major"
DEFAULT_PROGRESSION = ["I", "V", "vi", "IV"]


@dataclass
class MusicalContext:
    key: str
    mode: str
    progression: list[str]
    source: str
    kind: str
    confidence: float
    note: str = ""

    def to_dict(self) -> dict[str, Any]:
        payload = {
            "key": self.key,
            "mode": self.mode,
            "progression": list(self.progression),
            "source": self.source,
            "kind": self.kind,
            "confidence": self.confidence,
        }
        if self.note:
            payload["note"] = self.note
        return payload


def _as_list(value: Any) -> list[str]:
    if not isinstance(value, list):
        return []
    return [str(item).strip() for item in value if isinstance(item, str) and item.strip()]


def _harmony_blob(container: dict[str, Any] | None) -> dict[str, Any]:
    if not isinstance(container, dict):
        return {}
    if isinstance(container.get("harmony"), dict):
        return container["harmony"]
    return container if "key" in container or "chords" in container else {}


def _key_from_harmony(harmony: dict[str, Any]) -> tuple[str | None, str | None, float]:
    key_obj = harmony.get("key") if isinstance(harmony.get("key"), dict) else {}
    root = key_obj.get("root") or harmony.get("keyRoot") or harmony.get("root")
    mode = key_obj.get("mode") or harmony.get("mode")
    try:
        confidence = float(key_obj.get("confidence") if key_obj.get("confidence") is not None else harmony.get("confidence") or 0.0)
    except (TypeError, ValueError):
        confidence = 0.0
    if isinstance(root, str) and root.strip():
        return root.strip(), (str(mode).strip() if isinstance(mode, str) and mode.strip() else DEFAULT_MODE), confidence
    return None, None, 0.0


def _progression_from_harmony(harmony: dict[str, Any]) -> list[str]:
    chords = harmony.get("chords")
    if isinstance(chords, list) and chords:
        symbols: list[str] = []
        for chord in chords:
            if isinstance(chord, str) and chord.strip():
                symbols.append(chord.strip())
            elif isinstance(chord, dict):
                symbol = chord.get("symbol") or chord.get("quality")
                if isinstance(symbol, str) and symbol.strip():
                    symbols.append(symbol.strip())
        if symbols:
            return symbols[:8]
    return []


def _item_overlaps(item: dict[str, Any], start: float | None, end: float | None) -> bool:
    if start is None or end is None:
        return True
    item_start = float(item.get("startSeconds") or 0.0)
    item_end = item_start + float(item.get("lengthSeconds") or 0.0)
    return item_start < end - 1e-4 and item_end > start + 1e-4


def _nearby_midi_harmony(snapshot: dict[str, Any], start: float | None, end: float | None) -> dict[str, Any]:
    analysis = snapshot.get("analysis") if isinstance(snapshot.get("analysis"), dict) else {}
    item_id = analysis.get("itemId") if isinstance(analysis.get("itemId"), str) else None
    if str(analysis.get("sourceKind") or "") == "midi":
        if item_id:
            for track in snapshot.get("tracks") or []:
                if not isinstance(track, dict):
                    continue
                for item in track.get("items") or []:
                    if not isinstance(item, dict):
                        continue
                    if item.get("id") == item_id and _item_overlaps(item, start, end):
                        return _harmony_blob(analysis)
        elif start is None:
            return _harmony_blob(analysis)
    for track in snapshot.get("tracks") or []:
        if not isinstance(track, dict):
            continue
        for item in track.get("items") or []:
            if not isinstance(item, dict):
                continue
            if str(item.get("type") or "").lower() != "midi":
                continue
            if not _item_overlaps(item, start, end):
                continue
            blob = _harmony_blob(item)
            if _key_from_harmony(blob)[0]:
                return blob
    return {}


def resolve_musical_context(
    snapshot: dict[str, Any] | None = None,
    *,
    key: str | None = None,
    mode: str | None = None,
    progression: list[str] | None = None,
    start_seconds: float | None = None,
    end_seconds: float | None = None,
) -> MusicalContext:
    snapshot = snapshot or {}
    explicit_prog = [str(item) for item in progression] if progression else []
    if isinstance(key, str) and key.strip():
        return MusicalContext(
            key=key.strip(),
            mode=(mode.strip() if isinstance(mode, str) and mode.strip() else DEFAULT_MODE),
            progression=explicit_prog or list(DEFAULT_PROGRESSION),
            source="explicit",
            kind="FACT",
            confidence=1.0,
            note="User-supplied key/mode.",
        )

    def _overlay(ctx: MusicalContext) -> MusicalContext:
        if isinstance(mode, str) and mode.strip() and ctx.source != "explicit":
            ctx.mode = mode.strip()
        if explicit_prog:
            ctx.progression = list(explicit_prog)
        return ctx

    analysis = snapshot.get("analysis") if isinstance(snapshot.get("analysis"), dict) else {}
    source_kind = str(analysis.get("sourceKind") or "")
    project_harmony = _harmony_blob(analysis)
    root, analyzed_mode, confidence = _key_from_harmony(project_harmony)
    if root and source_kind == "midi":
        kind = "FACT" if confidence >= 0.99 else "INFERENCE"
        return _overlay(
            MusicalContext(
                key=root,
                mode=analyzed_mode or DEFAULT_MODE,
                progression=_progression_from_harmony(project_harmony) or list(DEFAULT_PROGRESSION),
                source="project_harmony",
                kind=kind,
                confidence=max(confidence, 0.85) if confidence else 0.9,
                note="MIDI harmony from ProjectSnapshot analysis.",
            )
        )

    nearby = _nearby_midi_harmony(snapshot, start_seconds, end_seconds)
    root, analyzed_mode, confidence = _key_from_harmony(nearby)
    if root:
        return _overlay(
            MusicalContext(
                key=root,
                mode=analyzed_mode or DEFAULT_MODE,
                progression=_progression_from_harmony(nearby) or list(DEFAULT_PROGRESSION),
                source="nearby_midi",
                kind="INFERENCE",
                confidence=max(confidence, 0.7) if confidence else 0.75,
                note="Key inferred from nearby MIDI.",
            )
        )

    if source_kind == "audio":
        root, analyzed_mode, confidence = _key_from_harmony(project_harmony)
        if root:
            return _overlay(
                MusicalContext(
                    key=root,
                    mode=analyzed_mode or DEFAULT_MODE,
                    progression=_progression_from_harmony(project_harmony) or list(DEFAULT_PROGRESSION),
                    source="audio_harmony",
                    kind="INFERENCE",
                    confidence=min(max(confidence, 0.4), 0.8) if confidence else 0.55,
                    note="Audio harmony is an estimate, not a MIDI fact.",
                )
            )

    return MusicalContext(
        key=DEFAULT_KEY,
        mode=(mode.strip() if isinstance(mode, str) and mode.strip() else DEFAULT_MODE),
        progression=explicit_prog or list(DEFAULT_PROGRESSION),
        source="generated_default",
        kind="DEFAULT",
        confidence=0.4,
        note="Deterministic default C major I–V–vi–IV. Not read from the project.",
    )
