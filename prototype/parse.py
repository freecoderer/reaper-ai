"""Tiny natural-language parser for the first-sound prototype. Not the Production IR planner."""

from __future__ import annotations

import re
from dataclasses import dataclass
from typing import Literal

Action = Literal["create", "simplify", "rewrite_tail"]

_PUNCT_END = re.compile(r"[.!?]+$")


def _normalize(text: str) -> str:
    cleaned = text.strip().replace("—", " ").replace("–", "-")
    cleaned = _PUNCT_END.sub("", cleaned)
    cleaned = re.sub(r"\s+", " ", cleaned)
    return cleaned.strip().lower()

_BPM = re.compile(r"(\d+(?:\.\d+)?)\s*bpm")
_BARS = re.compile(r"(\d+(?:\.\d+)?)\s*[\s-]*bars?")
_KEY = re.compile(
    r"\bin\s+([a-g])\s*(#|b|sharp|flat)?\s*(minor|min|major|maj)?",
    re.IGNORECASE,
)
_KEY_PC = {
    "c": 0,
    "c#": 1,
    "db": 1,
    "d": 2,
    "d#": 3,
    "eb": 3,
    "e": 4,
    "f": 5,
    "f#": 6,
    "gb": 6,
    "g": 7,
    "g#": 8,
    "ab": 8,
    "a": 9,
    "a#": 10,
    "bb": 10,
    "b": 11,
}


@dataclass
class MelodyRequest:
    action: Action
    tempo_bpm: float = 92.0
    key_root: str = "A"
    mode: str = "minor"
    bars: int = 8
    density: str = "sparse"
    mood: str = "melancholic"
    style: str = "melancholic"
    track_name: str = "Prototype Melody"
    tempo_explicit: bool = False
    raw: str = ""

    @property
    def key_pc(self) -> int:
        token = self.key_root.lower().replace("sharp", "#").replace("flat", "b")
        return _KEY_PC.get(token, 9)


def match_prototype_utterance(utterance: str) -> Action | None:
    text = _normalize(utterance)
    if not text:
        return None
    if "dream pop" in text or "dreampop" in text or "드림팝" in text:
        return None
    if "simpler" in text and ("repetitive" in text or "repeat" in text):
        return "simplify"
    if "make it simpler" in text:
        return "simplify"
    if ("first two bars" in text or "first 2 bars") and "rewrite" in text:
        return "rewrite_tail"
    creating = any(word in text for word in ("create", "write", "generate", "compose", "make", "만들", "작곡"))
    musical = any(word in text for word in ("melody", "멜로디", "riff", "phrase", "프레이즈"))
    melancholic = any(token in text for token in ("sparse", "melancholic", "minor", "bpm", "sad", "dark"))
    funky_style = any(
        token in text
        for token in ("steve lacy", "syncopat", "funky", "funk", "싱코", "펑키")
    )
    guitar_word = any(token in text for token in ("guitar", "기타"))
    # "guitar" alone is mix/sound language ("make the guitar quieter"). It is not a
    # first-sound create. Funky guitar needs a style token or an explicit melody word.
    if creating and musical:
        return "create"
    if funky_style and (musical or (creating and guitar_word)):
        return "create"
    if creating and melancholic and musical:
        return "create"
    return None


def parse_melody_request(utterance: str) -> MelodyRequest | None:
    action = match_prototype_utterance(utterance)
    if action is None:
        return None
    text = _normalize(utterance)
    req = MelodyRequest(action=action, raw=utterance.strip())
    bpm = _BPM.search(text)
    if bpm:
        req.tempo_bpm = float(bpm.group(1))
        req.tempo_explicit = True
    bars = _BARS.search(text)
    if bars:
        req.bars = max(1, int(float(bars.group(1))))
    key = _KEY.search(text)
    if key:
        letter = key.group(1).upper()
        accidental = (key.group(2) or "").lower()
        if accidental in {"#", "sharp"}:
            req.key_root = letter + "#"
        elif accidental in {"b", "flat"}:
            req.key_root = letter + "b"
        else:
            req.key_root = letter
        mode = (key.group(3) or "minor").lower()
        req.mode = "major" if mode in {"major", "maj"} else "minor"
    if "dense" in text or "busy" in text:
        req.density = "dense"
    elif "sparse" in text:
        req.density = "sparse"
    if any(
        token in text
        for token in ("steve lacy", "syncopat", "funky", "funk", "guitar", "기타", "싱코", "펑키")
    ):
        req.mood = "funky"
        req.style = "funky_guitar"
        req.density = "sparse"
        req.track_name = "Funky Guitar Melody"
        if not req.tempo_explicit:
            req.tempo_bpm = 90.0
    elif any(token in text for token in ("melancholic", "sad", "dark", "minor")):
        req.mood = "melancholic"
        req.style = "melancholic"
        req.track_name = "Prototype Melody"
    return req
