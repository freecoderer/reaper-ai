"""Production IR: the only LLM-facing planning artifact for Phase 7–16. Phase 14 FX commands are Command IR only."""

from __future__ import annotations

import json
import re
from dataclasses import dataclass, field
from typing import Any

ALLOWED_INTENT_TYPES = {
    "SetTempo",
    "CreateTrack",
    "RenameTrack",
    "CreateSection",
    "UpdateSection",
    "CreateChordProgression",
    "CreateMidiPart",
    "CreateAccompaniment",
    "IncreaseSectionEnergy",
    "DecreaseSectionEnergy",
    "DuplicateWithVariation",
    "AddLayer",
    "RemoveLayer",
    "AddTransition",
    "MakeQuieter",
    "BalanceTracks",
    "AdjustEQ",
    "CompressTrack",
    "SetPan",
    "CreateSend",
    "SetReverb",
    "ReduceMasking",
    "MoveInstrumentBackward",
    "MoveInstrumentForward",
    "IncreaseClarity",
    "MakeDreamier",
    "MoveBackward",
    "IncreaseReverb",
    "IncreaseDistortion",
    "CreateTelephoneEffect",
    "CopyFxChain",
    "IncreaseReverbIntoSection",
    "RiseDelayFeedback",
    "RestrictEffectToSection",
    "InsertGeneratedFX",
    "InsertReactiveFX",
    "SetEffectMacro",
    "Undo",
    "Redo",
}

_SECTION_TYPES = {"intro", "verse", "pre_chorus", "chorus", "bridge", "outro", "custom"}
_ARRANGEMENT_INTENTS = {
    "IncreaseSectionEnergy",
    "DecreaseSectionEnergy",
    "DuplicateWithVariation",
    "AddLayer",
    "RemoveLayer",
    "AddTransition",
}
_MIX_INTENTS = {
    "BalanceTracks",
    "AdjustEQ",
    "CompressTrack",
    "SetPan",
    "CreateSend",
    "SetReverb",
    "ReduceMasking",
    "MoveInstrumentBackward",
    "MoveInstrumentForward",
    "IncreaseClarity",
}
_SOUND_INTENTS = {
    "MakeDreamier",
    "MoveBackward",
    "IncreaseReverb",
    "IncreaseDistortion",
    "CreateTelephoneEffect",
    "CopyFxChain",
}
_DSP_INTENTS = {
    "InsertGeneratedFX",
    "InsertReactiveFX",
    "SetEffectMacro",
}
_FORBIDDEN_DSP_KEYS = {
    "jsfx",
    "eel",
    "cpp",
    "c++",
    "code",
    "pluginsource",
    "generatedsource",
    "shader",
}
_AUTOMATION_INTENTS = {
    "IncreaseReverbIntoSection",
    "RiseDelayFeedback",
    "RestrictEffectToSection",
}
_MIX_BANDS = {"low", "bass", "mud", "boxy", "presence", "high", "air", "treble"}

class UnsupportedIntent(ValueError):
    def __init__(self, message: str, code: str = "UNSUPPORTED_INTENT") -> None:
        super().__init__(message)
        self.code = code


def _normalize_section_type_name(value: str) -> str:
    raw = " ".join(value.strip().lower().replace("-", " ").replace("_", " ").split())
    if raw in {"pre chorus", "prechorus"}:
        return "pre_chorus"
    slug = raw.replace(" ", "_")
    if slug not in _SECTION_TYPES:
        raise UnsupportedIntent(
            f"sectionType {value!r} must be intro, verse, pre_chorus, chorus, bridge, outro, or custom.",
            "INVALID_PLAN",
        )
    return slug


