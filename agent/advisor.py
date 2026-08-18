"""Phase 19–20 advisor. Snapshot in, FACT/INFERENCE/SUGGESTION out.

Does not mutate REAPER. Suggestions may include a proposed ProductionPlan with
apply=false. Explicit Apply is agent.apply_advice / MCP apply_advice.
Not an LLM runtime.
"""

from __future__ import annotations

import re
from dataclasses import dataclass, field
from typing import Any

from agent.music_context import resolve_musical_context
from agent.range import RangeError, find_authoring_section, next_section_start_bar, seconds_per_bar
from agent.text import normalize_utterance

_KEY = re.compile(
    r"(?:what(?:'s|s| is| are)?(?:\s+the)?\s+key|which key|"
    r"키가\s*(?:뭐|무엇)|무슨\s*키|조(?:가|는)\s*(?:뭐|무엇))",
    re.IGNORECASE,
)
_CHORDS = re.compile(
    r"(?:what(?:'s|s| is| are)?(?:\s+the)?\s+chords?|which chords?|"
    r"코드(?:가|는)\s*(?:뭐|무엇)|무슨\s*코드|화음)",
    re.IGNORECASE,
)
_ANALYZE = re.compile(
    r"^(?:please\s+)?(?:analyze|analyse|inspect)(?:\s+(?:this|the|my))?\s+project|"
    r"^(?:이\s*)?프로젝트(?:를|좀)?\s*분석",
    re.IGNORECASE,
)
_PROBLEMS = re.compile(
    r"(?:three\s+)?(?:biggest\s+)?production\s+problems|프로덕션\s*문제|문제점\s*(?:세\s*가지|3가지)?",
    re.IGNORECASE,
)
_PRODUCER = re.compile(
    r"(?:producer\s+perspective|from a producer|프로듀서\s*(?:관점|입장))",
    re.IGNORECASE,
)
_MIX = re.compile(
    r"(?:mix\s*engineer|from a mix|믹스\s*엔지니어|믹싱\s*관점)",
    re.IGNORECASE,
)
_CHORUS_WEAK = re.compile(
    r"(?:(?:why\s+(?:does|is)\s+(?:the\s+)?)?(?:chorus|코러스).{0,48}(?:weak|thin|quiet|flat|small|왜|약)|"
    r"(?:weak|thin|약).{0,24}(?:chorus|코러스))",
    re.IGNORECASE,
)
_HISTORY = re.compile(
    r"(?:that mix was better|better before|previous\s+(?:mix|version)|이전\s*믹스|아까(?:가)?\s*나았)",
    re.IGNORECASE,
)
_BASS_BUSY = re.compile(
    r"(?:bass.{0,48}(?:busy|dense|too much).{0,32}verse|"
    r"verse.{0,32}bass.{0,32}(?:busy|dense|too much)|"
    r"베이스.{0,24}(?:바빠|많다|busy|밀도).{0,20}(?:버스|verse)|"
    r"(?:버스|verse).{0,20}베이스.{0,20}(?:바빠|많다|busy))",
    re.IGNORECASE,
)
_THREE_VERSIONS = re.compile(
    r"(?:three versions|3 versions|세\s*개의?\s*버전|버전\s*세\s*개)",
    re.IGNORECASE,
)
_CAPTURE_VERSION = re.compile(
    r"^(?:please\s+)?(?:save|capture|store)\s+(?:this\s+)?(?:mix\s+)?(?:as\s+)?(?:version\s+)?(?P<en>[a-z0-9][a-z0-9_-]{0,31})?[.!?]*$|"
    r"^(?:이\s*)?(?:믹스\s*)?버전(?:을)?\s*저장[.!?]*$|"
    r"^(?P<ko>[a-z0-9][a-z0-9_-]{0,31})(?:로|으로)\s*저장[.!?]*$",
    re.IGNORECASE,
)
_RESTORE_VERSION = re.compile(
    r"^(?:please\s+)?i like\s+(?:version\s+)?(?P<en>[a-z0-9][a-z0-9_-]{0,31})(?:\.?\s+use that)?[.!?]*$|"
    r"^(?:please\s+)?(?:restore|use version)\s+(?P<en2>[a-z0-9][a-z0-9_-]{0,31})[.!?]*$|"
    r"^(?P<ko>[a-z0-9][a-z0-9_-]{0,31})(?:로|를)\s*(?:해|써|적용)(?:줘)?[.!?]*$|"
    r"^버전\s*(?P<kover>[a-z0-9][a-z0-9_-]{0,31})(?:으로|로)?\s*(?:돌려|복원|써)",
    re.IGNORECASE,
)
_APPLY_ADVICE = re.compile(
    r"^(?:please\s+)?(?:apply|do)\s+(?:that|it|this|the\s+(?:suggestion|advice|plan|fix))(?:\s+please)?$|"
    r"^(?:그(?:거|걸| 제안| 조언)|이 제안|제안|조언)(?:을|를)?\s*(?:적용|실행)(?:해(?:\s*줘|요|라)?)?$|"
    r"^적용해(?:\s*줘|요)?$|"
    r"^그거\s*해(?:줘)?$",
    re.IGNORECASE,
)


