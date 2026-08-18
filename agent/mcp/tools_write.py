"""Action MCP tools. They send existing high-level Command IR only."""

from __future__ import annotations

from typing import Any, Callable

from agent.mcp.reaper_client import request

RequestFn = Callable[[str, dict[str, Any] | None], dict[str, Any]]

_ACCOMPANIMENT_ROLES = {"drums", "bass"}
_ACCOMPANIMENT_ALIASES = {"drum": "drums", "percussion": "drums"}
_COMPOSITION_ROLES = {
    "melody",
    "pad",
    "synth",
    "keys",
    "harmony",
    "arpeggio",
    "counter_melody",
    "countermelody",
}

_GAP_NO_GUI = (
    " Do not use REAPER computer-use, piano-roll clicking, or another musical role as a fallback."
)

WRITE_TOOLS = [
    {
        "name": "apply_project_settings",
        "description": (
            "Apply project-level settings through existing Command IR. "
            "Currently supports tempo_bpm (maps to set_tempo, one undo block). "
            "Time signature write is not implemented; if requested, the tool fails "
            "with a capability gap instead of using the REAPER GUI."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "tempo_bpm": {
                    "type": "number",
                    "minimum": 1,
                    "maximum": 960,
                    "description": "Project tempo in BPM (1–960).",
                },
            },
        },
    },
    {
        "name": "create_track",
        "description": "Create a track through existing create_track Command IR. One undo block.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "name": {"type": "string", "minLength": 1, "maxLength": 256},
            },
            "required": ["name"],
        },
    },
    {
        "name": "update_track",
        "description": (
            "Update an existing track via rename_track / set_track_volume / set_track_pan. "
            "volume is linear gain (1.0 = 0 dB, range 0–4). pan is -1 (left) to 1 (right). "
            "Multiple fields run as one execute_transaction undo. "
            "Mute/solo write is not implemented."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "trackId": {"type": "string", "description": "Stable track_... id from ProjectSnapshot."},
                "name": {"type": "string", "minLength": 1, "maxLength": 256},
                "volume": {"type": "number", "minimum": 0, "maximum": 4},
                "pan": {"type": "number", "minimum": -1, "maximum": 1},
            },
            "required": ["trackId"],
        },
    },
    {
        "name": "create_section",
        "description": (
            "Create a logical section (REAPER region) through existing create_section Command IR. "
            "Requires name plus a length (lengthBars preferred). startBar defaults to 1."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "name": {"type": "string", "minLength": 1, "maxLength": 256},
                "type": {
                    "type": "string",
                    "enum": ["intro", "verse", "pre_chorus", "chorus", "bridge", "outro", "custom"],
                },
                "startBar": {"type": "integer", "minimum": 1, "maximum": 100000},
                "lengthBars": {"type": "number", "minimum": 0.001, "maximum": 10000},
                "startSeconds": {"type": "number", "minimum": 0, "maximum": 86400},
                "lengthSeconds": {"type": "number", "minimum": 0.001, "maximum": 86400},
            },
            "required": ["name"],
        },
    },
    {
        "name": "create_chord_progression",
        "description": (
            "Write a playable chord-progression MIDI item through existing "
            "create_chord_progression Command IR. Not a melody/pad generator. "
            "If trackId is omitted a track is created. Default progression is I V vi IV."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "key": {"type": "string"},
                "mode": {"type": "string"},
                "bars": {"type": "number", "minimum": 0.001, "maximum": 10000},
                "progression": {"type": "array", "items": {"type": "string"}},
                "trackId": {"type": "string"},
                "trackName": {"type": "string"},
                "startBar": {"type": "integer", "minimum": 1, "maximum": 100000},
                "octave": {"type": "integer", "minimum": 1, "maximum": 7},
                "voicing": {"type": "string", "enum": ["close", "open"]},
                "includeBass": {"type": "boolean"},
            },
            "required": ["key", "bars"],
        },
    },
    {
        "name": "apply_mix",
        "description": "Apply a high-level mix intent through existing apply_mix Command IR.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "intent": {"type": "string"},
                "target": {"type": "string"},
                "trackId": {"type": "string"},
                "amount": {"type": "number"},
                "pan": {"type": "number"},
                "band": {"type": "string"},
                "other": {"type": "string"},
                "destName": {"type": "string"},
            },
            "required": ["intent"],
        },
    },
    {
        "name": "apply_sound",
        "description": "Apply a sound/effect intent through existing apply_sound Command IR.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "intent": {"type": "string"},
                "target": {"type": "string"},
                "trackId": {"type": "string"},
                "amount": {"type": "number"},
                "plugin": {"type": "string"},
                "source": {"type": "string"},
                "sourceTrackId": {"type": "string"},
            },
            "required": ["intent"],
        },
    },
    {
        "name": "apply_effect_automation",
        "description": "Automate an FX parameter over a section or time range.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "intent": {"type": "string"},
                "target": {"type": "string"},
                "trackId": {"type": "string"},
                "sectionType": {"type": "string"},
                "sectionId": {"type": "string"},
                "occurrence": {"type": "integer"},
                "amount": {"type": "number"},
                "bars": {"type": "number"},
            },
            "required": ["intent"],
        },
    },
    {
        "name": "apply_arrangement",
        "description": "Apply a section arrangement transform (maps to transform_section).",
        "inputSchema": {
            "type": "object",
            "properties": {
                "transform": {"type": "string"},
                "sectionType": {"type": "string"},
                "sectionId": {"type": "string"},
                "occurrence": {"type": "integer"},
                "amount": {"type": "number"},
                "layerRole": {"type": "string"},
                "bars": {"type": "number"},
            },
            "required": ["transform"],
        },
    },
    {
        "name": "create_accompaniment",
        "description": (
            "Source-conditioned accompaniment only. Generates drums and/or bass that fit "
            "an existing analyzable MIDI or audio item (selected item, or trackId/itemId). "
            "Roles: drums, bass. "
            "NOT general-purpose MIDI composition. Do not use for melody, pad, synth, "
            "harmony, arpeggio, or bass on an empty track with no source. "
            "For source-free composition use create_midi_part. "
            "If the source cannot be analyzed, report the error; do not substitute another role "
            "or click the piano roll."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "roles": {"type": "array", "items": {"type": "string"}},
                "trackId": {"type": "string"},
                "itemId": {"type": "string"},
                "density": {"type": "number"},
                "trackName": {"type": "string"},
            },
            "required": ["roles"],
        },
    },
    {
        "name": "create_midi_part",
        "description": (
            "Source-free generative MIDI composition. Writes melody, bass, chords, arpeggio, "
            "pad, or counter_melody into an existing or newly created track. Empty tracks are valid. "
            "Style is a policy preset (currently dream_pop), not a hardcoded clip. "
            "Does not require an analyzable source item. One undo block."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "role": {
                    "type": "string",
                    "description": "melody, bass, chords, arpeggio, pad, or counter_melody.",
                },
                "style": {"type": "string", "description": "Policy preset. Currently dream_pop."},
                "key": {"type": "string"},
                "mode": {"type": "string"},
                "bars": {"type": "number", "minimum": 0.001, "maximum": 10000},
                "progression": {"type": "array", "items": {"type": "string"}},
                "trackId": {"type": "string"},
                "trackName": {"type": "string"},
                "startBar": {"type": "integer", "minimum": 1, "maximum": 100000},
                "octave": {"type": "integer", "minimum": 1, "maximum": 7},
                "density": {"type": "number", "minimum": 0, "maximum": 1},
            },
            "required": ["role"],
        },
    },
    {
        "name": "undo",
        "description": "Undo the last REAPER undo block created by the production OS.",
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "redo",
        "description": "Redo the last undone production OS undo block.",
        "inputSchema": {"type": "object", "properties": {}},
    },
]