def _parse_arrangement_fields(fields: dict[str, Any], intent_type: str) -> dict[str, Any]:
    parsed: dict[str, Any] = {}
    if "sectionId" in fields and fields["sectionId"] is not None:
        section_id = fields["sectionId"]
        if not isinstance(section_id, str) or not section_id.startswith("section_") or "\0" in section_id:
            raise UnsupportedIntent(f"{intent_type}.sectionId must be a section_... identifier.", "INVALID_PLAN")
        parsed["sectionId"] = section_id
    if "sectionType" in fields and fields["sectionType"] is not None:
        if not isinstance(fields["sectionType"], str) or not fields["sectionType"].strip():
            raise UnsupportedIntent(f"{intent_type}.sectionType must be a string.", "INVALID_PLAN")
        parsed["sectionType"] = _normalize_section_type_name(fields["sectionType"])
    if "occurrence" in fields and fields["occurrence"] is not None:
        occurrence = fields["occurrence"]
        if occurrence == "last":
            parsed["occurrence"] = -1
        elif isinstance(occurrence, bool) or not isinstance(occurrence, (int, float)):
            raise UnsupportedIntent(f"{intent_type}.occurrence must be -1 (last) or 1-32.", "INVALID_PLAN")
        else:
            value = int(occurrence)
            if value != occurrence or (value != -1 and not 1 <= value <= 32):
                raise UnsupportedIntent(f"{intent_type}.occurrence must be -1 (last) or 1-32.", "INVALID_PLAN")
            parsed["occurrence"] = value
    if "amount" in fields and fields["amount"] is not None:
        amount = fields["amount"]
        if not isinstance(amount, (int, float)) or isinstance(amount, bool):
            raise UnsupportedIntent(f"{intent_type}.amount must be a number.", "INVALID_PLAN")
        if not 0.01 <= float(amount) <= 1.0:
            raise UnsupportedIntent(f"{intent_type}.amount must be between 0.01 and 1.0.", "INVALID_PLAN")
        parsed["amount"] = float(amount)
    if "target" in fields and fields["target"] is not None:
        if not isinstance(fields["target"], str) or not fields["target"].strip():
            raise UnsupportedIntent(f"{intent_type}.target must be a string.", "INVALID_PLAN")
        parsed["target"] = fields["target"].strip()
    if intent_type == "AddLayer":
        role = fields.get("role", fields.get("layerRole"))
        if role is not None:
            if not isinstance(role, str) or not role.strip():
                raise UnsupportedIntent("AddLayer.role must be double or pad.", "INVALID_PLAN")
            normalized = role.strip().lower()
            if normalized in {"doubling", "octave"}:
                normalized = "double"
            if normalized in {"pads"}:
                normalized = "pad"
            if normalized not in {"double", "pad"}:
                raise UnsupportedIntent("AddLayer.role must be double or pad.", "INVALID_PLAN")
            parsed["role"] = normalized
    if intent_type == "AddTransition":
        bars = fields.get("bars")
        if bars is not None:
            if not isinstance(bars, (int, float)) or isinstance(bars, bool):
                raise UnsupportedIntent("AddTransition.bars must be a number.", "INVALID_PLAN")
            if not 0.25 <= float(bars) <= 8.0:
                raise UnsupportedIntent("AddTransition.bars must be between 0.25 and 8.0.", "INVALID_PLAN")
            parsed["bars"] = float(bars)
    return parsed


def _parse_mix_fields(fields: dict[str, Any], intent_type: str) -> dict[str, Any]:
    parsed: dict[str, Any] = {}
    if "target" in fields and fields["target"] is not None:
        if not isinstance(fields["target"], str) or not fields["target"].strip():
            raise UnsupportedIntent(f"{intent_type}.target must be a string.", "INVALID_PLAN")
        parsed["target"] = fields["target"].strip()
    if "other" in fields and fields["other"] is not None:
        if not isinstance(fields["other"], str) or not fields["other"].strip():
            raise UnsupportedIntent(f"{intent_type}.other must be a string.", "INVALID_PLAN")
        parsed["other"] = fields["other"].strip()
    if "dest" in fields and fields["dest"] is not None:
        if not isinstance(fields["dest"], str) or not fields["dest"].strip():
            raise UnsupportedIntent(f"{intent_type}.dest must be a string.", "INVALID_PLAN")
        parsed["dest"] = fields["dest"].strip()
    if "amount" in fields and fields["amount"] is not None:
        amount = fields["amount"]
        if not isinstance(amount, (int, float)) or isinstance(amount, bool):
            raise UnsupportedIntent(f"{intent_type}.amount must be a number.", "INVALID_PLAN")
        if not 0.01 <= float(amount) <= 1.0:
            raise UnsupportedIntent(f"{intent_type}.amount must be between 0.01 and 1.0.", "INVALID_PLAN")
        parsed["amount"] = float(amount)
    if "pan" in fields and fields["pan"] is not None:
        pan = fields["pan"]
        if not isinstance(pan, (int, float)) or isinstance(pan, bool):
            raise UnsupportedIntent(f"{intent_type}.pan must be a number.", "INVALID_PLAN")
        if not -1.0 <= float(pan) <= 1.0:
            raise UnsupportedIntent(f"{intent_type}.pan must be between -1.0 and 1.0.", "INVALID_PLAN")
        parsed["pan"] = float(pan)
    if "gainDb" in fields and fields["gainDb"] is not None:
        gain = fields["gainDb"]
        if not isinstance(gain, (int, float)) or isinstance(gain, bool):
            raise UnsupportedIntent(f"{intent_type}.gainDb must be a number.", "INVALID_PLAN")
        if not -24.0 <= float(gain) <= 24.0:
            raise UnsupportedIntent(f"{intent_type}.gainDb must be between -24.0 and 24.0.", "INVALID_PLAN")
        parsed["gainDb"] = float(gain)
    if "band" in fields and fields["band"] is not None:
        if not isinstance(fields["band"], str) or not fields["band"].strip():
            raise UnsupportedIntent(f"{intent_type}.band must be a string.", "INVALID_PLAN")
        band = fields["band"].strip().lower()
        if band not in _MIX_BANDS:
            raise UnsupportedIntent(f"{intent_type}.band must be low, mud, presence, or high.", "INVALID_PLAN")
        parsed["band"] = band
    if intent_type == "SetPan" and "pan" not in parsed:
        raise UnsupportedIntent("SetPan.pan is required.", "INVALID_PLAN")
    if intent_type == "CreateSend" and "dest" not in parsed:
        raise UnsupportedIntent("CreateSend.dest is required.", "INVALID_PLAN")
    return parsed