def _item(kind: str, topic: str, text: str, confidence: float) -> dict[str, Any]:
    row: dict[str, Any] = {
        "kind": kind,
        "topic": topic,
        "text": text,
        "confidence": round(float(confidence), 3),
    }
    if kind == "SUGGESTION":
        row["apply"] = False
        row["applyable"] = False
    return row


def _track_label(track: dict[str, Any]) -> str:
    return str(track.get("name") or track.get("id") or "track")


def _find_named_track(snapshot: dict[str, Any], needles: tuple[str, ...]) -> dict[str, Any] | None:
    lowered = tuple(item.lower() for item in needles)
    for track in _tracks(snapshot):
        name = _track_label(track).lower()
        if any(needle in name for needle in lowered):
            return track
    return None


def _prefer_wash_target(snapshot: dict[str, Any]) -> str | None:
    preferred = _find_named_track(snapshot, ("pad", "vocal", "vox", "guitar", "리드", "패드", "보컬", "기타"))
    if preferred is not None:
        return _track_label(preferred)
    tracks = [track for track in _tracks(snapshot) if not bool(track.get("mute"))]
    if tracks:
        return _track_label(tracks[0])
    return None


def plan_for_topic(
    topic: str,
    snapshot: dict[str, Any],
    *,
    extra: dict[str, Any] | None = None,
) -> dict[str, Any] | None:
    extra = extra or {}
    if topic == "mix_balance":
        return {"plan": "Balance track levels slightly.", "intents": [{"type": "BalanceTracks", "amount": 0.6}]}
    if topic == "loud_track":
        target = extra.get("target")
        if not isinstance(target, str) or not target.strip():
            return None
        name = target.strip()
        return {
            "plan": f"Lower {name} slightly.",
            "intents": [{"type": "MakeQuieter", "target": name, "factor": 0.5}],
        }
    if topic == "dry_mix":
        track = extra.get("target") if isinstance(extra.get("target"), str) else None
        track = (track or _prefer_wash_target(snapshot) or "").strip()
        if not track:
            return None
        return {
            "plan": f"Add wash on {track}.",
            "intents": [{"type": "MakeDreamier", "target": track, "amount": 0.6}],
        }
    if topic == "empty":
        return {
            "plan": "Create a verse and a melody part.",
            "intents": [
                {"type": "CreateSection", "name": "Verse", "sectionType": "verse", "lengthBars": 8},
                {
                    "type": "CreateMidiPart",
                    "role": "melody",
                    "trackName": "AI Melody",
                    "bars": 8,
                    "style": "dream_pop",
                },
            ],
        }
    if topic == "no_sections":
        return {
            "plan": "Create a verse section.",
            "intents": [{"type": "CreateSection", "name": "Verse", "sectionType": "verse", "lengthBars": 8}],
        }
    if topic == "no_chorus":
        return {
            "plan": "Add a chorus section.",
            "intents": [
                {
                    "type": "CreateSection",
                    "name": "Chorus",
                    "sectionType": "chorus",
                    "lengthBars": 8,
                    "startBar": next_section_start_bar(snapshot),
                }
            ],
        }
    if topic == "chorus_energy":
        return {
            "plan": "Raise chorus energy.",
            "intents": [{"type": "IncreaseSectionEnergy", "sectionType": "chorus", "amount": 0.6}],
        }
    if topic == "bass_verse":
        target = extra.get("target")
        if not isinstance(target, str) or not target.strip():
            return None
        name = target.strip()
        return {
            "plan": f"Lower {name} (track-level; not phrase-local verse thinning).",
            "intents": [{"type": "MakeQuieter", "target": name, "factor": 0.5}],
        }
    return None