def _require(response: dict[str, Any], label: str) -> dict[str, Any]:
    if not response.get("success"):
        error = response.get("error") or {}
        raise RuntimeError(error.get("message") or f"{label} failed")
    result = response.get("result")
    return result if isinstance(result, dict) else {}


def _copy(arguments: dict[str, Any], keys: tuple[str, ...]) -> dict[str, Any]:
    parameters: dict[str, Any] = {}
    for key in keys:
        if key in arguments and arguments[key] is not None:
            parameters[key] = arguments[key]
    return parameters


def _capability_gap(message: str) -> None:
    raise RuntimeError("CAPABILITY_GAP: " + message + _GAP_NO_GUI)


def _present(arguments: dict[str, Any], key: str) -> bool:
    return key in arguments and arguments[key] is not None


def _apply_project_settings(arguments: dict[str, Any], request_fn: RequestFn) -> dict[str, Any]:
    if _present(arguments, "time_signature") or _present(arguments, "timeSignature"):
        _capability_gap(
            "time_signature write is not implemented on the current backend "
            "(inspector can read meter; there is no set_time_signature Command IR)."
        )
    tempo = arguments.get("tempo_bpm", arguments.get("bpm"))
    if tempo is None:
        raise RuntimeError("apply_project_settings requires tempo_bpm.")
    try:
        bpm = float(tempo)
    except (TypeError, ValueError) as exc:
        raise RuntimeError("tempo_bpm must be a number.") from exc
    if not 1.0 <= bpm <= 960.0:
        raise RuntimeError("tempo_bpm must be between 1 and 960.")
    return _require(request_fn("set_tempo", {"bpm": bpm}), "apply_project_settings")


