"""CB-04: compile a ProductionPlan and apply it as existing Command IR.

Not a second REAPER stack. Nested commands stay registered types. One user
write is one execute_transaction undo (unless a single command, or dryRun).
"""

from __future__ import annotations

from typing import Any, Callable

from agent.compiler import ALLOWED_COMMAND_TYPES, compile_plan
from agent.context import ConversationContext
from agent.schemas import ProductionPlan, UnsupportedIntent

RequestFn = Callable[[str, dict[str, Any] | None], dict[str, Any]]

STAGE_FOR_INTENT = {
    "SetTempo": "settings",
    "CreateTrack": "settings",
    "RenameTrack": "settings",
    "CreateSection": "section",
    "UpdateSection": "section",
    "CreateMidiPart": "parts",
    "CreateChordProgression": "parts",
    "CreateAccompaniment": "parts",
    "MakeQuieter": "mix",
    "MakeDreamier": "sound",
    "MoveBackward": "sound",
    "IncreaseReverb": "sound",
    "IncreaseDistortion": "sound",
    "CreateTelephoneEffect": "sound",
    "CopyFxChain": "sound",
    "InsertGeneratedFX": "sound",
    "InsertReactiveFX": "sound",
    "SetEffectMacro": "sound",
    "MoveInstrumentBackward": "mix",
    "MoveInstrumentForward": "mix",
    "IncreaseClarity": "mix",
    "ReduceMasking": "mix",
    "SetPan": "mix",
    "SetReverb": "mix",
    "CompressTrack": "mix",
    "AdjustEQ": "mix",
    "BalanceTracks": "mix",
    "CreateSend": "mix",
    "IncreaseSectionEnergy": "arrangement",
    "DecreaseSectionEnergy": "arrangement",
    "DuplicateWithVariation": "arrangement",
    "AddLayer": "arrangement",
    "RemoveLayer": "arrangement",
    "AddTransition": "arrangement",
    "IncreaseReverbIntoSection": "automation",
    "RiseDelayFeedback": "automation",
    "RestrictEffectToSection": "automation",
    "Undo": "history",
    "Redo": "history",
}


def plan_stages(plan: ProductionPlan) -> list[dict[str, Any]]:
    stages: list[dict[str, Any]] = []
    for index, intent in enumerate(plan.intents):
        row: dict[str, Any] = {
            "index": index,
            "stage": STAGE_FOR_INTENT.get(intent.type, "other"),
            "intent": intent.type,
        }
        if intent.fields.get("role"):
            row["role"] = intent.fields["role"]
        if intent.fields.get("name"):
            row["name"] = intent.fields["name"]
        if intent.fields.get("trackName"):
            row["trackName"] = intent.fields["trackName"]
        if intent.fields.get("target"):
            row["target"] = intent.fields["target"]
        stages.append(row)
    return stages


def _require(response: dict[str, Any], label: str) -> dict[str, Any]:
    if not response.get("success"):
        error = response.get("error") or {}
        raise RuntimeError(error.get("message") or f"{label} failed")
    result = response.get("result")
    return result if isinstance(result, dict) else {}


def apply_commands(
    commands: list[dict[str, Any]],
    request_fn: RequestFn,
    instruction: str,
) -> dict[str, Any]:
    if not commands:
        raise UnsupportedIntent("Production plan compiled to no commands.", "INVALID_PLAN")
    types = [str(command.get("type") or "") for command in commands]
    if any(item not in ALLOWED_COMMAND_TYPES for item in types):
        bad = [item for item in types if item not in ALLOWED_COMMAND_TYPES]
        raise UnsupportedIntent(f"Refusing unregistered command type {bad[0]!r}.", "COMPILE_ERROR")
    if "undo" in types or "redo" in types:
        if len(commands) != 1:
            raise UnsupportedIntent("undo/redo cannot be mixed with other commands.", "INVALID_PLAN")
        return _require(request_fn(types[0], None), types[0])
    if len(commands) == 1:
        only = commands[0]
        return _require(request_fn(str(only["type"]), only.get("parameters")), str(only["type"]))
    if len(commands) > 32:
        raise UnsupportedIntent("Production plan exceeds execute_transaction's 32-command cap.", "INVALID_PLAN")
    nested: list[dict[str, Any]] = []
    for command in commands:
        item: dict[str, Any] = {"type": command["type"]}
        if command.get("parameters") is not None:
            item["parameters"] = command["parameters"]
        nested.append(item)
    label = (instruction or "Production plan").strip()[:512] or "Production plan"
    return _require(
        request_fn("execute_transaction", {"instruction": label, "commands": nested}),
        "execute_transaction",
    )


def run_production_plan(
    plan: ProductionPlan,
    snapshot: dict[str, Any],
    request_fn: RequestFn,
    *,
    context: ConversationContext | None = None,
    dry_run: bool = False,
) -> dict[str, Any]:
    commands = compile_plan(plan, context or ConversationContext(), snapshot)
    payload: dict[str, Any] = {
        "applied": False,
        "plan": plan.to_dict(),
        "stages": plan_stages(plan),
        "commands": commands,
    }
    if dry_run:
        return payload
    result = apply_commands(commands, request_fn, plan.plan)
    payload["applied"] = True
    payload["result"] = result
    return payload