def _suggest(
    topic: str,
    text: str,
    confidence: float,
    snapshot: dict[str, Any],
    *,
    extra: dict[str, Any] | None = None,
) -> dict[str, Any]:
    row = _item("SUGGESTION", topic, text, confidence)
    plan = plan_for_topic(topic, snapshot, extra=extra)
    if plan is not None:
        row["plan"] = plan
        row["applyable"] = True
    return row


def applyable_suggestions(advice: dict[str, Any] | None) -> list[dict[str, Any]]:
    rows: list[dict[str, Any]] = []
    for row in (advice or {}).get("suggestions") or []:
        if not isinstance(row, dict):
            continue
        plan = row.get("plan")
        if row.get("applyable") and isinstance(plan, dict) and plan.get("intents"):
            rows.append(row)
    return rows


def pick_applyable_suggestion(
    advice: dict[str, Any] | None,
    *,
    topic: str | None = None,
    index: int = 0,
) -> dict[str, Any]:
    rows = applyable_suggestions(advice)
    if isinstance(topic, str) and topic.strip():
        wanted = topic.strip()
        for row in rows:
            if row.get("topic") == wanted:
                return row
        raise ValueError(f"No applyable advisor plan for topic {wanted!r}.")
    if not rows:
        raise ValueError(
            "Advice has no applyable production plan. "
            "Diagnosis-only suggestions (key, named-version history) cannot be applied."
        )
    if index < 0 or index >= len(rows):
        raise ValueError(f"apply_advice.index {index} is out of range.")
    return rows[index]


def match_apply_advice_utterance(utterance: str) -> bool:
    text = normalize_utterance(utterance)
    return bool(text) and _APPLY_ADVICE.search(text) is not None


def match_capture_version_utterance(utterance: str) -> str | None:
    text = normalize_utterance(utterance)
    match = _CAPTURE_VERSION.search(text) if text else None
    if not match:
        return None
    name = match.groupdict().get("en") or match.groupdict().get("ko")
    return name.strip() if isinstance(name, str) and name.strip() else ""


def match_restore_version_utterance(utterance: str) -> str | None:
    text = normalize_utterance(utterance)
    match = _RESTORE_VERSION.search(text) if text else None
    if not match:
        return None
    name = match.groupdict().get("en") or match.groupdict().get("en2") or match.groupdict().get("ko") or match.groupdict().get("kover")
    return name.strip() if isinstance(name, str) and name.strip() else None


def _tracks(snapshot: dict[str, Any]) -> list[dict[str, Any]]:
    return [track for track in (snapshot.get("tracks") or []) if isinstance(track, dict)]


def _sections(snapshot: dict[str, Any]) -> list[dict[str, Any]]:
    return [row for row in (snapshot.get("sections") or []) if isinstance(row, dict)]


def _note_count(item: dict[str, Any]) -> int:
    notes = item.get("notes") or []
    count = len(notes) if isinstance(notes, list) else 0
    if item.get("noteCount"):
        try:
            count = max(count, int(item["noteCount"]))
        except (TypeError, ValueError):
            pass
    return count