def _create_track(arguments: dict[str, Any], request_fn: RequestFn) -> dict[str, Any]:
    name = arguments.get("name")
    if not isinstance(name, str) or not name.strip() or len(name) > 256 or "\0" in name:
        raise RuntimeError("create_track.name must be 1–256 characters.")
    return _require(request_fn("create_track", {"name": name.strip()}), "create_track")


def _update_track(arguments: dict[str, Any], request_fn: RequestFn) -> dict[str, Any]:
    if _present(arguments, "mute") or _present(arguments, "solo"):
        _capability_gap(
            "track mute/solo write is not implemented (inspector reports mute/solo; "
            "there is no set_track_mute / set_track_solo Command IR)."
        )
    track_id = arguments.get("trackId")
    if not isinstance(track_id, str) or not track_id.startswith("track_"):
        raise RuntimeError("update_track.trackId must be a track_... identifier from ProjectSnapshot.")
    commands: list[dict[str, Any]] = []
    if _present(arguments, "name"):
        name = arguments["name"]
        if not isinstance(name, str) or not name.strip() or len(name) > 256 or "\0" in name:
            raise RuntimeError("update_track.name must be 1–256 characters.")
        commands.append({"type": "rename_track", "parameters": {"trackId": track_id, "name": name.strip()}})
    if _present(arguments, "volume"):
        try:
            volume = float(arguments["volume"])
        except (TypeError, ValueError) as exc:
            raise RuntimeError("update_track.volume must be a number.") from exc
        if not 0.0 <= volume <= 4.0:
            raise RuntimeError("update_track.volume must be between 0 and 4 (linear gain).")
        commands.append({"type": "set_track_volume", "parameters": {"trackId": track_id, "volume": volume}})
    if _present(arguments, "pan"):
        try:
            pan = float(arguments["pan"])
        except (TypeError, ValueError) as exc:
            raise RuntimeError("update_track.pan must be a number.") from exc
        if not -1.0 <= pan <= 1.0:
            raise RuntimeError("update_track.pan must be between -1 and 1.")
        commands.append({"type": "set_track_pan", "parameters": {"trackId": track_id, "pan": pan}})
    if not commands:
        raise RuntimeError("update_track requires name, volume, and/or pan.")
    if len(commands) == 1:
        only = commands[0]
        return _require(request_fn(str(only["type"]), only["parameters"]), "update_track")
    return _require(
        request_fn(
            "execute_transaction",
            {"instruction": "Update track", "commands": commands},
        ),
        "update_track",
    )


