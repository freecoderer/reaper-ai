"""Compile Production IR into registered Command IR. Never emit unregistered types."""

from __future__ import annotations

from typing import Any

from agent.context import ConversationContext
from agent.schemas import Intent, ProductionPlan, UnsupportedIntent

ALLOWED_COMMAND_TYPES = {
    "set_tempo",
    "create_track",
    "create_chord_progression",
    "create_midi_part",
    "create_accompaniment",
    "transform_section",
    "apply_mix",
    "apply_sound",
    "apply_effect_automation",
    "set_track_volume",
    "undo",
    "redo",
}

DEFAULT_PROGRESSION = ["I", "V", "vi", "IV"]
DEFAULT_QUIETER_FACTOR = 0.5


class CompileError(UnsupportedIntent):
    def __init__(self, message: str) -> None:
        super().__init__(message, "COMPILE_ERROR")


INTENT_TO_TRANSFORM = {
    "IncreaseSectionEnergy": "increase_energy",
    "DecreaseSectionEnergy": "decrease_energy",
    "DuplicateWithVariation": "duplicate_with_variation",
    "AddLayer": "add_layer",
    "RemoveLayer": "remove_layer",
    "AddTransition": "add_transition",
}

INTENT_TO_SOUND = {
    "MakeDreamier": "make_dreamier",
    "MoveBackward": "move_backward",
    "IncreaseReverb": "increase_reverb",
    "IncreaseDistortion": "increase_distortion",
    "CreateTelephoneEffect": "create_telephone_effect",
    "CopyFxChain": "copy_fx_chain",
}

INTENT_TO_AUTOMATION = {
    "IncreaseReverbIntoSection": "increase_reverb",
    "RiseDelayFeedback": "rise_feedback",
    "RestrictEffectToSection": "only_in_section",
}

INTENT_TO_MIX = {
    "BalanceTracks": "balance",
    "AdjustEQ": "adjust_eq",
    "CompressTrack": "compress",
    "SetPan": "set_pan",
    "CreateSend": "create_send",
    "SetReverb": "set_reverb",
    "ReduceMasking": "reduce_masking",
    "MoveInstrumentBackward": "move_backward",
    "MoveInstrumentForward": "move_forward",
    "IncreaseClarity": "increase_clarity",
}

_ROLE_ALIASES = {
    "gtr": "guitar",
    "guitars": "guitar",
    "vox": "vocal",
    "voice": "vocal",
    "vocals": "vocal",
    "singer": "vocal",
    "drum": "drums",
    "kit": "drums",
    "bd": "kick",
    "key": "keys",
    "piano": "keys",
    "synth": "keys",
}


def _track_volume(project_state: dict[str, Any], track_id: str) -> float:
    for track in project_state.get("tracks") or []:
        if track.get("id") == track_id:
            try:
                return float(track.get("volume", 1.0))
            except (TypeError, ValueError):
                return 1.0
    return 1.0


def _role_key(value: str) -> str:
    lowered = value.strip().lower()
    return _ROLE_ALIASES.get(lowered, lowered)


def _track_name_score(track_name: str, query: str) -> int:
    name = (track_name or "").strip().lower()
    raw = (query or "").strip().lower()
    if not raw:
        return 0
    role = _role_key(raw)
    if name == raw:
        return 4
    if role in name or name.find(raw) >= 0:
        return 3 if name.startswith(raw) or name.startswith(role) else 2
    name_role = _role_key(name)
    if (role == "kick" and name_role == "drums") or (role == "drums" and name_role == "kick"):
        return 1
    return 0


def _resolve_track_id(
    target: Any,
    context: ConversationContext,
    project_state: dict[str, Any],
    required: bool,
) -> str | None:
    if target in (None, "", "last", "last_track", "it", "that", "this"):
        if context.last_track_id:
            return context.last_track_id
        if required:
            raise CompileError("No track is in conversational context to resolve 'it'.")
        return None
    if not isinstance(target, str):
        raise CompileError("target must be last_track or a track_... id.")
    if target.startswith("track_"):
        return target
    lowered = target.strip().lower()
    best_id: str | None = None
    best_score = 0
    best_len = 10_000
    for track in project_state.get("tracks") or []:
        name = str(track.get("name") or "")
        score = _track_name_score(name, lowered)
        if score > best_score or (score == best_score and score > 0 and len(name) < best_len):
            if isinstance(track.get("id"), str):
                best_score = score
                best_id = track["id"]
                best_len = len(name)
    if best_id and best_score > 0:
        return best_id
    if required:
        raise CompileError(f"Could not resolve track target {target!r}.")
    return None


