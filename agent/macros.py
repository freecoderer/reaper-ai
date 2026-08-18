"""CB-04 named ProductionPlan macros. Expand to existing intents only."""

from __future__ import annotations

from typing import Any

from agent.range import next_section_start_bar
from agent.schemas import ProductionPlan, UnsupportedIntent, parse_production_plan

MACRO_DREAM_POP_VERSE = "dream_pop_verse"
MACRO_DREAM_POP_CHORUS = "dream_pop_chorus"
MACRO_NAMES = (MACRO_DREAM_POP_VERSE, MACRO_DREAM_POP_CHORUS)

_SECTION = {
    MACRO_DREAM_POP_VERSE: ("Verse", "verse", "Dream Pad", "AI Melody"),
    MACRO_DREAM_POP_CHORUS: ("Chorus", "chorus", "Chorus Pad", "Chorus Melody"),
}


def list_macros() -> list[dict[str, str]]:
    return [
        {
            "name": MACRO_DREAM_POP_VERSE,
            "plan": "8-bar dream pop verse: section, pad, melody, wash, slight backward mix.",
        },
        {
            "name": MACRO_DREAM_POP_CHORUS,
            "plan": "8-bar dream pop chorus: section, pad, melody, wash, slight backward mix.",
        },
    ]


def expand_macro(
    name: str,
    snapshot: dict[str, Any] | None = None,
    *,
    bars: float | None = None,
    start_bar: int | None = None,
    key: str | None = None,
    mode: str | None = None,
    tempo_bpm: float | None = None,
) -> ProductionPlan:
    key_name = (name or "").strip().lower().replace("-", "_").replace(" ", "_")
    if key_name not in _SECTION:
        raise UnsupportedIntent(
            f"Unknown production macro {name!r}. Supported: {', '.join(MACRO_NAMES)}.",
            "INVALID_PLAN",
        )
    length = 8.0 if bars is None else float(bars)
    if length <= 0:
        raise UnsupportedIntent("macro bars must be a positive number.", "INVALID_PLAN")
    snapshot = snapshot or {}
    start = int(start_bar) if start_bar is not None else next_section_start_bar(snapshot)
    if start < 1:
        raise UnsupportedIntent("macro startBar must be >= 1.", "INVALID_PLAN")
    end = start + int(round(length)) - 1
    if end < start:
        end = start
    display, section_type, pad_name, melody_name = _SECTION[key_name]
    intents: list[dict[str, Any]] = []
    if tempo_bpm is not None:
        intents.append({"type": "SetTempo", "bpm": float(tempo_bpm)})
    intents.append(
        {
            "type": "CreateSection",
            "name": display,
            "sectionType": section_type,
            "startBar": start,
            "endBar": end,
        }
    )
    for role, track_name in (("pad", pad_name), ("melody", melody_name)):
        part: dict[str, Any] = {
            "type": "CreateMidiPart",
            "role": role,
            "style": "dream_pop",
            "trackName": track_name,
            "startBar": start,
            "endBar": end,
            "bars": float(end - start + 1),
        }
        if isinstance(key, str) and key.strip():
            part["key"] = key.strip()
        if isinstance(mode, str) and mode.strip():
            part["mode"] = mode.strip()
        intents.append(part)
    intents.append({"type": "MakeDreamier", "target": pad_name, "amount": 0.6})
    intents.append({"type": "MoveInstrumentBackward", "target": pad_name, "amount": 0.35})
    return parse_production_plan(
        {
            "plan": (
                f"{end - start + 1:g}-bar dream pop {section_type}: "
                f"{display} section, {pad_name}, {melody_name}, wash, slight backward mix."
            ),
            "intents": intents,
        }
    )