def _create_section(arguments: dict[str, Any], request_fn: RequestFn) -> dict[str, Any]:
    name = arguments.get("name")
    if not isinstance(name, str) or not name.strip() or len(name) > 256 or "\0" in name:
        raise RuntimeError("create_section.name must be 1–256 characters.")
    parameters: dict[str, Any] = {"name": name.strip()}
    section_type = arguments.get("type")
    if isinstance(section_type, str) and section_type.strip():
        parameters["type"] = section_type.strip()
    has_start_seconds = _present(arguments, "startSeconds")
    has_start_bar = _present(arguments, "startBar")
    if has_start_seconds and has_start_bar:
        raise RuntimeError("create_section accepts startBar or startSeconds, not both.")
    if has_start_seconds:
        parameters["startSeconds"] = float(arguments["startSeconds"])
    else:
        start_bar = int(arguments["startBar"]) if has_start_bar else 1
        parameters["start"] = {"bar": start_bar, "beat": 1, "tick": 0}
    has_length_bars = _present(arguments, "lengthBars") or _present(arguments, "bars")
    has_length_seconds = _present(arguments, "lengthSeconds")
    if has_length_bars and has_length_seconds:
        raise RuntimeError("create_section accepts lengthBars or lengthSeconds, not both.")
    if has_length_bars:
        length = arguments["lengthBars"] if _present(arguments, "lengthBars") else arguments["bars"]
        parameters["lengthBars"] = float(length)
    elif has_length_seconds:
        parameters["lengthSeconds"] = float(arguments["lengthSeconds"])
    else:
        raise RuntimeError("create_section requires lengthBars (preferred) or lengthSeconds.")
    return _require(request_fn("create_section", parameters), "create_section")


def _create_chord_progression(arguments: dict[str, Any], request_fn: RequestFn) -> dict[str, Any]:
    key = arguments.get("key")
    if not isinstance(key, str) or not key.strip():
        raise RuntimeError("create_chord_progression.key is required.")
    if not _present(arguments, "bars"):
        raise RuntimeError("create_chord_progression.bars is required.")
    parameters: dict[str, Any] = {
        "key": key.strip(),
        "bars": float(arguments["bars"]),
        "progression": arguments.get("progression") or ["I", "V", "vi", "IV"],
    }
    if _present(arguments, "mode"):
        parameters["mode"] = str(arguments["mode"]).strip()
    if _present(arguments, "trackId"):
        parameters["trackId"] = str(arguments["trackId"])
    if _present(arguments, "trackName"):
        parameters["trackName"] = str(arguments["trackName"]).strip()
    if _present(arguments, "octave"):
        parameters["octave"] = int(arguments["octave"])
    if _present(arguments, "voicing"):
        parameters["voicing"] = str(arguments["voicing"]).strip()
    if _present(arguments, "includeBass"):
        parameters["includeBass"] = bool(arguments["includeBass"])
    if _present(arguments, "startBar"):
        parameters["start"] = {"bar": int(arguments["startBar"]), "beat": 1, "tick": 0}
    if not isinstance(parameters["progression"], list) or not parameters["progression"]:
        raise RuntimeError("create_chord_progression.progression must be a non-empty string list.")
    return _require(request_fn("create_chord_progression", parameters), "create_chord_progression")


def _create_accompaniment(arguments: dict[str, Any], request_fn: RequestFn) -> dict[str, Any]:
    roles = arguments.get("roles")
    if not isinstance(roles, list) or not roles:
        raise RuntimeError("create_accompaniment.roles must be a non-empty list (drums and/or bass).")
    normalized: list[str] = []
    for raw in roles:
        if not isinstance(raw, str) or not raw.strip():
            raise RuntimeError("create_accompaniment.roles must contain role names.")
        role = raw.strip().lower()
        role = _ACCOMPANIMENT_ALIASES.get(role, role)
        if role in _COMPOSITION_ROLES or role not in _ACCOMPANIMENT_ROLES:
            _capability_gap(
                "create_accompaniment is source-conditioned accompaniment for drums and bass only. "
                "It requires an analyzable MIDI/audio source and is not general MIDI composition. "
                f"Role {raw!r} is not supported. Use create_midi_part for source-free melody/bass/"
                "chords/pad/arpeggio/counter_melody."
            )
        if role not in normalized:
            normalized.append(role)
    parameters = _copy(arguments, ("trackId", "itemId", "density", "trackName"))
    parameters["roles"] = normalized
    return _require(request_fn("create_accompaniment", parameters), "create_accompaniment")