def _parse_sound_fields(fields: dict[str, Any], intent_type: str) -> dict[str, Any]:
    parsed: dict[str, Any] = {}
    if "target" in fields and fields["target"] is not None:
        if not isinstance(fields["target"], str) or not fields["target"].strip():
            raise UnsupportedIntent(f"{intent_type}.target must be a string.", "INVALID_PLAN")
        parsed["target"] = fields["target"].strip()
    if "source" in fields and fields["source"] is not None:
        if not isinstance(fields["source"], str) or not fields["source"].strip():
            raise UnsupportedIntent(f"{intent_type}.source must be a string.", "INVALID_PLAN")
        parsed["source"] = fields["source"].strip()
    if "amount" in fields and fields["amount"] is not None:
        amount = fields["amount"]
        if not isinstance(amount, (int, float)) or isinstance(amount, bool):
            raise UnsupportedIntent(f"{intent_type}.amount must be a number.", "INVALID_PLAN")
        if not 0.01 <= float(amount) <= 1.0:
            raise UnsupportedIntent(f"{intent_type}.amount must be between 0.01 and 1.0.", "INVALID_PLAN")
        parsed["amount"] = float(amount)
    if "plugin" in fields and fields["plugin"] is not None:
        if not isinstance(fields["plugin"], str) or not fields["plugin"].strip():
            raise UnsupportedIntent(f"{intent_type}.plugin must be a string.", "INVALID_PLAN")
        parsed["plugin"] = fields["plugin"].strip()
    if intent_type == "CopyFxChain":
        if "source" not in parsed:
            raise UnsupportedIntent("CopyFxChain.source is required.", "INVALID_PLAN")
        if "target" not in parsed:
            raise UnsupportedIntent("CopyFxChain.target is required.", "INVALID_PLAN")
    elif "target" not in parsed:
        raise UnsupportedIntent(f"{intent_type}.target is required.", "INVALID_PLAN")
    return parsed


def _collect_alnum_keys(value: Any, found: list[str]) -> None:
    if isinstance(value, dict):
        for key, nested in value.items():
            folded = "".join(ch for ch in str(key).lower() if ch.isalnum())
            found.append(folded)
            _collect_alnum_keys(nested, found)
    elif isinstance(value, list):
        for nested in value:
            _collect_alnum_keys(nested, found)


def _reject_executable_dsp(fields: dict[str, Any], intent_type: str) -> None:
    keys: list[str] = []
    _collect_alnum_keys(fields, keys)
    for key in keys:
        if key in _FORBIDDEN_DSP_KEYS:
            raise UnsupportedIntent(
                f"{intent_type} must not contain executable DSP source fields.",
                "INVALID_PLAN",
            )


def _parse_generated_fx_fields(fields: dict[str, Any], intent_type: str) -> dict[str, Any]:
    _reject_executable_dsp(fields, intent_type)
    parsed: dict[str, Any] = {}
    if "target" in fields and fields["target"] is not None:
        if not isinstance(fields["target"], str) or not fields["target"].strip():
            raise UnsupportedIntent(f"{intent_type}.target must be a string.", "INVALID_PLAN")
        parsed["target"] = fields["target"].strip()
    if "trackId" in fields and fields["trackId"] is not None:
        track_id = fields["trackId"]
        if not isinstance(track_id, str) or not track_id.startswith("track_") or "\0" in track_id:
            raise UnsupportedIntent(f"{intent_type}.trackId must be a track_... identifier.", "INVALID_PLAN")
        parsed["trackId"] = track_id
    if "source" in fields and fields["source"] is not None:
        if not isinstance(fields["source"], str) or not fields["source"].strip():
            raise UnsupportedIntent(f"{intent_type}.source must be a string.", "INVALID_PLAN")
        parsed["source"] = fields["source"].strip()
    if "sourceTrackId" in fields and fields["sourceTrackId"] is not None:
        source_id = fields["sourceTrackId"]
        if not isinstance(source_id, str) or not source_id.startswith("track_") or "\0" in source_id:
            raise UnsupportedIntent(f"{intent_type}.sourceTrackId must be a track_... identifier.", "INVALID_PLAN")
        parsed["sourceTrackId"] = source_id
    if intent_type == "InsertGeneratedFX":
        if "intent" in fields and fields["intent"] is not None:
            if not isinstance(fields["intent"], str) or not fields["intent"].strip():
                raise UnsupportedIntent("InsertGeneratedFX.intent must be a string.", "INVALID_PLAN")
            parsed["intent"] = fields["intent"].strip().lower().replace(" ", "_").replace("-", "_")
        if "graph" in fields and fields["graph"] is not None:
            graph = fields["graph"]
            if not isinstance(graph, dict) or "nodes" not in graph:
                raise UnsupportedIntent("InsertGeneratedFX.graph must be an effect_graph object.", "INVALID_PLAN")
            parsed["graph"] = graph
        if "intent" not in parsed and "graph" not in parsed:
            parsed["intent"] = "dark_tape_delay"
    elif intent_type == "InsertReactiveFX":
        if "intent" in fields and fields["intent"] is not None:
            if not isinstance(fields["intent"], str) or not fields["intent"].strip():
                raise UnsupportedIntent("InsertReactiveFX.intent must be a string.", "INVALID_PLAN")
            parsed["intent"] = fields["intent"].strip().lower().replace(" ", "_").replace("-", "_")
        if "graph" in fields and fields["graph"] is not None:
            graph = fields["graph"]
            if not isinstance(graph, dict) or "nodes" not in graph:
                raise UnsupportedIntent("InsertReactiveFX.graph must be an effect_graph object.", "INVALID_PLAN")
            parsed["graph"] = graph
        if "intent" not in parsed and "graph" not in parsed:
            parsed["intent"] = "darken_on_kick"
        if "source" not in parsed and "sourceTrackId" not in parsed:
            raise UnsupportedIntent("InsertReactiveFX.source is required.", "INVALID_PLAN")
        if "target" not in parsed and "trackId" not in parsed:
            raise UnsupportedIntent("InsertReactiveFX.target is required.", "INVALID_PLAN")
    else:
        macro = fields.get("macro")
        if not isinstance(macro, str) or not macro.strip() or len(macro) > 32 or "\0" in macro:
            raise UnsupportedIntent("SetEffectMacro.macro must be 1-32 characters.", "INVALID_PLAN")
        parsed["macro"] = macro.strip()
        if "fxId" in fields and fields["fxId"] is not None:
            fx_id = fields["fxId"]
            if not isinstance(fx_id, str) or not fx_id.startswith("fx_") or "\0" in fx_id:
                raise UnsupportedIntent("SetEffectMacro.fxId must be an fx_... identifier.", "INVALID_PLAN")
            parsed["fxId"] = fx_id
        setters = 0
        if "value" in fields and fields["value"] is not None:
            value = fields["value"]
            if not isinstance(value, (int, float)) or isinstance(value, bool):
                raise UnsupportedIntent("SetEffectMacro.value must be a number.", "INVALID_PLAN")
            parsed["value"] = float(value)
            setters += 1
        if "delta" in fields and fields["delta"] is not None:
            delta = fields["delta"]
            if not isinstance(delta, (int, float)) or isinstance(delta, bool) or not -1.0 <= float(delta) <= 1.0:
                raise UnsupportedIntent("SetEffectMacro.delta must be between -1 and 1.", "INVALID_PLAN")
            parsed["delta"] = float(delta)
            setters += 1
        if "amount" in fields and fields["amount"] is not None:
            amount = fields["amount"]
            if not isinstance(amount, (int, float)) or isinstance(amount, bool) or not 0.01 <= float(amount) <= 1.0:
                raise UnsupportedIntent("SetEffectMacro.amount must be between 0.01 and 1.0.", "INVALID_PLAN")
            parsed["amount"] = float(amount)
            setters += 1
        if setters > 1:
            raise UnsupportedIntent("SetEffectMacro accepts only one of value, delta, or amount.", "INVALID_PLAN")
        if setters == 0:
            parsed["amount"] = 0.15
    return parsed


