"""Phase 27: inspectable production workflow over existing engines.

Not a new C++ Command IR type. Analyze (read) → section/parts/sound/mix
(write, one undo) → snapshot verify. Users inspect the plan before Apply.
"""

from __future__ import annotations

import re
from typing import Any, Callable, Literal

from agent.compiler import compile_plan
from agent.context import ConversationContext
from agent.music_context import resolve_musical_context
from agent.production import plan_stages, run_production_plan
from agent.range import next_section_start_bar
from agent.schemas import ProductionPlan, UnsupportedIntent, parse_production_plan
from agent.targets import TargetError, parse_target, resolve_target
from agent.text import normalize_utterance
from agent.verify import verification_report

RequestFn = Callable[[str, dict[str, Any] | None], dict[str, Any]]

WORKFLOW_WORK_THIS_UP = "work_this_up"
WORKFLOW_NAMES = (WORKFLOW_WORK_THIS_UP,)

_APPLY = re.compile(
    r"^(?:please\s+)?(?:work this(?: idea)? up|produce this idea)(?:\s*[:—-].*)?$",
    re.IGNORECASE,
)
_INSPECT = re.compile(
    r"^(?:please\s+)?(?:show me (?:a )?plan (?:to|for)|how would you|plan how to)\s+"
    r"(?:work this(?: idea)? up|produce this idea)\b.*$",
    re.IGNORECASE,
)
_APPLY_KO = re.compile(
    r"^(?:이거|이 아이디어)?\s*(?:작업 올려줘|작업해줘)(?:\s*[:：].*)?$",
)
_INSPECT_KO = re.compile(r"^(?:작업 )?계획 보여줘(?:\s*[:：].*)?$")

WorkflowMode = Literal["inspect", "apply"]


def match_workflow_utterance(utterance: str) -> WorkflowMode | None:
    text = normalize_utterance(utterance)
    if not text:
        return None
    if _INSPECT.match(text) or _INSPECT_KO.match(text):
        return "inspect"
    if _APPLY.match(text) or _APPLY_KO.match(text):
        return "apply"
    return None


def _tracks(snapshot: dict[str, Any]) -> list[dict[str, Any]]:
    rows = snapshot.get("tracks") or []
    return [row for row in rows if isinstance(row, dict)]


def _sections(snapshot: dict[str, Any]) -> list[dict[str, Any]]:
    rows = snapshot.get("sections") or []
    return [row for row in rows if isinstance(row, dict)]


def _item_is_source(item: dict[str, Any]) -> bool:
    kind = str(item.get("kind") or item.get("sourceKind") or "").lower()
    if kind in {"midi", "audio"}:
        return True
    if item.get("path") or item.get("file"):
        return True
    notes = item.get("notes")
    if isinstance(notes, list) and notes:
        return True
    try:
        if int(item.get("noteCount") or 0) > 0:
            return True
    except (TypeError, ValueError):
        pass
    return False


def first_source_ref(snapshot: dict[str, Any]) -> dict[str, str]:
    analysis = snapshot.get("analysis") if isinstance(snapshot.get("analysis"), dict) else {}
    for key in ("itemId", "primaryItemId"):
        item_id = analysis.get(key)
        if isinstance(item_id, str) and item_id.startswith("item_"):
            return {"itemId": item_id}
    for key in ("trackId", "primaryTrackId"):
        track_id = analysis.get(key)
        if isinstance(track_id, str) and track_id.startswith("track_"):
            return {"trackId": track_id}
    if str(analysis.get("sourceKind") or "").lower() in {"midi", "audio"}:
        for track in _tracks(snapshot):
            track_id = track.get("id")
            for item in track.get("items") or []:
                if isinstance(item, dict) and _item_is_source(item):
                    item_id = item.get("id")
                    if isinstance(item_id, str) and item_id.startswith("item_"):
                        return {"itemId": item_id}
                    if isinstance(track_id, str) and track_id.startswith("track_"):
                        return {"trackId": track_id}
    for track in _tracks(snapshot):
        track_id = track.get("id")
        for item in track.get("items") or []:
            if not isinstance(item, dict) or not _item_is_source(item):
                continue
            item_id = item.get("id")
            if isinstance(item_id, str) and item_id.startswith("item_"):
                return {"itemId": item_id}
            if isinstance(track_id, str) and track_id.startswith("track_"):
                return {"trackId": track_id}
    return {}


def has_analyzable_source(snapshot: dict[str, Any]) -> bool:
    analysis = snapshot.get("analysis") if isinstance(snapshot.get("analysis"), dict) else {}
    if str(analysis.get("sourceKind") or "").lower() in {"midi", "audio"}:
        return True
    return bool(first_source_ref(snapshot))


