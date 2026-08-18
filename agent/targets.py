"""CB-03 TargetResolver: '두 번째 asdf', 'chorus guitar', 'last synth' → stable IDs.

Ambiguous matches fail with a question. Do not silently pick a tie.
Does not invent a second REAPER stack; snapshot tracks/sections are the source of truth.
"""

from __future__ import annotations

import re
from dataclasses import dataclass, field
from typing import Any

from agent.range import RangeError, find_authoring_section

_ORDINAL_VALUES = {
    "first": 1,
    "1st": 1,
    "second": 2,
    "2nd": 2,
    "third": 3,
    "3rd": 3,
    "fourth": 4,
    "4th": 4,
    "last": -1,
    "첫번째": 1,
    "첫 번째": 1,
    "두번째": 2,
    "두 번째": 2,
    "세번째": 3,
    "세 번째": 3,
    "네번째": 4,
    "네 번째": 4,
    "마지막": -1,
}
_ROLE_ALIASES = {
    "gtr": "guitar",
    "guitars": "guitar",
    "기타": "guitar",
    "vox": "vocal",
    "voice": "vocal",
    "vocals": "vocal",
    "singer": "vocal",
    "보컬": "vocal",
    "drum": "drums",
    "kit": "drums",
    "드럼": "drums",
    "bassline": "bass",
    "베이스": "bass",
    "piano": "piano",
    "keys": "keys",
    "피아노": "piano",
    "synth": "synth",
    "synths": "synth",
    "신스": "synth",
    "신디": "synth",
    "pad": "pad",
    "패드": "pad",
    "asdf": "asdf",
}
_SECTION_ALIASES = {
    "intro": "intro",
    "인트로": "intro",
    "verse": "verse",
    "벌스": "verse",
    "버스": "verse",
    "chorus": "chorus",
    "코러스": "chorus",
    "bridge": "bridge",
    "브리지": "bridge",
    "브릿지": "bridge",
    "outro": "outro",
    "아웃트로": "outro",
    "prechorus": "pre_chorus",
    "pre_chorus": "pre_chorus",
    "pre chorus": "pre_chorus",
    "프리코러스": "pre_chorus",
}
_CONTEXT_WORDS = {"it", "that", "this", "last", "last_track", "the track", "the last track"}
_ORDINAL_RE = re.compile(
    r"^(?:the\s+)?(?P<ord>first|1st|second|2nd|third|3rd|fourth|4th|last|"
    r"첫\s*번째|두\s*번째|세\s*번째|네\s*번째|첫번째|두번째|세번째|네번째|마지막)\s+",
    re.IGNORECASE,
)
_IN_SECTION_RE = re.compile(
    r"(?:in|on|of)\s+(?:the\s+)?(?P<section>intro|verse|pre[-\s]?chorus|chorus|bridge|outro)"
    r"(?:\s+section)?\s*$",
    re.IGNORECASE,
)
_LEAD_SECTION_RE = re.compile(
    r"^(?:the\s+)?(?P<section>intro|verse|pre[-\s]?chorus|chorus|bridge|outro|"
    r"인트로|벌스|버스|코러스|브리지|브릿지|아웃트로|프리코러스)\s+",
    re.IGNORECASE,
)
_KO_IN_SECTION_RE = re.compile(
    r"(?P<section>인트로|벌스|버스|코러스|브리지|브릿지|아웃트로|verse|chorus)(?:의|에|에서)\s*"
)


class TargetError(ValueError):
    def __init__(self, message: str, candidates: list[dict[str, Any]] | None = None) -> None:
        super().__init__(message)
        self.message = message
        self.candidates = candidates or []


@dataclass
class TargetHit:
    track_id: str
    name: str
    confidence: float
    kind: str
    query: str
    occurrence: int | None = None
    section_id: str | None = None
    candidates: list[dict[str, Any]] = field(default_factory=list)

    def to_dict(self) -> dict[str, Any]:
        payload = {
            "trackId": self.track_id,
            "name": self.name,
            "confidence": self.confidence,
            "kind": self.kind,
            "query": self.query,
        }
        if self.occurrence is not None:
            payload["occurrence"] = self.occurrence
        if self.section_id:
            payload["sectionId"] = self.section_id
        if self.candidates:
            payload["candidates"] = list(self.candidates)
        return payload