def _parse_automation_fields(fields: dict[str, Any], intent_type: str) -> dict[str, Any]:
    parsed: dict[str, Any] = {}
    if "target" in fields and fields["target"] is not None:
        if not isinstance(fields["target"], str) or not fields["target"].strip():
            raise UnsupportedIntent(f"{intent_type}.target must be a string.", "INVALID_PLAN")
        parsed["target"] = fields["target"].strip()
    if "sectionId" in fields and fields["sectionId"] is not None:
        section_id = fields["sectionId"]
        if not isinstance(section_id, str) or not section_id.startswith("section_") or "\0" in section_id:
            raise UnsupportedIntent(f"{intent_type}.sectionId must be a section_... identifier.", "INVALID_PLAN")
        parsed["sectionId"] = section_id
    if "sectionType" in fields and fields["sectionType"] is not None:
        if not isinstance(fields["sectionType"], str) or not fields["sectionType"].strip():
            raise UnsupportedIntent(f"{intent_type}.sectionType must be a string.", "INVALID_PLAN")
        parsed["sectionType"] = _normalize_section_type_name(fields["sectionType"])
    if "occurrence" in fields and fields["occurrence"] is not None:
        occurrence = fields["occurrence"]
        if occurrence == "last":
            parsed["occurrence"] = -1
        elif isinstance(occurrence, bool) or not isinstance(occurrence, (int, float)):
            raise UnsupportedIntent(f"{intent_type}.occurrence must be -1 (last) or 1-32.", "INVALID_PLAN")
        else:
            value = int(occurrence)
            if value != occurrence or (value != -1 and not 1 <= value <= 32):
                raise UnsupportedIntent(f"{intent_type}.occurrence must be -1 (last) or 1-32.", "INVALID_PLAN")
            parsed["occurrence"] = value
    if "amount" in fields and fields["amount"] is not None:
        amount = fields["amount"]
        if not isinstance(amount, (int, float)) or isinstance(amount, bool):
            raise UnsupportedIntent(f"{intent_type}.amount must be a number.", "INVALID_PLAN")
        if not 0.01 <= float(amount) <= 1.0:
            raise UnsupportedIntent(f"{intent_type}.amount must be between 0.01 and 1.0.", "INVALID_PLAN")
        parsed["amount"] = float(amount)
    if "bars" in fields and fields["bars"] is not None:
        bars = fields["bars"]
        if not isinstance(bars, (int, float)) or isinstance(bars, bool):
            raise UnsupportedIntent(f"{intent_type}.bars must be a number.", "INVALID_PLAN")
        if not 0.25 <= float(bars) <= 32.0:
            raise UnsupportedIntent(f"{intent_type}.bars must be between 0.25 and 32.0.", "INVALID_PLAN")
        parsed["bars"] = float(bars)
    if "target" not in parsed:
        raise UnsupportedIntent(f"{intent_type}.target is required.", "INVALID_PLAN")
    if intent_type == "RiseDelayFeedback":
        if "sectionId" not in parsed and "sectionType" not in parsed and "bars" not in parsed:
            raise UnsupportedIntent("RiseDelayFeedback requires sectionType, sectionId, or bars.", "INVALID_PLAN")
    elif "sectionId" not in parsed and "sectionType" not in parsed:
        raise UnsupportedIntent(f"{intent_type} requires sectionId or sectionType.", "INVALID_PLAN")
    return parsed