def _fx_count(track: dict[str, Any]) -> int:
    fx = track.get("fx")
    if isinstance(fx, list):
        return len(fx)
    mix = track.get("fxCount")
    try:
        return int(mix) if mix is not None else 0
    except (TypeError, ValueError):
        return 0


def _span(section: dict[str, Any], snapshot: dict[str, Any]) -> tuple[float, float] | None:
    start = section.get("startSeconds")
    end = section.get("endSeconds")
    try:
        if start is not None and end is not None:
            start_f = float(start)
            end_f = float(end)
            if end_f > start_f:
                return start_f, end_f
    except (TypeError, ValueError):
        pass
    try:
        start_bar = int(section.get("startBar") or 1)
        length = float(section.get("lengthBars") or 0.0)
    except (TypeError, ValueError):
        return None
    if length <= 0:
        return None
    spb = seconds_per_bar(snapshot)
    begin = (start_bar - 1) * spb
    return begin, begin + length * spb


def _overlaps(item: dict[str, Any], start: float, end: float) -> bool:
    try:
        item_start = float(item.get("startSeconds") or 0.0)
        length = float(item.get("lengthSeconds") or 0.0)
    except (TypeError, ValueError):
        return False
    return item_start < end - 1e-4 and item_start + length > start + 1e-4


def _activity(snapshot: dict[str, Any], start: float, end: float) -> dict[str, int]:
    items = 0
    notes = 0
    tracks = 0
    for track in _tracks(snapshot):
        hit = False
        for item in track.get("items") or []:
            if not isinstance(item, dict) or not _overlaps(item, start, end):
                continue
            items += 1
            notes += _note_count(item)
            hit = True
        if hit:
            tracks += 1
    return {"items": items, "notes": notes, "tracks": tracks}


def _find_section(snapshot: dict[str, Any], section_type: str) -> dict[str, Any] | None:
    try:
        return find_authoring_section(snapshot, section_type=section_type)
    except RangeError:
        return None


def infer_advisor_focus(question: str) -> dict[str, str]:
    text = normalize_utterance(question)
    if not text:
        return {"focus": "analyze", "perspective": "general"}
    if _HISTORY.search(text):
        return {"focus": "history", "perspective": "general"}
    if _THREE_VERSIONS.search(text):
        return {"focus": "versions", "perspective": "mix_engineer"}
    if _BASS_BUSY.search(text):
        return {"focus": "bass_verse", "perspective": "producer"}
    if _KEY.search(text):
        return {"focus": "key", "perspective": "general"}
    if _CHORDS.search(text):
        return {"focus": "chords", "perspective": "general"}
    if _CHORUS_WEAK.search(text):
        return {"focus": "chorus", "perspective": "producer"}
    if _PROBLEMS.search(text):
        return {"focus": "problems", "perspective": "general"}
    if _MIX.search(text):
        return {"focus": "analyze", "perspective": "mix_engineer"}
    if _PRODUCER.search(text):
        return {"focus": "analyze", "perspective": "producer"}
    if _ANALYZE.search(text):
        return {"focus": "analyze", "perspective": "general"}
    return {"focus": "analyze", "perspective": "general"}


def match_advisor_question(utterance: str) -> dict[str, str] | None:
    text = normalize_utterance(utterance)
    if not text:
        return None
    if _HISTORY.search(text):
        return infer_advisor_focus(text)
    if _THREE_VERSIONS.search(text):
        return infer_advisor_focus(text)
    if _BASS_BUSY.search(text):
        return infer_advisor_focus(text)
    if _KEY.search(text) or _CHORDS.search(text) or _CHORUS_WEAK.search(text):
        return infer_advisor_focus(text)
    if _PROBLEMS.search(text) or _PRODUCER.search(text) or _MIX.search(text) or _ANALYZE.search(text):
        return infer_advisor_focus(text)
    return None


