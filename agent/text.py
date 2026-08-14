"""Utterance normalization shared by the matcher and mock LLM fixtures."""

from __future__ import annotations

import re

_PUNCT_END = re.compile(r"[.!?]+$")


def normalize_utterance(text: str) -> str:
    cleaned = text.strip().replace("—", " ").replace("–", "-")
    cleaned = _PUNCT_END.sub("", cleaned)
    cleaned = re.sub(r"\s+", " ", cleaned)
    return cleaned.strip().lower()
