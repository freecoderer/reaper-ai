"""Phase 20: explicit Apply of an advisor ProductionPlan, then verify.

Advice stays read-only. This module mutates only after the caller asks.
Path: Production IR → Command IR → transaction → snapshot diff. Not a new C++ type.
"""

from __future__ import annotations

from typing import Any, Callable

from agent.advisor import advise_snapshot, pick_applyable_suggestion
from agent.context import ConversationContext
from agent.production import run_production_plan
from agent.schemas import ProductionPlan, UnsupportedIntent, parse_production_plan
from agent.verify import verification_report

RequestFn = Callable[[str, dict[str, Any] | None], dict[str, Any]]


def _require_snapshot(response: dict[str, Any], label: str) -> dict[str, Any]:
    if not response.get("success"):
        error = response.get("error") or {}
        raise RuntimeError(error.get("message") or f"{label} failed")
    result = response.get("result")
    return result if isinstance(result, dict) else {}


def _snapshot(request_fn: RequestFn, *, attach_analysis: bool) -> dict[str, Any]:
    return _require_snapshot(
        request_fn("get_project_snapshot", {"attachAnalysis": bool(attach_analysis)}),
        "get_project_snapshot",
    )


def resolve_advice_plan(
    snapshot: dict[str, Any],
    *,
    intents: list[Any] | None = None,
    plan_label: str | None = None,
    question: str | None = None,
    topic: str | None = None,
    index: int = 0,
    advice: dict[str, Any] | None = None,
) -> tuple[ProductionPlan, dict[str, Any] | None]:
    has_intents = isinstance(intents, list) and bool(intents)
    has_question = isinstance(question, str) and bool(question.strip())
    if has_intents and has_question:
        raise UnsupportedIntent("apply_advice: pass intents/plan or question, not both.", "INVALID_PLAN")
    if has_intents:
        raw = {
            "plan": plan_label.strip() if isinstance(plan_label, str) and plan_label.strip() else "Apply advisor suggestion.",
            "intents": intents,
        }
        return parse_production_plan(raw), advice
    if advice is None:
        if not has_question:
            raise UnsupportedIntent(
                "apply_advice requires suggestion intents from advise_project, or question to re-advise.",
                "INVALID_PLAN",
            )
        advice = advise_snapshot(snapshot, question=question.strip()).to_dict()
    try:
        suggestion = pick_applyable_suggestion(advice, topic=topic, index=index)
    except ValueError as exc:
        raise UnsupportedIntent(str(exc), "INVALID_PLAN") from exc
    plan_obj = suggestion.get("plan")
    if not isinstance(plan_obj, dict):
        raise UnsupportedIntent("Selected suggestion has no production plan.", "INVALID_PLAN")
    return parse_production_plan(plan_obj), advice


def apply_advice(
    request_fn: RequestFn,
    *,
    intents: list[Any] | None = None,
    plan_label: str | None = None,
    question: str | None = None,
    topic: str | None = None,
    index: int = 0,
    dry_run: bool = False,
    advice: dict[str, Any] | None = None,
    snapshot: dict[str, Any] | None = None,
) -> dict[str, Any]:
    before = snapshot if isinstance(snapshot, dict) else _snapshot(request_fn, attach_analysis=True)
    plan, used_advice = resolve_advice_plan(
        before,
        intents=intents,
        plan_label=plan_label,
        question=question,
        topic=topic,
        index=index,
        advice=advice,
    )
    payload = run_production_plan(plan, before, request_fn, context=ConversationContext(), dry_run=dry_run)
    if dry_run:
        payload["verification"] = verification_report(before, before, plan, applied=False)
        if used_advice is not None:
            payload["advice"] = used_advice
        return payload
    after = _snapshot(request_fn, attach_analysis=False)
    payload["verification"] = verification_report(before, after, plan, applied=True)
    if used_advice is not None:
        payload["advice"] = used_advice
    return payload