def _musical_items(snapshot: dict[str, Any], *, want_chords: bool = False) -> list[dict[str, Any]]:
    ctx = resolve_musical_context(snapshot)
    if ctx.kind == "FACT":
        kind = "FACT"
        confidence = ctx.confidence
        prefix = ""
    elif ctx.kind == "DEFAULT":
        kind = "INFERENCE"
        confidence = ctx.confidence
        prefix = "No measured key in this project. Deterministic default: "
    else:
        kind = "INFERENCE"
        confidence = ctx.confidence
        prefix = "Inferred: "
    if want_chords:
        chords = " ".join(ctx.progression) if ctx.progression else "(none)"
        text = f"{prefix}Chords {chords} ({ctx.kind}, source {ctx.source})."
        topic = "chords"
    else:
        text = f"{prefix}Key is {ctx.key} {ctx.mode} ({ctx.kind}, source {ctx.source})."
        topic = "key"
    if ctx.note:
        text = f"{text} {ctx.note}"
    return [_item(kind, topic, text.strip(), confidence)]


def _state_facts(snapshot: dict[str, Any]) -> list[dict[str, Any]]:
    tracks = _tracks(snapshot)
    sections = _sections(snapshot)
    tempo = snapshot.get("tempo")
    facts: list[dict[str, Any]] = []
    if tempo is not None:
        try:
            facts.append(_item("FACT", "tempo", f"Tempo is {float(tempo):g} BPM.", 1.0))
        except (TypeError, ValueError):
            pass
    facts.append(_item("FACT", "tracks", f"The project has {len(tracks)} track(s).", 1.0))
    names = [str(track.get("name") or "") for track in tracks]
    if names:
        facts.append(_item("FACT", "track_names", "Tracks: " + ", ".join(name or "(unnamed)" for name in names[:12]) + ".", 1.0))
    if sections:
        labels = []
        for row in sections[:8]:
            label = str(row.get("name") or row.get("type") or "section")
            labels.append(label)
        facts.append(_item("FACT", "sections", "Sections: " + ", ".join(labels) + ".", 1.0))
    else:
        facts.append(_item("FACT", "sections", "No logical sections (regions) are defined.", 1.0))
    return facts


def _mix_problems(snapshot: dict[str, Any]) -> list[tuple[float, dict[str, Any], dict[str, Any] | None]]:
    tracks = [track for track in _tracks(snapshot) if not bool(track.get("mute"))]
    rows: list[tuple[float, dict[str, Any], dict[str, Any] | None]] = []
    if len(tracks) >= 2:
        volumes: list[tuple[float, str]] = []
        for track in tracks:
            try:
                volumes.append((float(track.get("volume") or 1.0), str(track.get("name") or track.get("id") or "track")))
            except (TypeError, ValueError):
                continue
        if volumes:
            values = [row[0] for row in volumes]
            spread = max(values) - min(values)
            if spread <= 0.05 and all(abs(value - 1.0) <= 0.08 for value in values):
                problem = _item(
                    "INFERENCE",
                    "mix_balance",
                    "Instrument volumes are all near unity; the mix has little level contrast.",
                    0.62,
                )
                suggestion = _suggest(
                    "mix_balance",
                    "Balance tracks or pull a pad/guitar back slightly. Not applied.",
                    0.55,
                    snapshot,
                )
                rows.append((0.62, problem, suggestion))
            loud = max(volumes, key=lambda row: row[0])
            if loud[0] >= 1.6:
                problem = _item(
                    "INFERENCE",
                    "loud_track",
                    f"{loud[1]} is hot (linear volume {loud[0]:g}).",
                    0.7,
                )
                suggestion = _suggest(
                    "loud_track",
                    f"Lower {loud[1]} or move it backward. Not applied.",
                    0.6,
                    snapshot,
                    extra={"target": loud[1]},
                )
                rows.append((0.7, problem, suggestion))
    fx_tracks = [track for track in tracks if _fx_count(track) > 0]
    if tracks and not fx_tracks:
        rows.append(
            (
                0.5,
                _item("INFERENCE", "dry_mix", "No track FX are present; the session is dry.", 0.5),
                _suggest(
                    "dry_mix",
                    "Add space (reverb/send) on a pad or vocal if you want wash. Not applied.",
                    0.45,
                    snapshot,
                ),
            )
        )
    return rows


