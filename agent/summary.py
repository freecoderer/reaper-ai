"""Compact project snapshot for the local frontend. Not a DAW replacement."""

from __future__ import annotations

from typing import Any


def _time_signature(state: dict[str, Any]) -> str:
    signature = state.get("timeSignature")
    if isinstance(signature, str) and signature.strip():
        return signature
    if isinstance(signature, dict):
        numerator = signature.get("numerator", 4)
        denominator = signature.get("denominator", 4)
        return f"{numerator}/{denominator}"
    return "4/4"


def _transport(state: dict[str, Any]) -> dict[str, bool]:
    transport = state.get("transport")
    if not isinstance(transport, dict):
        return {"playing": False, "paused": False, "recording": False}
    return {
        "playing": bool(transport.get("playing")),
        "paused": bool(transport.get("paused")),
        "recording": bool(transport.get("recording")),
    }


def summarize_track(track: dict[str, Any]) -> dict[str, Any]:
    items = track.get("items") if isinstance(track.get("items"), list) else []
    return {
        "id": track.get("id"),
        "name": track.get("name") or "",
        "volume": track.get("volume", 1.0),
        "pan": track.get("pan", 0.0),
        "mute": bool(track.get("mute")),
        "solo": bool(track.get("solo")),
        "itemCount": len(items),
    }


def summarize_section(section: dict[str, Any]) -> dict[str, Any]:
    return {
        "id": section.get("id"),
        "name": section.get("name") or "",
        "type": section.get("type") or "custom",
        "startBar": section.get("startBar"),
        "lengthBars": section.get("lengthBars"),
    }


def summarize_project(state: dict[str, Any] | None) -> dict[str, Any]:
    if not isinstance(state, dict):
        state = {}
    tracks = [summarize_track(track) for track in (state.get("tracks") or []) if isinstance(track, dict)]
    sections = [
        summarize_section(section) for section in (state.get("sections") or []) if isinstance(section, dict)
    ]
    return {
        "tempo": state.get("tempo"),
        "timeSignature": _time_signature(state),
        "lengthSeconds": state.get("lengthSeconds"),
        "transport": _transport(state),
        "trackCount": len(tracks),
        "tracks": tracks,
        "sections": sections,
    }