@dataclass
class Intent:
    type: str
    fields: dict[str, Any] = field(default_factory=dict)

    def to_dict(self) -> dict[str, Any]:
        payload = {"type": self.type}
        payload.update(self.fields)
        return payload


@dataclass
class ProductionPlan:
    plan: str
    intents: list[Intent]

    def to_dict(self) -> dict[str, Any]:
        return {"plan": self.plan, "intents": [intent.to_dict() for intent in self.intents]}


def _strip_fences(raw: str) -> str:
    text = raw.strip()
    if text.startswith("```"):
        text = re.sub(r"^```(?:json)?\s*", "", text, count=1, flags=re.IGNORECASE)
        text = re.sub(r"\s*```$", "", text)
    return text.strip()


def _require_object(value: Any, label: str) -> dict[str, Any]:
    if not isinstance(value, dict):
        raise UnsupportedIntent(f"{label} must be a JSON object.", "INVALID_PLAN")
    return value


def parse_intent(raw: Any) -> Intent:
    obj = _require_object(raw, "intent")
    intent_type = obj.get("type")
    if not isinstance(intent_type, str) or not intent_type:
        raise UnsupportedIntent("intent.type is required.", "INVALID_PLAN")
    if intent_type not in ALLOWED_INTENT_TYPES:
        raise UnsupportedIntent(
            f"intent type {intent_type!r} is not allowed. "
            "The planner may only emit Production IR, never code or raw APIs.",
            "INVALID_PLAN",
        )
    fields = {key: value for key, value in obj.items() if key != "type"}
    if intent_type == "SetTempo":
        bpm = fields.get("bpm")
        if not isinstance(bpm, (int, float)) or isinstance(bpm, bool):
            raise UnsupportedIntent("SetTempo.bpm must be a number.", "INVALID_PLAN")
        if not 1.0 <= float(bpm) <= 960.0:
            raise UnsupportedIntent("SetTempo.bpm must be between 1 and 960.", "INVALID_PLAN")
        fields["bpm"] = float(bpm)
    elif intent_type == "CreateTrack":
        name = fields.get("name")
        if not isinstance(name, str) or not name.strip() or len(name) > 256 or "\0" in name:
            raise UnsupportedIntent("CreateTrack.name must be 1–256 characters.", "INVALID_PLAN")
        fields["name"] = name.strip()
    elif intent_type == "RenameTrack":
        name = fields.get("name")
        if not isinstance(name, str) or not name.strip() or len(name) > 256 or "\0" in name:
            raise UnsupportedIntent("RenameTrack.name must be 1–256 characters.", "INVALID_PLAN")
        fields["name"] = name.strip()
        if "target" in fields and fields["target"] is not None:
            if not isinstance(fields["target"], str) or not fields["target"].strip():
                raise UnsupportedIntent("RenameTrack.target must be a string.", "INVALID_PLAN")
            fields["target"] = fields["target"].strip()
    elif intent_type == "CreateSection":
        name = fields.get("name")
        if not isinstance(name, str) or not name.strip() or len(name) > 256 or "\0" in name:
            raise UnsupportedIntent("CreateSection.name must be 1–256 characters.", "INVALID_PLAN")
        fields["name"] = name.strip()
        if "sectionType" in fields and fields["sectionType"] is not None:
            if not isinstance(fields["sectionType"], str) or not fields["sectionType"].strip():
                raise UnsupportedIntent("CreateSection.sectionType must be a string.", "INVALID_PLAN")
            fields["sectionType"] = fields["sectionType"].strip().lower().replace("-", "_").replace(" ", "_")
            if fields["sectionType"] not in _SECTION_TYPES:
                raise UnsupportedIntent(
                    "CreateSection.sectionType must be intro, verse, pre_chorus, chorus, bridge, outro, or custom.",
                    "INVALID_PLAN",
                )
        if "type" in fields and fields["type"] is not None and "sectionType" not in fields:
            fields["sectionType"] = fields.pop("type")
            if not isinstance(fields["sectionType"], str) or not fields["sectionType"].strip():
                raise UnsupportedIntent("CreateSection.sectionType must be a string.", "INVALID_PLAN")
            fields["sectionType"] = fields["sectionType"].strip().lower().replace("-", "_").replace(" ", "_")
            if fields["sectionType"] not in _SECTION_TYPES:
                raise UnsupportedIntent(
                    "CreateSection.sectionType must be intro, verse, pre_chorus, chorus, bridge, outro, or custom.",
                    "INVALID_PLAN",
                )
        if "bars" in fields and "lengthBars" not in fields:
            fields["lengthBars"] = fields["bars"]
        if "lengthBars" in fields and fields["lengthBars"] is not None:
            length = fields["lengthBars"]
            if not isinstance(length, (int, float)) or isinstance(length, bool) or float(length) <= 0:
                raise UnsupportedIntent("CreateSection.lengthBars must be a positive number.", "INVALID_PLAN")
            fields["lengthBars"] = float(length)
        if "startBar" in fields and fields["startBar"] is not None:
            start = fields["startBar"]
            if not isinstance(start, (int, float)) or isinstance(start, bool) or int(start) < 1:
                raise UnsupportedIntent("CreateSection.startBar must be >= 1.", "INVALID_PLAN")
            fields["startBar"] = int(start)
        if "endBar" in fields and fields["endBar"] is not None:
            end = fields["endBar"]
            if not isinstance(end, (int, float)) or isinstance(end, bool) or int(end) < 1:
                raise UnsupportedIntent("CreateSection.endBar must be >= 1.", "INVALID_PLAN")
            fields["endBar"] = int(end)
        if "lastBars" in fields and fields["lastBars"] is not None:
            last = fields["lastBars"]
            if not isinstance(last, (int, float)) or isinstance(last, bool) or float(last) <= 0:
                raise UnsupportedIntent("CreateSection.lastBars must be a positive number.", "INVALID_PLAN")
            fields["lastBars"] = float(last)
        if "useSelection" in fields and fields["useSelection"] is not None:
            fields["useSelection"] = bool(fields["useSelection"])
    elif intent_type == "UpdateSection":
        if "name" in fields and fields["name"] is not None:
            name = fields["name"]
            if not isinstance(name, str) or not name.strip() or len(name) > 256 or "\0" in name:
                raise UnsupportedIntent("UpdateSection.name must be 1–256 characters.", "INVALID_PLAN")
            fields["name"] = name.strip()
        if "newType" in fields and fields["newType"] is not None:
            if not isinstance(fields["newType"], str) or not fields["newType"].strip():
                raise UnsupportedIntent("UpdateSection.newType must be a string.", "INVALID_PLAN")
            fields["newType"] = fields["newType"].strip().lower().replace("-", "_").replace(" ", "_")
            if fields["newType"] not in _SECTION_TYPES:
                raise UnsupportedIntent(
                    "UpdateSection.newType must be intro, verse, pre_chorus, chorus, bridge, outro, or custom.",
                    "INVALID_PLAN",
                )
        if "sectionId" in fields and fields["sectionId"] is not None:
            if not isinstance(fields["sectionId"], str) or not fields["sectionId"].startswith("section_"):
                raise UnsupportedIntent("UpdateSection.sectionId must be a section_... identifier.", "INVALID_PLAN")
        if "sectionType" in fields and fields["sectionType"] is not None:
            if not isinstance(fields["sectionType"], str) or not fields["sectionType"].strip():
                raise UnsupportedIntent("UpdateSection.sectionType must be a string.", "INVALID_PLAN")
            fields["sectionType"] = fields["sectionType"].strip().lower().replace("-", "_").replace(" ", "_")
        if "sectionName" in fields and fields["sectionName"] is not None:
            if not isinstance(fields["sectionName"], str) or not fields["sectionName"].strip():
                raise UnsupportedIntent("UpdateSection.sectionName must be a string.", "INVALID_PLAN")
            fields["sectionName"] = fields["sectionName"].strip()
        if "lengthBars" in fields and fields["lengthBars"] is not None:
            length = fields["lengthBars"]
            if not isinstance(length, (int, float)) or isinstance(length, bool) or float(length) <= 0:
                raise UnsupportedIntent("UpdateSection.lengthBars must be a positive number.", "INVALID_PLAN")
            fields["lengthBars"] = float(length)
        if "startBar" in fields and fields["startBar"] is not None:
            start = fields["startBar"]
            if not isinstance(start, (int, float)) or isinstance(start, bool) or int(start) < 1:
                raise UnsupportedIntent("UpdateSection.startBar must be >= 1.", "INVALID_PLAN")
            fields["startBar"] = int(start)
        if "endBar" in fields and fields["endBar"] is not None:
            end = fields["endBar"]
            if not isinstance(end, (int, float)) or isinstance(end, bool) or int(end) < 1:
                raise UnsupportedIntent("UpdateSection.endBar must be >= 1.", "INVALID_PLAN")
            fields["endBar"] = int(end)
        if not any(fields.get(key) for key in ("name", "newType", "lengthBars", "startBar", "endBar")):
            raise UnsupportedIntent("UpdateSection requires name, type, and/or a time range.", "INVALID_PLAN")
        if not any(fields.get(key) for key in ("sectionId", "sectionType", "sectionName")):
            raise UnsupportedIntent("UpdateSection requires sectionId, sectionType, or sectionName.", "INVALID_PLAN")
    elif intent_type == "CreateChordProgression":
        key = fields.get("key")
        if key is not None:
            if not isinstance(key, str) or not key.strip():
                raise UnsupportedIntent("CreateChordProgression.key must be a string.", "INVALID_PLAN")
            fields["key"] = key.strip()
        bars = fields.get("bars")
        if not isinstance(bars, (int, float)) or isinstance(bars, bool) or float(bars) <= 0:
            raise UnsupportedIntent("CreateChordProgression.bars must be a positive number.", "INVALID_PLAN")
        fields["bars"] = float(bars)
        if "progression" in fields:
            progression = fields["progression"]
            if not isinstance(progression, list) or not progression or not all(
                isinstance(item, str) and item.strip() for item in progression
            ):
                raise UnsupportedIntent(
                    "CreateChordProgression.progression must be a non-empty string list.",
                    "INVALID_PLAN",
                )
            fields["progression"] = [item.strip() for item in progression]
        if "mode" in fields and fields["mode"] is not None:
            if not isinstance(fields["mode"], str) or not fields["mode"].strip():
                raise UnsupportedIntent("CreateChordProgression.mode must be a string.", "INVALID_PLAN")
            fields["mode"] = fields["mode"].strip()
    elif intent_type == "CreateMidiPart":
        role = fields.get("role")
        if not isinstance(role, str) or not role.strip():
            raise UnsupportedIntent("CreateMidiPart.role is required.", "INVALID_PLAN")
        fields["role"] = role.strip().lower().replace("-", "_").replace(" ", "_")
        if fields["role"] in {"lead", "synth", "synth_melody"}:
            fields["role"] = "melody"
        if fields["role"] in {"bassline", "bass_line"}:
            fields["role"] = "bass"
        if fields["role"] in {"chord", "harmony"}:
            fields["role"] = "chords"
        if fields["role"] == "arp":
            fields["role"] = "arpeggio"
        if fields["role"] in {"countermelody", "counter"}:
            fields["role"] = "counter_melody"
        if fields["role"] not in {"melody", "bass", "chords", "arpeggio", "pad", "counter_melody"}:
            raise UnsupportedIntent(
                "CreateMidiPart.role must be melody, bass, chords, arpeggio, pad, or counter_melody.",
                "INVALID_PLAN",
            )
        if "bars" in fields and fields["bars"] is not None:
            bars = fields["bars"]
            if not isinstance(bars, (int, float)) or isinstance(bars, bool) or float(bars) <= 0:
                raise UnsupportedIntent("CreateMidiPart.bars must be a positive number.", "INVALID_PLAN")
            fields["bars"] = float(bars)
        if "style" in fields and fields["style"] is not None:
            if not isinstance(fields["style"], str) or not fields["style"].strip():
                raise UnsupportedIntent("CreateMidiPart.style must be a string.", "INVALID_PLAN")
            fields["style"] = fields["style"].strip()
        if "key" in fields and fields["key"] is not None:
            if not isinstance(fields["key"], str) or not fields["key"].strip():
                raise UnsupportedIntent("CreateMidiPart.key must be a string.", "INVALID_PLAN")
            fields["key"] = fields["key"].strip()
        if "mode" in fields and fields["mode"] is not None:
            if not isinstance(fields["mode"], str) or not fields["mode"].strip():
                raise UnsupportedIntent("CreateMidiPart.mode must be a string.", "INVALID_PLAN")
            fields["mode"] = fields["mode"].strip()
        if "progression" in fields and fields["progression"] is not None:
            progression = fields["progression"]
            if not isinstance(progression, list) or not progression or not all(
                isinstance(item, str) and item.strip() for item in progression
            ):
                raise UnsupportedIntent(
                    "CreateMidiPart.progression must be a non-empty string list.",
                    "INVALID_PLAN",
                )
            fields["progression"] = [item.strip() for item in progression]
        if "density" in fields and fields["density"] is not None:
            density = fields["density"]
            if not isinstance(density, (int, float)) or isinstance(density, bool):
                raise UnsupportedIntent("CreateMidiPart.density must be a number.", "INVALID_PLAN")
            if not 0.0 <= float(density) <= 1.0:
                raise UnsupportedIntent("CreateMidiPart.density must be between 0 and 1.", "INVALID_PLAN")
            fields["density"] = float(density)
        if "trackName" in fields and fields["trackName"] is not None:
            name = fields["trackName"]
            if not isinstance(name, str) or not name.strip() or len(name) > 256 or "\0" in name:
                raise UnsupportedIntent("CreateMidiPart.trackName must be 1–256 characters.", "INVALID_PLAN")
            fields["trackName"] = name.strip()
        if "startBar" in fields and fields["startBar"] is not None:
            start = fields["startBar"]
            if not isinstance(start, (int, float)) or isinstance(start, bool) or int(start) < 1:
                raise UnsupportedIntent("CreateMidiPart.startBar must be >= 1.", "INVALID_PLAN")
            fields["startBar"] = int(start)
        if "endBar" in fields and fields["endBar"] is not None:
            end = fields["endBar"]
            if not isinstance(end, (int, float)) or isinstance(end, bool) or int(end) < 1:
                raise UnsupportedIntent("CreateMidiPart.endBar must be >= 1.", "INVALID_PLAN")
            fields["endBar"] = int(end)
        if "lastBars" in fields and fields["lastBars"] is not None:
            last = fields["lastBars"]
            if not isinstance(last, (int, float)) or isinstance(last, bool) or float(last) <= 0:
                raise UnsupportedIntent("CreateMidiPart.lastBars must be a positive number.", "INVALID_PLAN")
            fields["lastBars"] = float(last)
        if "useSelection" in fields and fields["useSelection"] is not None:
            fields["useSelection"] = bool(fields["useSelection"])
        if "sectionName" in fields and fields["sectionName"] is not None:
            if not isinstance(fields["sectionName"], str) or not fields["sectionName"].strip():
                raise UnsupportedIntent("CreateMidiPart.sectionName must be a string.", "INVALID_PLAN")
            fields["sectionName"] = fields["sectionName"].strip()
        if "sectionType" in fields and fields["sectionType"] is not None:
            if not isinstance(fields["sectionType"], str) or not fields["sectionType"].strip():
                raise UnsupportedIntent("CreateMidiPart.sectionType must be a string.", "INVALID_PLAN")
            fields["sectionType"] = fields["sectionType"].strip().lower().replace("-", "_").replace(" ", "_")
        target = fields.get("target", fields.get("trackId"))
        if target is not None:
            if not isinstance(target, str) or not target.strip():
                raise UnsupportedIntent("CreateMidiPart.target must be a string.", "INVALID_PLAN")
            fields["target"] = target.strip()
    elif intent_type == "CreateAccompaniment":
        roles = fields.get("roles")
        if not isinstance(roles, list) or not roles or not all(isinstance(item, str) and item.strip() for item in roles):
            raise UnsupportedIntent("CreateAccompaniment.roles must be a non-empty string list.", "INVALID_PLAN")
        if len(roles) > 8:
            raise UnsupportedIntent("CreateAccompaniment.roles is limited to 8 entries.", "INVALID_PLAN")
        normalized = []
        for item in roles:
            role = item.strip().lower()
            if role in {"drum", "percussion"}:
                role = "drums"
            if role not in {"drums", "bass", "keys", "harmony", "melody"}:
                raise UnsupportedIntent(
                    f"CreateAccompaniment role {item!r} is not a known role.",
                    "INVALID_PLAN",
                )
            if role not in normalized:
                normalized.append(role)
        fields["roles"] = normalized
        if "density" in fields and fields["density"] is not None:
            density = fields["density"]
            if not isinstance(density, (int, float)) or isinstance(density, bool):
                raise UnsupportedIntent("CreateAccompaniment.density must be a number.", "INVALID_PLAN")
            if not 0.0 <= float(density) <= 1.0:
                raise UnsupportedIntent("CreateAccompaniment.density must be between 0 and 1.", "INVALID_PLAN")
            fields["density"] = float(density)
        if "trackName" in fields and fields["trackName"] is not None:
            name = fields["trackName"]
            if not isinstance(name, str) or not name.strip() or len(name) > 256 or "\0" in name:
                raise UnsupportedIntent("CreateAccompaniment.trackName must be 1–256 characters.", "INVALID_PLAN")
            fields["trackName"] = name.strip()
    elif intent_type in _ARRANGEMENT_INTENTS:
        fields = _parse_arrangement_fields(fields, intent_type)
    elif intent_type in _MIX_INTENTS:
        fields = _parse_mix_fields(fields, intent_type)
    elif intent_type in _SOUND_INTENTS:
        fields = _parse_sound_fields(fields, intent_type)
    elif intent_type in _AUTOMATION_INTENTS:
        fields = _parse_automation_fields(fields, intent_type)
    elif intent_type in _DSP_INTENTS:
        fields = _parse_generated_fx_fields(fields, intent_type)
    elif intent_type == "MakeQuieter":
        factor = fields.get("factor", 0.5)
        if not isinstance(factor, (int, float)) or isinstance(factor, bool):
            raise UnsupportedIntent("MakeQuieter.factor must be a number.", "INVALID_PLAN")
        if not 0.01 <= float(factor) < 1.0:
            raise UnsupportedIntent("MakeQuieter.factor must be in [0.01, 1.0).", "INVALID_PLAN")
        fields["factor"] = float(factor)
    elif intent_type in {"Undo", "Redo"}:
        fields = {}
    return Intent(type=intent_type, fields=fields)