def _arrangement_problems(snapshot: dict[str, Any]) -> list[tuple[float, dict[str, Any], dict[str, Any] | None]]:
    rows: list[tuple[float, dict[str, Any], dict[str, Any] | None]] = []
    tracks = _tracks(snapshot)
    items = sum(len(track.get("items") or []) for track in tracks)
    if not tracks or items == 0:
        rows.append(
            (
                0.9,
                _item("INFERENCE", "empty", "The project has no playable items yet.", 0.9),
                _suggest(
                    "empty",
                    "Start with a section and a MIDI part if you want music. Not applied.",
                    0.6,
                    snapshot,
                ),
            )
        )
        return rows
    if not _sections(snapshot):
        rows.append(
            (
                0.55,
                _item("INFERENCE", "no_sections", "There are items but no named sections, so arrangement contrast is unclear.", 0.55),
                _suggest(
                    "no_sections",
                    "Create verse/chorus sections to give the advisor a map. Not applied.",
                    0.5,
                    snapshot,
                ),
            )
        )
    verse = _find_section(snapshot, "verse")
    chorus = _find_section(snapshot, "chorus")
    if verse and not chorus:
        rows.append(
            (
                0.58,
                _item("INFERENCE", "no_chorus", "A verse exists but there is no chorus section.", 0.58),
                _suggest(
                    "no_chorus",
                    "Add a chorus section when you want a lift. Not applied.",
                    0.5,
                    snapshot,
                ),
            )
        )
    if verse and chorus:
        verse_span = _span(verse, snapshot)
        chorus_span = _span(chorus, snapshot)
        if verse_span and chorus_span:
            verse_act = _activity(snapshot, *verse_span)
            chorus_act = _activity(snapshot, *chorus_span)
            weaker = (
                chorus_act["notes"] < verse_act["notes"] * 0.75
                or chorus_act["items"] < verse_act["items"]
                or (verse_act["items"] > 0 and chorus_act["items"] == 0)
            )
            if weaker:
                problem = _item(
                    "INFERENCE",
                    "chorus_energy",
                    (
                        f"The chorus looks thinner than the verse "
                        f"(chorus {chorus_act['items']} item(s)/{chorus_act['notes']} note(s) vs "
                        f"verse {verse_act['items']}/{verse_act['notes']})."
                    ),
                    0.68,
                )
                suggestion = _suggest(
                    "chorus_energy",
                    "Widen or raise chorus energy (arrangement), or add a layer. Not applied.",
                    0.58,
                    snapshot,
                )
                rows.append((0.68, problem, suggestion))
    return rows


def _bass_verse_row(snapshot: dict[str, Any]) -> tuple[float, dict[str, Any], dict[str, Any] | None]:
    verse = _find_section(snapshot, "verse")
    bass = _find_named_track(snapshot, ("bass", "베이스"))
    if bass is None:
        return (
            0.7,
            _item("INFERENCE", "bass_verse", "No bass track is named, so verse bass density cannot be judged.", 0.7),
            _item(
                "SUGGESTION",
                "bass_verse",
                "Name a bass track if you want a bass-only suggestion. Not applied.",
                0.4,
            ),
        )
    name = _track_label(bass)
    if verse is None:
        problem = _item(
            "INFERENCE",
            "bass_verse",
            f"{name} exists but there is no verse section, so verse-only thinning is a gap.",
            0.62,
        )
    else:
        problem = _item(
            "INFERENCE",
            "bass_verse",
            f"{name} can be lowered. Phrase-local 'only in the verse' note thinning is not implemented.",
            0.64,
        )
    suggestion = _suggest(
        "bass_verse",
        f"Lower {name} slightly (track-level). Not applied.",
        0.55,
        snapshot,
        extra={"target": name},
    )
    return (0.64, problem, suggestion)


