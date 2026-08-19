"""Compile Production IR into registered Command IR. Never emit unregistered types."""

from __future__ import annotations

from typing import Any

from agent.context import ConversationContext
from agent.music_context import resolve_musical_context
from agent.range import RangeError, find_authoring_section, next_section_start_bar, resolve_range
from agent.schemas import Intent, ProductionPlan, UnsupportedIntent
from agent.targets import TargetError, resolve_target

ALLOWED_COMMAND_TYPES = {
    "set_tempo",
    "create_track",
    "rename_track",
    "create_section",
    "update_section",
    "create_chord_progression",
    "create_midi_part",
    "create_accompaniment",
    "transform_section",
    "apply_mix",
    "apply_sound",
    "apply_effect_automation",
    "insert_generated_fx",
    "set_effect_macro",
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


def _track_volume(project_state: dict[str, Any], track_id: str) -> float:
    for track in project_state.get("tracks") or []:
        if track.get("id") == track_id:
            try:
                return float(track.get("volume", 1.0))
            except (TypeError, ValueError):
                return 1.0
    return 1.0


def _resolve_track_id(
    target: Any,
    context: ConversationContext,
    project_state: dict[str, Any],
    required: bool,
    pending_names: set[str] | None = None,
) -> str | None:
    if target is not None and not isinstance(target, (str, dict)):
        raise CompileError("target must be a string or a track_... id.")
    pending = {
        name.strip().lower()
        for name in (pending_names or set())
        if isinstance(name, str) and name.strip()
    }
    if isinstance(target, str) and target.strip().lower() in pending:
        return None
    query: Any = "last_track" if target in (None, "") else target
    try:
        hit = resolve_target(
            query,
            project_state,
            last_track_id=context.last_track_id,
            required=required,
        )
    except TargetError as exc:
        raise CompileError(str(exc)) from exc
    return hit.track_id if hit else None


def _span_from_resolved(resolved: dict[str, Any]) -> tuple[float | None, float | None]:
    start = resolved.get("startSeconds")
    length = resolved.get("lengthSeconds")
    try:
        start_f = float(start) if start is not None else None
        length_f = float(length) if length is not None else None
    except (TypeError, ValueError):
        return None, None
    if start_f is None:
        return None, None
    if length_f is None:
        return start_f, None
    return start_f, start_f + length_f


def _apply_musical(
    parameters: dict[str, Any],
    project_state: dict[str, Any],
    fields: dict[str, Any],
    *,
    start_seconds: float | None = None,
    end_seconds: float | None = None,
    always_progression: bool = False,
) -> None:
    musical = resolve_musical_context(
        project_state,
        key=str(fields["key"]) if fields.get("key") else None,
        mode=str(fields["mode"]) if fields.get("mode") else None,
        progression=list(fields["progression"]) if fields.get("progression") else None,
        start_seconds=start_seconds,
        end_seconds=end_seconds,
    )
    parameters["key"] = musical.key
    parameters["mode"] = musical.mode
    if fields.get("progression"):
        parameters["progression"] = list(fields["progression"])
    elif always_progression or musical.progression:
        parameters["progression"] = list(musical.progression or DEFAULT_PROGRESSION)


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


_MIDI_DEFAULT_TRACK = {
    "melody": "AI Melody",
    "bass": "AI Bass",
    "chords": "AI Chords",
    "arpeggio": "AI Arpeggio",
    "pad": "AI Pad",
    "counter_melody": "AI Counter Melody",
}


def _created_track_names(intent: Intent) -> set[str]:
    names: set[str] = set()
    if intent.type == "CreateTrack" and isinstance(intent.fields.get("name"), str):
        names.add(intent.fields["name"].strip().lower())
    elif intent.type == "CreateMidiPart":
        if isinstance(intent.fields.get("trackName"), str) and intent.fields["trackName"].strip():
            names.add(intent.fields["trackName"].strip().lower())
        else:
            role = str(intent.fields.get("role") or "melody")
            names.add(_MIDI_DEFAULT_TRACK.get(role, "AI Melody").lower())
    elif intent.type == "CreateChordProgression":
        if isinstance(intent.fields.get("trackName"), str) and intent.fields["trackName"].strip():
            names.add(intent.fields["trackName"].strip().lower())
        else:
            names.add("ai chords")
    return {name for name in names if name}


def compile_intent(
    intent: Intent,
    context: ConversationContext,
    project_state: dict[str, Any],
    pending_names: set[str] | None = None,
) -> list[dict[str, Any]]:
    pending: set[str] = set() if pending_names is None else pending_names
    if intent.type == "SetTempo":
        return [{"type": "set_tempo", "parameters": {"bpm": float(intent.fields["bpm"])}}]
    if intent.type == "CreateTrack":
        return [{"type": "create_track", "parameters": {"name": intent.fields["name"]}}]
    if intent.type == "RenameTrack":
        track_id = _resolve_track_id(intent.fields.get("target", "last_track"), context, project_state, pending_names=pending, required=True)
        return [{"type": "rename_track", "parameters": {"trackId": track_id, "name": intent.fields["name"]}}]
    if intent.type == "CreateSection":
        parameters: dict[str, Any] = {"name": intent.fields["name"]}
        if intent.fields.get("sectionType"):
            parameters["type"] = str(intent.fields["sectionType"])
        range_args = {
            key: intent.fields[key]
            for key in ("startBar", "endBar", "lengthBars", "lastBars", "useSelection")
            if key in intent.fields
        }
        if "endBar" in range_args:
            range_args.pop("lengthBars", None)
        if "lengthBars" not in range_args and "endBar" not in range_args and "lastBars" not in range_args:
            range_args["lengthBars"] = 8.0
        if "startBar" not in range_args and "lastBars" not in range_args and not range_args.get("useSelection"):
            range_args["startBar"] = next_section_start_bar(project_state)
        try:
            resolved = resolve_range(range_args, project_state, bars_are_length=True)
        except RangeError as exc:
            raise CompileError(str(exc)) from exc
        if "start" in resolved:
            parameters["start"] = resolved["start"]
        elif "startSeconds" in resolved:
            parameters["startSeconds"] = resolved["startSeconds"]
        else:
            parameters["start"] = {"bar": next_section_start_bar(project_state), "beat": 1, "tick": 0}
        if "lengthBars" in resolved:
            parameters["lengthBars"] = resolved["lengthBars"]
        elif "lengthSeconds" in resolved:
            parameters["lengthSeconds"] = resolved["lengthSeconds"]
        else:
            parameters["lengthBars"] = 8.0
        return [{"type": "create_section", "parameters": parameters}]
    if intent.type == "UpdateSection":
        section_id = intent.fields.get("sectionId")
        if not isinstance(section_id, str) or not section_id.startswith("section_"):
            try:
                section = find_authoring_section(
                    project_state,
                    section_type=str(intent.fields["sectionType"]) if intent.fields.get("sectionType") else None,
                    section_name=str(intent.fields["sectionName"]) if intent.fields.get("sectionName") else None,
                    occurrence=int(intent.fields["occurrence"]) if "occurrence" in intent.fields else None,
                )
            except RangeError as exc:
                raise CompileError(str(exc)) from exc
            section_id = str(section.get("id") or "")
        parameters = {"sectionId": section_id}
        if intent.fields.get("name"):
            parameters["name"] = str(intent.fields["name"])
        if intent.fields.get("newType"):
            parameters["type"] = str(intent.fields["newType"])
        range_args = {
            key: intent.fields[key]
            for key in ("startBar", "endBar", "lengthBars", "lastBars", "useSelection")
            if key in intent.fields
        }
        if range_args:
            try:
                resolved = resolve_range(range_args, project_state, bars_are_length=True)
            except RangeError as exc:
                raise CompileError(str(exc)) from exc
            if "start" in resolved:
                parameters["start"] = resolved["start"]
            elif "startSeconds" in resolved:
                parameters["startSeconds"] = resolved["startSeconds"]
            if "lengthBars" in resolved:
                parameters["lengthBars"] = resolved["lengthBars"]
            elif "lengthSeconds" in resolved:
                parameters["lengthSeconds"] = resolved["lengthSeconds"]
        return [{"type": "update_section", "parameters": parameters}]
    if intent.type == "CreateChordProgression":
        parameters: dict[str, Any] = {"bars": float(intent.fields["bars"])}
        target = intent.fields.get("target", intent.fields.get("trackId"))
        track_id = _resolve_track_id(target, context, project_state, pending_names=pending, required=False)
        if track_id:
            parameters["trackId"] = track_id
        elif intent.fields.get("trackName"):
            parameters["trackName"] = str(intent.fields["trackName"])
        range_args = {
            key: intent.fields[key]
            for key in (
                "startBar",
                "endBar",
                "lastBars",
                "useSelection",
                "sectionName",
                "sectionType",
                "sectionId",
                "occurrence",
            )
            if key in intent.fields
        }
        start_seconds = None
        end_seconds = None
        if range_args:
            try:
                resolved = resolve_range(range_args, project_state)
            except RangeError as exc:
                raise CompileError(str(exc)) from exc
            if "start" in resolved:
                parameters["start"] = resolved["start"]
            elif "startSeconds" in resolved:
                parameters["startSeconds"] = resolved["startSeconds"]
            if "lengthBars" in resolved:
                parameters["bars"] = float(resolved["lengthBars"])
            start_seconds, end_seconds = _span_from_resolved(resolved)
        _apply_musical(
            parameters,
            project_state,
            intent.fields,
            start_seconds=start_seconds,
            end_seconds=end_seconds,
            always_progression=True,
        )
        return [{"type": "create_chord_progression", "parameters": parameters}]
    if intent.type == "CreateMidiPart":
        parameters: dict[str, Any] = {"role": intent.fields["role"]}
        if intent.fields.get("style"):
            parameters["style"] = str(intent.fields["style"])
        if "bars" in intent.fields:
            parameters["bars"] = float(intent.fields["bars"])
        if "density" in intent.fields:
            parameters["density"] = float(intent.fields["density"])
        target = intent.fields.get("target", intent.fields.get("trackId"))
        if target:
            track_id = _resolve_track_id(target, context, project_state, pending_names=pending, required=False)
            if track_id:
                parameters["trackId"] = track_id
        elif intent.fields.get("trackName"):
            parameters["trackName"] = str(intent.fields["trackName"])
        range_args = {
            key: intent.fields[key]
            for key in (
                "startBar",
                "endBar",
                "lastBars",
                "useSelection",
                "sectionName",
                "sectionType",
                "sectionId",
                "occurrence",
            )
            if key in intent.fields
        }
        start_seconds = None
        end_seconds = None
        if range_args:
            try:
                resolved = resolve_range(range_args, project_state)
            except RangeError as exc:
                raise CompileError(str(exc)) from exc
            if "start" in resolved:
                parameters["start"] = resolved["start"]
            elif "startSeconds" in resolved:
                parameters["startSeconds"] = resolved["startSeconds"]
            if "bars" not in parameters and "lengthBars" in resolved:
                parameters["bars"] = float(resolved["lengthBars"])
            start_seconds, end_seconds = _span_from_resolved(resolved)
        _apply_musical(
            parameters,
            project_state,
            intent.fields,
            start_seconds=start_seconds,
            end_seconds=end_seconds,
        )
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
            track_id = _resolve_track_id(target, context, project_state, pending_names=pending, required=required)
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
            other_id = _resolve_track_id(other, context, project_state, pending_names=pending, required=False)
            if other_id:
                parameters["otherTrackId"] = other_id
            else:
                parameters["other"] = str(other)
        dest = intent.fields.get("dest")
        if dest:
            dest_id = _resolve_track_id(dest, context, project_state, pending_names=pending, required=False)
            if dest_id:
                parameters["destTrackId"] = dest_id
            else:
                parameters["destName"] = str(dest)
        return [{"type": "apply_mix", "parameters": parameters}]
    if intent.type in INTENT_TO_SOUND:
        parameters: dict[str, Any] = {"intent": INTENT_TO_SOUND[intent.type]}
        target = intent.fields.get("target")
        track_id = _resolve_track_id(target, context, project_state, pending_names=pending, required=True)
        if track_id:
            parameters["trackId"] = track_id
        elif intent.fields.get("target"):
            parameters["target"] = str(intent.fields["target"])
        source = intent.fields.get("source")
        if source:
            source_id = _resolve_track_id(source, context, project_state, pending_names=pending, required=intent.type == "CopyFxChain")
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
        track_id = _resolve_track_id(target, context, project_state, pending_names=pending, required=True)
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
    if intent.type == "InsertGeneratedFX":
        parameters: dict[str, Any] = {}
        if intent.fields.get("intent"):
            parameters["intent"] = str(intent.fields["intent"])
        if isinstance(intent.fields.get("graph"), dict):
            parameters["graph"] = intent.fields["graph"]
        if "intent" not in parameters and "graph" not in parameters:
            parameters["intent"] = "dark_tape_delay"
        target = intent.fields.get("target", intent.fields.get("trackId"))
        track_id = _resolve_track_id(target, context, project_state, pending_names=pending, required=True)
        if track_id:
            parameters["trackId"] = track_id
        source = intent.fields.get("source", intent.fields.get("sourceTrackId"))
        source_id = _resolve_track_id(source, context, project_state, pending_names=pending, required=False)
        if source_id:
            parameters["sourceTrackId"] = source_id
        return [{"type": "insert_generated_fx", "parameters": parameters}]
    if intent.type == "InsertReactiveFX":
        parameters: dict[str, Any] = {}
        if intent.fields.get("intent"):
            parameters["intent"] = str(intent.fields["intent"])
        if isinstance(intent.fields.get("graph"), dict):
            parameters["graph"] = intent.fields["graph"]
        if "intent" not in parameters and "graph" not in parameters:
            parameters["intent"] = "darken_on_kick"
        target = intent.fields.get("target", intent.fields.get("trackId"))
        track_id = _resolve_track_id(target, context, project_state, pending_names=pending, required=True)
        if track_id:
            parameters["trackId"] = track_id
        source = intent.fields.get("source", intent.fields.get("sourceTrackId"))
        source_id = _resolve_track_id(source, context, project_state, pending_names=pending, required=True)
        if source_id:
            parameters["sourceTrackId"] = source_id
        return [{"type": "insert_generated_fx", "parameters": parameters}]
    if intent.type == "SetEffectMacro":
        parameters = {"macro": str(intent.fields["macro"])}
        target = intent.fields.get("target", intent.fields.get("trackId"))
        track_id = _resolve_track_id(target, context, project_state, pending_names=pending, required=True)
        if track_id:
            parameters["trackId"] = track_id
        if intent.fields.get("fxId"):
            parameters["fxId"] = str(intent.fields["fxId"])
        if "value" in intent.fields:
            parameters["value"] = float(intent.fields["value"])
        elif "delta" in intent.fields:
            parameters["delta"] = float(intent.fields["delta"])
        elif "amount" in intent.fields:
            parameters["amount"] = float(intent.fields["amount"])
        return [{"type": "set_effect_macro", "parameters": parameters}]
    if intent.type == "MakeQuieter":
        target = intent.fields.get("target", intent.fields.get("trackId"))
        track_id = _resolve_track_id(target, context, project_state, pending_names=pending, required=True)
        if track_id is None:
            raise CompileError("MakeQuieter needs an existing trackId; it cannot target a track created later in the same plan.")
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
    pending: set[str] = set()
    for intent in plan.intents:
        commands.extend(compile_intent(intent, context, project_state, pending_names=pending))
        pending.update(_created_track_names(intent))
    for command in commands:
        command_type = command.get("type")
        if command_type not in ALLOWED_COMMAND_TYPES:
            raise CompileError(f"Refusing unregistered command type {command_type!r}.")
    return commands