def parse_production_plan(raw: str | dict[str, Any]) -> ProductionPlan:
    if isinstance(raw, dict):
        payload = raw
    elif isinstance(raw, str):
        text = _strip_fences(raw)
        try:
            payload = json.loads(text)
        except json.JSONDecodeError as exc:
            raise UnsupportedIntent(f"Planner output is not JSON: {exc}.", "INVALID_PLAN") from exc
    else:
        raise UnsupportedIntent("Planner output must be JSON.", "INVALID_PLAN")

    if isinstance(payload, list):
        payload = {"plan": "", "intents": payload}
    obj = _require_object(payload, "plan")
    if "intents" not in obj and "type" in obj:
        obj = {"plan": "", "intents": [obj]}
    intents_raw = obj.get("intents")
    if not isinstance(intents_raw, list) or not intents_raw:
        raise UnsupportedIntent("plan.intents must be a non-empty array.", "INVALID_PLAN")
    if len(intents_raw) > 8:
        raise UnsupportedIntent("plan.intents is limited to 8 entries.", "INVALID_PLAN")
    plan_text = obj.get("plan", "")
    if plan_text is None:
        plan_text = ""
    if not isinstance(plan_text, str):
        raise UnsupportedIntent("plan.plan must be a string.", "INVALID_PLAN")
    intents = [parse_intent(item) for item in intents_raw]
    return ProductionPlan(plan=plan_text, intents=intents)