@dataclass
class AdviceReport:
    question: str
    focus: str
    perspective: str
    musical: dict[str, Any]
    observations: list[dict[str, Any]] = field(default_factory=list)
    problems: list[dict[str, Any]] = field(default_factory=list)
    suggestions: list[dict[str, Any]] = field(default_factory=list)
    summary: str = ""

    def to_dict(self) -> dict[str, Any]:
        proposed = [row["plan"] for row in self.suggestions if row.get("applyable") and row.get("plan")]
        return {
            "readOnly": True,
            "mutated": False,
            "apply": False,
            "question": self.question,
            "focus": self.focus,
            "perspective": self.perspective,
            "musical": dict(self.musical),
            "observations": list(self.observations),
            "problems": list(self.problems),
            "suggestions": list(self.suggestions),
            "proposedPlans": proposed,
            "summary": self.summary,
        }


def _version_advice(
    snapshot: dict[str, Any], *, three: bool
) -> tuple[list[dict[str, Any]], list[dict[str, Any]], list[dict[str, Any]], str]:
    from agent.versions import balance_report, list_versions
    from agent.verify import snapshot_digest

    rows = list_versions(snapshot)
    observations: list[dict[str, Any]] = []
    problems: list[dict[str, Any]] = []
    suggestions: list[dict[str, Any]] = []
    names = [str(row.get("name") or row.get("id")) for row in rows]
    if not rows:
        observations.append(
            _item("FACT", "versions", "No named logical versions are stored for this project yet.", 1.0)
        )
        suggestions.append(
            _item(
                "SUGGESTION",
                "versions",
                "Capture the current mix (capture_project_version) before changing it. Do not invent a previous mix.",
                0.9,
            )
        )
        if three:
            observations.append(
                _item(
                    "INFERENCE",
                    "versions",
                    "This tool lists stored versions; it does not generate three parallel mixes.",
                    0.7,
                )
            )
        return observations, problems, suggestions, "No stored versions to compare."

    observations.append(_item("FACT", "versions", "Stored versions: " + ", ".join(names) + ".", 1.0))
    for row in rows:
        note = str(row.get("notes") or "").strip()
        if note:
            observations.append(_item("FACT", "versions", f"Version {row.get('name')} notes: {note}", 1.0))
    if three:
        shown = names[:3]
        observations.append(_item("FACT", "versions", "Recent versions: " + ", ".join(shown) + ".", 1.0))
        if len(rows) < 3:
            suggestions.append(
                _item(
                    "SUGGESTION",
                    "versions",
                    f"{len(rows)} stored so far. Capture more named versions after each experiment.",
                    0.6,
                )
            )
        return observations, problems, suggestions, "Stored versions: " + ", ".join(shown) + "."

    if len(rows) == 1:
        only = rows[0]
        report = balance_report(only.get("digest") or {}, snapshot_digest(snapshot), str(only.get("name")), "current")
        observations.append(_item("INFERENCE", "versions", report["text"], 0.55))
        restore = _item(
            "SUGGESTION",
            "versions",
            f"Restore {only.get('name')} with restore_project_version if that mix was better. Not applied.",
            0.6,
        )
        restore["restoreVersion"] = only.get("name")
        suggestions.append(restore)
        return observations, problems, suggestions, report["text"]

    first = rows[0]
    last = rows[-1]
    report = balance_report(
        first.get("digest") or {}, last.get("digest") or {}, str(first.get("name")), str(last.get("name"))
    )
    observations.append(_item("INFERENCE", "versions", report["text"], 0.6))
    winner = report.get("winner") or first.get("name")
    restore = _item(
        "SUGGESTION",
        "versions",
        f"Restore {winner} with restore_project_version if you want that logical mix. Not applied.",
        0.65,
    )
    restore["restoreVersion"] = winner
    suggestions.append(restore)
    return observations, problems, suggestions, report["text"]