def _has_verse(snapshot: dict[str, Any]) -> bool:
    for section in _sections(snapshot):
        kind = str(section.get("type") or section.get("sectionType") or "").lower().replace("-", "_")
        name = str(section.get("name") or "").lower()
        if kind == "verse" or name == "verse":
            return True
    return False


def _guitar_hit(snapshot: dict[str, Any]):
    try:
        return resolve_target(parse_target("guitar"), snapshot, required=False)
    except TargetError:
        return None


def context_from_snapshot(snapshot: dict[str, Any]) -> ConversationContext:
    context = ConversationContext()
    source = first_source_ref(snapshot)
    if source.get("itemId"):
        context.last_item_id = source["itemId"]
    guitar = _guitar_hit(snapshot)
    if guitar and guitar.track_id:
        context.last_track_id = guitar.track_id
    elif source.get("trackId"):
        context.last_track_id = source["trackId"]
    return context


def compile_work_this_up(snapshot: dict[str, Any] | None = None) -> dict[str, Any]:
    snapshot = snapshot if isinstance(snapshot, dict) else {}
    musical = resolve_musical_context(snapshot)
    guitar = _guitar_hit(snapshot)
    source = first_source_ref(snapshot)
    source_ok = has_analyzable_source(snapshot)
    verse_exists = _has_verse(snapshot)
    start_bar = next_section_start_bar(snapshot)
    end_bar = start_bar + 7

    constraints: list[dict[str, Any]] = [
        {
            "id": "musical_context",
            "kind": musical.kind,
            "text": f"Key {musical.key} {musical.mode} ({musical.kind}).",
            "key": musical.key,
            "mode": musical.mode,
        },
        {
            "id": "accompaniment_source",
            "kind": "FACT" if source_ok else "GAP",
            "text": "Drums/bass require an analyzable MIDI or audio item."
            if source_ok
            else "No analyzable source item; CreateAccompaniment cannot run.",
        },
        {
            "id": "guitar_target",
            "kind": "FACT" if guitar else "GAP",
            "text": f"Guitar target is {guitar.name} ({guitar.track_id})."
            if guitar
            else "No guitar track; dreamy/distant mix cannot run.",
        },
    ]
    gaps: list[str] = []
    if not source_ok:
        gaps.append("NO_SOURCE")
    if not guitar:
        gaps.append("TRACK_NOT_FOUND")

    steps: list[dict[str, Any]] = [
        {
            "id": "analyze",
            "stage": "analyze",
            "readOnly": True,
            "summary": "Read ProjectSnapshot and musical context. Does not mutate.",
        }
    ]
    intents: list[dict[str, Any]] = []
    if verse_exists:
        steps.append(
            {
                "id": "section",
                "stage": "section",
                "skipped": True,
                "summary": "Verse already exists; skip CreateSection.",
            }
        )
    else:
        intents.append(
            {
                "type": "CreateSection",
                "name": "Verse",
                "sectionType": "verse",
                "startBar": start_bar,
                "endBar": end_bar,
            }
        )
        steps.append(
            {
                "id": "section",
                "stage": "section",
                "intent": "CreateSection",
                "summary": f"Create an 8-bar Verse starting at bar {start_bar}.",
            }
        )

    acc: dict[str, Any] = {"type": "CreateAccompaniment", "roles": ["drums", "bass"], "target": "last_item"}
    if source.get("itemId"):
        acc["target"] = source["itemId"]
    elif source.get("trackId"):
        acc["target"] = source["trackId"]
    intents.append(acc)
    steps.append(
        {
            "id": "parts",
            "stage": "parts",
            "intent": "CreateAccompaniment",
            "summary": "Add drums and bass that fit the source item.",
        }
    )
    guitar_target = guitar.name if guitar else "guitar"
    intents.append({"type": "MakeDreamier", "target": guitar_target, "amount": 0.6})
    intents.append({"type": "MoveInstrumentBackward", "target": guitar_target, "amount": 0.6})
    steps.append(
        {
            "id": "sound",
            "stage": "sound",
            "intent": "MakeDreamier",
            "target": guitar_target,
            "summary": f"Wash {guitar_target} with on-track dreamy FX.",
        }
    )
    steps.append(
        {
            "id": "mix",
            "stage": "mix",
            "intent": "MoveInstrumentBackward",
            "target": guitar_target,
            "summary": f"Move {guitar_target} slightly back in the mix.",
        }
    )
    steps.append(
        {
            "id": "verify",
            "stage": "verify",
            "readOnly": True,
            "summary": "Compare before/after snapshot digests. One undo restores writes.",
        }
    )

    plan = parse_production_plan(
        {
            "plan": "Work this up: drums and bass that fit the source, dreamy distant guitar, then verify.",
            "intents": intents,
        }
    )
    expected = [
        "Verse section (unless one already exists)",
        "New drums and bass tracks with MIDI",
        "Guitar on-track wash FX",
        "Guitar volume/mix moved backward",
    ]
    return {
        "workflow": WORKFLOW_WORK_THIS_UP,
        "goal": "Work this idea into a verse with fitting drums/bass and a dreamy distant guitar, then verify.",
        "constraints": constraints,
        "steps": steps,
        "expectedChanges": expected,
        "risk": "Adds a verse section (if missing), drums/bass tracks, and guitar FX/volume. One undo restores writes. Analyze/verify do not mutate.",
        "verification": {
            "kinds": ["new_section", "new_midi", "track_fx", "track_mix"]
            if not verse_exists
            else ["new_midi", "track_fx", "track_mix"]
        },
        "plan": plan.to_dict(),
        "ready": not gaps,
        "gaps": gaps,
        "source": source,
        "guitarTrackId": guitar.track_id if guitar else None,
        "musicalContext": musical.to_dict(),
    }