def _resolve_source_ref(
    target: Any,
    context: ConversationContext,
) -> dict[str, str]:
    if target in (None, "", "last", "last_item", "it", "that", "this", "selected"):
        if context.last_item_id:
            return {"itemId": context.last_item_id}
        if context.last_track_id:
            return {"trackId": context.last_track_id}
        return {}
    if not isinstance(target, str):
        raise CompileError("CreateAccompaniment.target must be last_item, an item_... id, or a track_... id.")
    if target.startswith("item_"):
        return {"itemId": target}
    if target == "last_track":
        if not context.last_track_id:
            raise CompileError("No track is in conversational context to resolve the accompaniment source.")
        return {"trackId": context.last_track_id}
    if target.startswith("track_"):
        return {"trackId": target}
    raise CompileError(f"Could not resolve accompaniment source {target!r}.")


def _section_sort_key(section: dict[str, Any]) -> float:
    try:
        return float(section.get("startSeconds") or 0.0)
    except (TypeError, ValueError):
        return 0.0


def _resolve_section_params(
    fields: dict[str, Any],
    context: ConversationContext,
    project_state: dict[str, Any],
) -> dict[str, Any]:
    parameters: dict[str, Any] = {}
    target = fields.get("target")
    section_id = fields.get("sectionId")
    if isinstance(target, str) and target.startswith("section_"):
        section_id = target
    if section_id:
        parameters["sectionId"] = section_id
        return parameters

    section_type = fields.get("sectionType")
    occurrence = fields.get("occurrence")
    if target in (None, "", "last", "it", "that", "this", "the section") and not section_type:
        if context.last_section_id:
            parameters["sectionId"] = context.last_section_id
            return parameters
        raise CompileError("No section is in conversational context to resolve the arrangement target.")

    if not section_type:
        raise CompileError("Arrangement intent needs sectionId, sectionType, or last_section context.")

    parameters["sectionType"] = section_type
    if occurrence is not None:
        parameters["occurrence"] = int(occurrence)
        return parameters

    sections = [
        section
        for section in (project_state.get("sections") or [])
        if isinstance(section, dict) and section.get("type") == section_type and isinstance(section.get("id"), str)
    ]
    sections.sort(key=_section_sort_key)
    if not sections:
        raise CompileError(f"No {section_type} section exists in the project.")
    if target in {"first"}:
        parameters["sectionId"] = sections[0]["id"]
        return parameters
    parameters["sectionId"] = sections[-1]["id"]
    return parameters