def _norm(value: str) -> str:
    return re.sub(r"\s+", " ", value.strip().lower().replace("-", " "))


def _role(value: str) -> str:
    key = _norm(value)
    return _ROLE_ALIASES.get(key, key)


def _section_type(value: str) -> str:
    key = _norm(value).replace(" ", "_")
    return _SECTION_ALIASES.get(key, _SECTION_ALIASES.get(value.strip().lower(), key))


def parse_target(query: str) -> dict[str, Any]:
    raw = re.sub(r"\s+", " ", (query or "").strip())
    if not raw:
        raise TargetError("target query is empty.")
    if raw.startswith("track_") and " " not in raw:
        return {"trackId": raw}
    text = raw
    fields: dict[str, Any] = {"query": raw}
    ordinal = _ORDINAL_RE.match(text)
    if ordinal:
        token = _norm(ordinal.group("ord"))
        fields["occurrence"] = _ORDINAL_VALUES.get(token, _ORDINAL_VALUES.get(token.replace(" ", ""), None))
        text = text[ordinal.end() :].strip()
    in_section = _IN_SECTION_RE.search(text)
    if in_section:
        fields["sectionType"] = _section_type(in_section.group("section"))
        text = (text[: in_section.start()] + " " + text[in_section.end() :]).strip()
    ko_section = _KO_IN_SECTION_RE.search(text)
    if ko_section and "sectionType" not in fields:
        fields["sectionType"] = _section_type(ko_section.group("section"))
        text = (text[: ko_section.start()] + " " + text[ko_section.end() :]).strip()
    lead = _LEAD_SECTION_RE.match(text)
    if lead and "sectionType" not in fields:
        fields["sectionType"] = _section_type(lead.group("section"))
        text = text[lead.end() :].strip()
    name = text.strip(" ,")
    if name:
        fields["name"] = name
        fields["role"] = _role(name)
    return fields


def _tracks(snapshot: dict[str, Any]) -> list[dict[str, Any]]:
    rows = []
    for index, track in enumerate(snapshot.get("tracks") or []):
        if not isinstance(track, dict) or not isinstance(track.get("id"), str):
            continue
        if not str(track["id"]).startswith("track_"):
            continue
        item = dict(track)
        if "index" not in item:
            item["index"] = index
        rows.append(item)
    rows.sort(key=lambda row: int(row.get("index") or 0))
    return rows


def _score_track(track: dict[str, Any], name: str | None, role: str | None) -> int:
    track_name = str(track.get("name") or "")
    lowered = track_name.strip().lower()
    query = _norm(name or "")
    role_key = _role(role or name or "")
    if not query and not role_key:
        return 0
    if query and lowered == query:
        return 4
    if query and (lowered.startswith(query) or query in lowered):
        return 3 if lowered.startswith(query) else 2
    if role_key and role_key not in {"asdf"} and (role_key in lowered or _role(lowered) == role_key):
        return 2 if lowered.startswith(role_key) or _role(lowered) == role_key else 1
    return 0


def _item_overlaps(item: dict[str, Any], start: float, end: float) -> bool:
    item_start = float(item.get("startSeconds") or 0.0)
    item_end = item_start + float(item.get("lengthSeconds") or 0.0)
    return item_start < end - 1e-4 and item_end > start + 1e-4


def _section_span(snapshot: dict[str, Any], parsed: dict[str, Any]) -> tuple[str | None, float, float] | None:
    if not parsed.get("sectionType") and not parsed.get("sectionName") and not parsed.get("sectionId"):
        return None
    try:
        section = find_authoring_section(
            snapshot,
            section_id=parsed.get("sectionId"),
            section_type=parsed.get("sectionType"),
            section_name=parsed.get("sectionName"),
            occurrence=parsed.get("sectionOccurrence"),
        )
    except RangeError as exc:
        raise TargetError(str(exc)) from exc
    start = float(section.get("startSeconds") or 0.0)
    end = float(section.get("endSeconds") or (start + 1.0))
    return str(section.get("id") or "") or None, start, end