def compile_workflow(
    snapshot: dict[str, Any] | None = None,
    *,
    workflow: str | None = None,
    intents: list[Any] | None = None,
    plan_label: str | None = None,
) -> dict[str, Any]:
    has_intents = isinstance(intents, list) and bool(intents)
    name = (workflow or "").strip().lower().replace("-", "_").replace(" ", "_")
    if has_intents and name:
        raise UnsupportedIntent("compile_workflow: pass workflow or intents, not both.", "INVALID_PLAN")
    if has_intents:
        plan = parse_production_plan(
            {
                "plan": plan_label.strip()
                if isinstance(plan_label, str) and plan_label.strip()
                else "Apply production workflow.",
                "intents": intents,
            }
        )
        return {
            "workflow": "custom",
            "goal": plan.plan,
            "constraints": [{"id": "custom", "kind": "FACT", "text": "Caller-supplied Production IR intents."}],
            "steps": plan_stages(plan),
            "expectedChanges": [intent.type for intent in plan.intents],
            "risk": "Applies the supplied intents as one undo. Inspect before Apply.",
            "verification": {"kinds": []},
            "plan": plan.to_dict(),
            "ready": True,
            "gaps": [],
        }
    if not name:
        name = WORKFLOW_WORK_THIS_UP
    if name != WORKFLOW_WORK_THIS_UP:
        raise UnsupportedIntent(
            f"Unknown production workflow {workflow!r}. Supported: {', '.join(WORKFLOW_NAMES)}.",
            "INVALID_PLAN",
        )
    return compile_work_this_up(snapshot)


def _production_plan(payload: dict[str, Any]) -> ProductionPlan:
    raw = payload.get("plan")
    if not isinstance(raw, dict):
        raise UnsupportedIntent("Workflow is missing a ProductionPlan.", "INVALID_PLAN")
    return parse_production_plan(raw)


def compile_workflow_commands(payload: dict[str, Any], snapshot: dict[str, Any]) -> list[dict[str, Any]]:
    if not payload.get("ready", True):
        return []
    plan = _production_plan(payload)
    return compile_plan(plan, context_from_snapshot(snapshot), snapshot)


def run_workflow(
    snapshot: dict[str, Any],
    request_fn: RequestFn,
    *,
    workflow: str | None = None,
    intents: list[Any] | None = None,
    plan_label: str | None = None,
    dry_run: bool = False,
) -> dict[str, Any]:
    payload = compile_workflow(
        snapshot,
        workflow=workflow,
        intents=intents,
        plan_label=plan_label,
    )
    plan = _production_plan(payload)
    context = context_from_snapshot(snapshot)
    payload["stages"] = plan_stages(plan)
    payload["applied"] = False
    payload["readOnly"] = bool(dry_run)
    payload["mutated"] = False
    if dry_run:
        payload["commands"] = compile_workflow_commands(payload, snapshot)
        payload["verification"] = verification_report(snapshot, snapshot, plan, applied=False)
        return payload
    if not payload.get("ready", True):
        payload["commands"] = []
        gaps = ", ".join(payload.get("gaps") or []) or "not ready"
        raise UnsupportedIntent(
            f"Production workflow is not ready ({gaps}). Inspect the plan; do not fake success.",
            gaps.split(",")[0].strip() if payload.get("gaps") else "INVALID_PLAN",
        )
    executed = run_production_plan(plan, snapshot, request_fn, context=context, dry_run=False)
    payload["applied"] = True
    payload["readOnly"] = False
    payload["mutated"] = True
    payload["result"] = executed.get("result")
    payload["commands"] = executed.get("commands") or []
    after = request_fn("get_project_snapshot", {"attachAnalysis": False})
    after_state = after.get("result") if isinstance(after, dict) and after.get("success") else snapshot
    if not isinstance(after_state, dict):
        after_state = snapshot
    payload["verification"] = verification_report(snapshot, after_state, plan, applied=True)
    return payload