def _create_midi_part(arguments: dict[str, Any], request_fn: RequestFn) -> dict[str, Any]:
    role = arguments.get("role")
    if not isinstance(role, str) or not role.strip():
        raise RuntimeError("create_midi_part.role is required.")
    parameters: dict[str, Any] = {"role": role.strip()}
    if _present(arguments, "style"):
        parameters["style"] = arguments["style"]
    if _present(arguments, "key"):
        parameters["key"] = arguments["key"]
    if _present(arguments, "mode"):
        parameters["mode"] = arguments["mode"]
    if _present(arguments, "bars"):
        parameters["bars"] = float(arguments["bars"])
    if _present(arguments, "progression"):
        progression = arguments["progression"]
        if not isinstance(progression, list) or not progression or not all(isinstance(item, str) for item in progression):
            raise RuntimeError("create_midi_part.progression must be a non-empty string list.")
        parameters["progression"] = progression
    if _present(arguments, "trackId"):
        parameters["trackId"] = arguments["trackId"]
    if _present(arguments, "trackName"):
        parameters["trackName"] = arguments["trackName"]
    if _present(arguments, "octave"):
        parameters["octave"] = int(arguments["octave"])
    if _present(arguments, "density"):
        parameters["density"] = float(arguments["density"])
    if _present(arguments, "startBar"):
        parameters["start"] = {"bar": int(arguments["startBar"]), "beat": 1, "tick": 0}
    return _require(request_fn("create_midi_part", parameters), "create_midi_part")


def call_write(name: str, arguments: dict[str, Any] | None, request_fn: RequestFn = request) -> dict[str, Any]:
    arguments = arguments or {}
    if name == "apply_project_settings":
        return _apply_project_settings(arguments, request_fn)
    if name == "create_track":
        return _create_track(arguments, request_fn)
    if name == "update_track":
        return _update_track(arguments, request_fn)
    if name == "create_section":
        return _create_section(arguments, request_fn)
    if name == "create_chord_progression":
        return _create_chord_progression(arguments, request_fn)
    if name == "apply_mix":
        return _require(
            request_fn(
                "apply_mix",
                _copy(arguments, ("intent", "target", "trackId", "amount", "pan", "band", "other", "destName")),
            ),
            name,
        )
    if name == "apply_sound":
        return _require(
            request_fn(
                "apply_sound",
                _copy(
                    arguments,
                    ("intent", "target", "trackId", "amount", "plugin", "source", "sourceTrackId"),
                ),
            ),
            name,
        )
    if name == "apply_effect_automation":
        return _require(
            request_fn(
                "apply_effect_automation",
                _copy(
                    arguments,
                    (
                        "intent",
                        "target",
                        "trackId",
                        "sectionType",
                        "sectionId",
                        "occurrence",
                        "amount",
                        "bars",
                    ),
                ),
            ),
            name,
        )
    if name == "apply_arrangement":
        return _require(
            request_fn(
                "transform_section",
                _copy(
                    arguments,
                    ("transform", "sectionType", "sectionId", "occurrence", "amount", "layerRole", "bars"),
                ),
            ),
            name,
        )
    if name == "create_accompaniment":
        return _create_accompaniment(arguments, request_fn)
    if name == "create_midi_part":
        return _create_midi_part(arguments, request_fn)
    if name == "undo":
        return _require(request_fn("undo", None), name)
    if name == "redo":
        return _require(request_fn("redo", None), name)
    raise RuntimeError(f"Unknown write tool: {name}")