def compile_intent(
    intent: Intent,
    context: ConversationContext,
    project_state: dict[str, Any],
) -> list[dict[str, Any]]:
    if intent.type == "SetTempo":
        return [{"type": "set_tempo", "parameters": {"bpm": float(intent.fields["bpm"])}}]
    if intent.type == "CreateTrack":
        return [{"type": "create_track", "parameters": {"name": intent.fields["name"]}}]
    if intent.type == "CreateChordProgression":
        parameters: dict[str, Any] = {
            "key": intent.fields["key"],
            "mode": intent.fields.get("mode") or "major",
            "bars": float(intent.fields["bars"]),
            "progression": intent.fields.get("progression") or list(DEFAULT_PROGRESSION),
        }
        target = intent.fields.get("target", intent.fields.get("trackId"))
        track_id = _resolve_track_id(target, context, project_state, required=False)
        if track_id:
            parameters["trackId"] = track_id
        elif intent.fields.get("trackName"):
            parameters["trackName"] = str(intent.fields["trackName"])
        return [{"type": "create_chord_progression", "parameters": parameters}]
    if intent.type == "CreateMidiPart":
        parameters: dict[str, Any] = {"role": intent.fields["role"]}
        if intent.fields.get("style"):
            parameters["style"] = str(intent.fields["style"])
        if "bars" in intent.fields:
            parameters["bars"] = float(intent.fields["bars"])
        if intent.fields.get("key"):
            parameters["key"] = str(intent.fields["key"])
        if intent.fields.get("mode"):
            parameters["mode"] = str(intent.fields["mode"])
        if intent.fields.get("progression"):
            parameters["progression"] = list(intent.fields["progression"])
        if "density" in intent.fields:
            parameters["density"] = float(intent.fields["density"])
        target = intent.fields.get("target", intent.fields.get("trackId"))
        if target:
            track_id = _resolve_track_id(target, context, project_state, required=False)
            if track_id:
                parameters["trackId"] = track_id
        elif intent.fields.get("trackName"):
            parameters["trackName"] = str(intent.fields["trackName"])
        return [{"type": "create_midi_part", "parameters": parameters}]
    if intent.type == "CreateAccompaniment":
        parameters: dict[str, Any] = {"roles": list(intent.fields["roles"])}
        if "density" in intent.fields:
            parameters["density"] = float(intent.fields["density"])
        if intent.fields.get("trackName"):
            parameters["trackName"] = str(intent.fields["trackName"])
        parameters.update(_resolve_source_ref(intent.fields.get("target"), context))
        return [{"type": "create_accompaniment", "parameters": parameters}]
    if intent.type in INTENT_TO_TRANSFORM:
        parameters = {"transform": INTENT_TO_TRANSFORM[intent.type]}
        parameters.update(_resolve_section_params(intent.fields, context, project_state))
        if "amount" in intent.fields:
            parameters["amount"] = float(intent.fields["amount"])
        if intent.type == "AddLayer" and intent.fields.get("role"):
            parameters["layerRole"] = str(intent.fields["role"])
        if intent.type == "AddTransition" and "bars" in intent.fields:
            parameters["bars"] = float(intent.fields["bars"])
        return [{"type": "transform_section", "parameters": parameters}]
    if intent.type in INTENT_TO_MIX:
        required = intent.type != "BalanceTracks"
        parameters: dict[str, Any] = {"intent": INTENT_TO_MIX[intent.type]}
        target = intent.fields.get("target")
        if intent.type == "BalanceTracks" and target in (None, ""):
            track_id = None
        else:
            track_id = _resolve_track_id(target, context, project_state, required=required)
        if track_id:
            parameters["trackId"] = track_id
        elif intent.fields.get("target"):
            parameters["target"] = str(intent.fields["target"])
        if "amount" in intent.fields:
            parameters["amount"] = float(intent.fields["amount"])
        if "pan" in intent.fields:
            parameters["pan"] = float(intent.fields["pan"])
        if "gainDb" in intent.fields:
            parameters["gainDb"] = float(intent.fields["gainDb"])
        if intent.fields.get("band"):
            parameters["band"] = str(intent.fields["band"])
        other = intent.fields.get("other")
        if other:
            other_id = _resolve_track_id(other, context, project_state, required=False)
            if other_id:
                parameters["otherTrackId"] = other_id
            else:
                parameters["other"] = str(other)
        dest = intent.fields.get("dest")
        if dest:
            dest_id = _resolve_track_id(dest, context, project_state, required=False)
            if dest_id:
                parameters["destTrackId"] = dest_id
            else:
                parameters["destName"] = str(dest)
        return [{"type": "apply_mix", "parameters": parameters}]
    if intent.type in INTENT_TO_SOUND:
        parameters: dict[str, Any] = {"intent": INTENT_TO_SOUND[intent.type]}
        target = intent.fields.get("target")
        track_id = _resolve_track_id(target, context, project_state, required=True)
        if track_id:
            parameters["trackId"] = track_id
        elif intent.fields.get("target"):
            parameters["target"] = str(intent.fields["target"])
        source = intent.fields.get("source")
        if source:
            source_id = _resolve_track_id(source, context, project_state, required=intent.type == "CopyFxChain")
            if source_id:
                parameters["sourceTrackId"] = source_id
            else:
                parameters["source"] = str(source)
        if "amount" in intent.fields:
            parameters["amount"] = float(intent.fields["amount"])
        if intent.fields.get("plugin"):
            parameters["plugin"] = str(intent.fields["plugin"])
        return [{"type": "apply_sound", "parameters": parameters}]
    if intent.type in INTENT_TO_AUTOMATION:
        parameters: dict[str, Any] = {"intent": INTENT_TO_AUTOMATION[intent.type]}
        target = intent.fields.get("target")
        track_id = _resolve_track_id(target, context, project_state, required=True)
        if track_id:
            parameters["trackId"] = track_id
        elif intent.fields.get("target"):
            parameters["target"] = str(intent.fields["target"])
        if intent.fields.get("sectionId") or intent.fields.get("sectionType"):
            parameters.update(_resolve_section_params(intent.fields, context, project_state))
        if "amount" in intent.fields:
            parameters["amount"] = float(intent.fields["amount"])
        if "bars" in intent.fields:
            parameters["bars"] = float(intent.fields["bars"])
        return [{"type": "apply_effect_automation", "parameters": parameters}]
    if intent.type == "MakeQuieter":
        target = intent.fields.get("target", intent.fields.get("trackId"))
        track_id = _resolve_track_id(target, context, project_state, required=True)
        assert track_id is not None
        factor = float(intent.fields.get("factor", DEFAULT_QUIETER_FACTOR))
        current = _track_volume(project_state, track_id)
        volume = max(0.0, min(4.0, current * factor))
        return [{"type": "set_track_volume", "parameters": {"trackId": track_id, "volume": volume}}]
    if intent.type == "Undo":
        return [{"type": "undo"}]
    if intent.type == "Redo":
        return [{"type": "redo"}]
    raise CompileError(f"Cannot compile intent type {intent.type!r}.")


def compile_plan(
    plan: ProductionPlan,
    context: ConversationContext,
    project_state: dict[str, Any],
) -> list[dict[str, Any]]:
    commands: list[dict[str, Any]] = []
    for intent in plan.intents:
        commands.extend(compile_intent(intent, context, project_state))
    for command in commands:
        command_type = command.get("type")
        if command_type not in ALLOWED_COMMAND_TYPES:
            raise CompileError(f"Refusing unregistered command type {command_type!r}.")
    return commands