def advise_snapshot(
    snapshot: dict[str, Any] | None,
    *,
    question: str = "Analyze this project.",
    focus: str | None = None,
    perspective: str | None = None,
) -> AdviceReport:
    snapshot = snapshot if isinstance(snapshot, dict) else {}
    inferred = infer_advisor_focus(question)
    focus = (focus or inferred["focus"]).strip().lower()
    perspective = (perspective or inferred["perspective"]).strip().lower()
    if perspective not in {"producer", "mix_engineer", "general"}:
        perspective = "general"
    musical = resolve_musical_context(snapshot).to_dict()
    observations: list[dict[str, Any]] = []
    problems: list[dict[str, Any]] = []
    suggestions: list[dict[str, Any]] = []

    if focus in {"history", "versions"}:
        observations, problems, suggestions, summary = _version_advice(snapshot, three=(focus == "versions"))
        return AdviceReport(question, focus, perspective, musical, observations, problems, suggestions, summary)

    if focus in {"key", "chords"}:
        observations.extend(_musical_items(snapshot, want_chords=(focus == "chords")))
        if musical.get("kind") == "DEFAULT":
            suggestions.append(
                _item(
                    "SUGGESTION",
                    "key",
                    "Select a MIDI item and analyze it for a measured key. Not applied; nothing was written.",
                    0.5,
                )
            )
        summary = observations[0]["text"] if observations else "No musical context."
        return AdviceReport(question, focus, perspective, musical, observations, problems, suggestions, summary)

    observations.extend(_state_facts(snapshot)[:6])
    if focus != "chorus":
        observations.extend(_musical_items(snapshot)[:1])

    ranked: list[tuple[float, dict[str, Any], dict[str, Any] | None]] = []
    ranked.extend(_arrangement_problems(snapshot))
    ranked.extend(_mix_problems(snapshot))
    if focus == "bass_verse":
        ranked = [_bass_verse_row(snapshot)]
    if focus == "chorus":
        ranked = [row for row in ranked if row[1].get("topic") == "chorus_energy"] or ranked
        verse = _find_section(snapshot, "verse")
        chorus = _find_section(snapshot, "chorus")
        if not chorus:
            ranked.insert(
                0,
                (
                    0.8,
                    _item("FACT", "chorus_energy", "There is no chorus section to evaluate.", 1.0),
                    None,
                ),
            )
        elif verse and chorus:
            observations.append(
                _item(
                    "FACT",
                    "chorus",
                    f"Chorus section {chorus.get('name') or 'Chorus'} exists alongside a verse.",
                    1.0,
                )
            )
    if perspective == "mix_engineer":
        ranked.sort(key=lambda row: (0 if row[1].get("topic") in {"mix_balance", "loud_track", "dry_mix"} else 1, -row[0]))
    elif perspective == "producer":
        ranked.sort(key=lambda row: (0 if row[1].get("topic") in {"chorus_energy", "empty", "no_sections", "no_chorus", "bass_verse"} else 1, -row[0]))
    else:
        ranked.sort(key=lambda row: -row[0])

    seen: set[str] = set()
    for _score, problem, suggestion in ranked:
        topic = str(problem.get("topic") or "")
        if topic in seen:
            continue
        seen.add(topic)
        problems.append(problem)
        if suggestion is not None:
            suggestions.append(suggestion)
        if len(problems) >= 3:
            break

    if not problems and focus != "key":
        observations.append(_item("INFERENCE", "health", "No high-confidence production problems were flagged from this snapshot.", 0.45))

    if problems:
        summary = problems[0]["text"]
    elif observations:
        summary = observations[0]["text"]
    else:
        summary = "Read-only advice; project was not changed."
    return AdviceReport(question, focus, perspective, musical, observations, problems, suggestions, summary)