def resolve_target(
    query: str | dict[str, Any],
    snapshot: dict[str, Any] | None = None,
    *,
    last_track_id: str | None = None,
    required: bool = True,
) -> TargetHit | None:
    snapshot = snapshot or {}
    parsed = parse_target(query) if isinstance(query, str) else dict(query or {})
    raw_query = parsed.get("query") if isinstance(parsed.get("query"), str) else (
        query if isinstance(query, str) else str(parsed.get("name") or "")
    )

    track_id = parsed.get("trackId")
    if isinstance(track_id, str) and track_id.startswith("track_"):
        for track in _tracks(snapshot):
            if track["id"] == track_id:
                return TargetHit(track_id, str(track.get("name") or ""), 1.0, "FACT", raw_query)
        if required:
            raise TargetError(f"Track {track_id} does not exist.")
        return None

    name = parsed.get("name") if isinstance(parsed.get("name"), str) else None
    role = parsed.get("role") if isinstance(parsed.get("role"), str) else None
    occurrence = parsed.get("occurrence")
    if occurrence is not None:
        try:
            occurrence = int(occurrence)
        except (TypeError, ValueError) as exc:
            raise TargetError("occurrence must be -1 (last) or 1-32.") from exc

    context_name = _norm(name or "")
    if context_name in {"track", "the track"} and occurrence == -1:
        context_name = "last"
    if not name and occurrence == -1 and not parsed.get("sectionType"):
        context_name = "last"
    if context_name in _CONTEXT_WORDS or (not name and occurrence is None and not parsed.get("sectionType")):
        if last_track_id:
            for track in _tracks(snapshot):
                if track["id"] == last_track_id:
                    return TargetHit(last_track_id, str(track.get("name") or ""), 0.9, "FACT", raw_query)
            return TargetHit(last_track_id, "", 0.7, "INFERENCE", raw_query)
        if required:
            raise TargetError("No track is in conversational context to resolve 'it'.")
        return None

    scored: list[tuple[int, dict[str, Any]]] = []
    for track in _tracks(snapshot):
        score = _score_track(track, name, role)
        if score > 0:
            scored.append((score, track))

    section_id = None
    span = _section_span(snapshot, parsed)
    if span:
        section_id, start, end = span
        overlapping = [
            (score, track)
            for score, track in scored
            if any(_item_overlaps(item, start, end) for item in (track.get("items") or []) if isinstance(item, dict))
        ]
        if overlapping:
            scored = overlapping
        elif not scored:
            raise TargetError(f"No track matches {raw_query!r} in that section.")

    if not scored:
        if required:
            raise TargetError(f"Could not resolve track target {raw_query!r}.")
        return None

    scored.sort(key=lambda row: (int(row[1].get("index") or 0), -row[0]))
    candidates = [
        {"trackId": track["id"], "name": track.get("name"), "index": track.get("index"), "score": score}
        for score, track in scored
    ]

    if occurrence is not None:
        if occurrence == -1:
            score, track = scored[-1]
        elif occurrence < 1 or occurrence > len(scored):
            raise TargetError(
                f"occurrence {occurrence} is out of range for {len(scored)} match(es) of {raw_query!r}. "
                "Pass a 1-based occurrence or an exact trackId.",
                candidates,
            )
        else:
            score, track = scored[occurrence - 1]
        kind = "FACT" if score >= 3 else "INFERENCE"
        return TargetHit(
            str(track["id"]),
            str(track.get("name") or ""),
            1.0 if score >= 4 else 0.85,
            kind,
            raw_query,
            occurrence=occurrence,
            section_id=section_id,
            candidates=candidates,
        )

    best = max(row[0] for row in scored)
    top = [(score, track) for score, track in scored if score == best]
    if len(top) > 1:
        names = ", ".join(f"{c['name']} ({c['trackId']})" for c in candidates if c["score"] == best)
        raise TargetError(
            f"Ambiguous target {raw_query!r}: {len(top)} matches ({names}). "
            "Pass occurrence (1-based, or -1 for last) or trackId.",
            candidates,
        )
    score, track = top[0]
    kind = "FACT" if score >= 4 else "INFERENCE"
    confidence = {4: 0.95, 3: 0.85, 2: 0.75, 1: 0.6}.get(score, 0.5)
    return TargetHit(
        str(track["id"]),
        str(track.get("name") or ""),
        confidence,
        kind,
        raw_query,
        section_id=section_id,
        candidates=candidates,
    )
