"""Write a generated melody into the running REAPER project via existing Command IR."""

from __future__ import annotations

import os
from typing import Any, Callable

from prototype.compose import MelodyNote, generate_melody, rewrite_tail, simplify_melody
from prototype.parse import MelodyRequest, parse_melody_request
from prototype.session import append_log, load_session, notes_from_session, save_session

RequestFn = Callable[[str, dict[str, Any] | None], dict[str, Any]]
ProgressFn = Callable[[str], None]

TRACK_NAME = "Prototype Melody"
FUNKY_TRACK_NAME = "Funky Guitar Melody"
INSTRUMENT_NAMES = (
    "ReaSynth",
    "VSTi: ReaSynth (Cockos)",
    "ReaSynth (Cockos)",
    "synth/reasynth",
)


class PrototypeError(RuntimeError):
    def __init__(self, message: str, *, layer: str = "prototype", payload: Any = None) -> None:
        super().__init__(message)
        self.layer = layer
        self.payload = payload


def _progress(cb: ProgressFn | None, message: str) -> None:
    append_log(message)
    if os.environ.get("REAPER_AI_PROTOTYPE_DEBUG"):
        append_log("debug " + message)
    if cb:
        cb(message)


def _require(request_fn: RequestFn, command_type: str, parameters: dict[str, Any] | None = None) -> dict[str, Any]:
    response = request_fn(command_type, parameters)
    if not response.get("success"):
        error = response.get("error") or {}
        raise PrototypeError(
            error.get("message") or f"{command_type} failed",
            layer=f"reaper:{command_type}",
            payload=response,
        )
    result = response.get("result")
    return result if isinstance(result, dict) else {}


def _find_track(snapshot: dict[str, Any], track_id: str | None = None, name: str | None = None) -> dict[str, Any] | None:
    for track in snapshot.get("tracks") or []:
        if not isinstance(track, dict):
            continue
        if track_id and track.get("id") == track_id:
            return track
        if name and str(track.get("name") or "") == name:
            return track
    return None


def _midi_item(track: dict[str, Any] | None) -> dict[str, Any] | None:
    if not track:
        return None
    for item in track.get("items") or []:
        if isinstance(item, dict) and str(item.get("type") or "").lower() == "midi":
            return item
    for item in track.get("items") or []:
        if isinstance(item, dict) and item.get("id"):
            return item
    return None


def _clear_notes(request_fn: RequestFn, item_id: str) -> int:
    listed = _require(request_fn, "get_midi_notes", {"itemId": item_id})
    notes = listed.get("notes") or []
    deleted = 0
    for row in list(notes):
        if not isinstance(row, dict):
            continue
        note_id = row.get("noteId") or row.get("id")
        if not note_id:
            continue
        _require(request_fn, "delete_midi_note", {"itemId": item_id, "noteId": note_id})
        deleted += 1
    return deleted


def _write_notes(request_fn: RequestFn, item_id: str, notes: list[MelodyNote], progress: ProgressFn | None) -> None:
    _progress(progress, f"Writing {len(notes)} MIDI notes...")
    for note in notes:
        _require(
            request_fn,
            "insert_midi_note",
            {
                "itemId": item_id,
                "pitch": note.pitch,
                "velocity": note.velocity,
                "channel": 0,
                "start": note.musical_start(),
                "lengthQn": note.length_qn,
            },
        )


def _fx_looks_like_synth(fx: dict[str, Any]) -> bool:
    blob = " ".join(
        str(fx.get(key) or "")
        for key in ("name", "ident", "shortName")
    ).lower()
    return "reasynth" in blob or "synth" in blob


def _assign_instrument(request_fn: RequestFn, track_id: str, track: dict[str, Any] | None, progress: ProgressFn | None) -> dict[str, Any]:
    for fx in track.get("fx") or [] if track else []:
        if isinstance(fx, dict) and _fx_looks_like_synth(fx):
            _progress(progress, f"Instrument already on track: {fx.get('name') or 'synth'}.")
            return {"name": fx.get("name") or "synth", "fxId": fx.get("id"), "reused": True}

    plugins = request_fn("get_installed_plugins", {"query": "ReaSynth", "limit": 32})
    plugin_id = None
    plugin_name = None
    if plugins.get("success"):
        rows = (plugins.get("result") or {}).get("plugins") or []
        for row in rows:
            if not isinstance(row, dict):
                continue
            blob = f"{row.get('name') or ''} {row.get('ident') or ''}".lower()
            if "reasynth" in blob:
                plugin_id = row.get("pluginId")
                plugin_name = row.get("name")
                break

    last_error = None
    attempts: list[dict[str, Any]] = []
    if plugin_id:
        attempts.append({"trackId": track_id, "pluginId": plugin_id})
    if plugin_name:
        attempts.append({"trackId": track_id, "name": plugin_name})
    for name in INSTRUMENT_NAMES:
        attempts.append({"trackId": track_id, "name": name})

    inserted = None
    for params in attempts:
        response = request_fn("insert_fx", params)
        if response.get("success") and isinstance(response.get("result"), dict):
            inserted = response["result"]
            break
        last_error = response

    if not inserted:
        raise PrototypeError(
            "Could not insert ReaSynth. MIDI is in the project but there is no audible instrument.",
            layer="instrument",
            payload=last_error,
        )

    _soften_reasynth(request_fn, track_id, inserted)
    _progress(progress, f"Assigning instrument... {inserted.get('name') or 'ReaSynth'}")
    return {"name": inserted.get("name") or "ReaSynth", "fxId": inserted.get("fxId") or inserted.get("id"), "reused": False}


def _soften_reasynth(request_fn: RequestFn, track_id: str, fx: dict[str, Any]) -> None:
    fx_id = fx.get("fxId") or fx.get("id")
    if not fx_id:
        return
    listed = request_fn("get_fx_parameters", {"trackId": track_id, "fxId": fx_id})
    if not listed.get("success"):
        return
    params = (listed.get("result") or {}).get("parameters") or []
    wanted = {
        "attack": 0.18,
        "decay": 0.35,
        "sustain": 0.62,
        "release": 0.28,
        "volume": 0.72,
        "vol": 0.72,
    }
    for row in params:
        if not isinstance(row, dict):
            continue
        name = str(row.get("name") or "").lower()
        for needle, value in wanted.items():
            if needle in name:
                request_fn(
                    "set_fx_parameter",
                    {
                        "trackId": track_id,
                        "fxId": fx_id,
                        "paramIndex": row.get("index"),
                        "value": value,
                    },
                )
                break


def _ensure_track_and_item(
    request_fn: RequestFn,
    snapshot: dict[str, Any],
    bars: int,
    progress: ProgressFn | None,
    *,
    track_name: str,
) -> tuple[str, str, dict[str, Any]]:
    stored = load_session()
    track = None
    if stored and str(stored.get("trackName") or "") == track_name:
        track = _find_track(snapshot, track_id=str(stored.get("trackId") or ""))
    if track is None:
        track = _find_track(snapshot, name=track_name)
    if track is None:
        _progress(progress, f"Creating MIDI track '{track_name}'...")
        created = _require(request_fn, "create_track", {"name": track_name})
        track_id = str(created.get("trackId") or created.get("id") or "")
        if not track_id:
            raise PrototypeError("create_track did not return trackId", layer="reaper:create_track", payload=created)
        snapshot = _require(request_fn, "get_project_state")
        track = _find_track(snapshot, track_id=track_id)
    else:
        track_id = str(track.get("id") or "")
        _progress(progress, "Reusing melody track...")

    item = _midi_item(track)
    if item is None:
        created_item = _require(
            request_fn,
            "create_midi_item",
            {
                "trackId": track_id,
                "start": {"bar": 1, "beat": 1, "tick": 0},
                "lengthBars": float(bars),
            },
        )
        item_id = str(created_item.get("itemId") or created_item.get("id") or "")
        if not item_id:
            raise PrototypeError("create_midi_item did not return itemId", layer="reaper:create_midi_item", payload=created_item)
    else:
        item_id = str(item.get("id") or "")
    if not track_id or not item_id:
        raise PrototypeError("Missing track or MIDI item after setup.", layer="reaper")
    return track_id, item_id, track or {}


def _play(request_fn: RequestFn, progress: ProgressFn | None) -> dict[str, Any]:
    _require(request_fn, "stop")
    played = _require(request_fn, "play")
    _progress(progress, "Playing...")
    return played


def run_prototype(
    utterance: str,
    request_fn: RequestFn,
    *,
    progress: ProgressFn | None = None,
    play: bool = True,
) -> dict[str, Any]:
    req = parse_melody_request(utterance)
    if req is None:
        raise PrototypeError("Utterance is not a prototype melody command.", layer="parse")

    ping = request_fn("ping")
    if not ping.get("success"):
        raise PrototypeError(
            "REAPER extension is not responding on 127.0.0.1:19847.",
            layer="ipc",
            payload=ping,
        )

    if req.action == "create":
        return _create(req, request_fn, progress=progress, play=play)
    if req.action == "simplify":
        return _edit(req, request_fn, kind="simplify", progress=progress, play=play)
    return _edit(req, request_fn, kind="rewrite_tail", progress=progress, play=play)


def _create(
    req: MelodyRequest,
    request_fn: RequestFn,
    *,
    progress: ProgressFn | None,
    play: bool,
) -> dict[str, Any]:
    _progress(progress, "Interpreting musical request...")
    _progress(
        progress,
        f"Key {req.key_root} {req.mode}, {req.bars} bars"
        + (f", tempo {req.tempo_bpm:g} BPM" if req.tempo_explicit else "")
        + "...",
    )
    if req.tempo_explicit:
        _progress(progress, f"Setting tempo to {req.tempo_bpm:g} BPM...")
        _require(request_fn, "set_tempo", {"bpm": float(req.tempo_bpm)})
    _progress(progress, f"Planning {req.bars}-bar {req.style.replace('_', ' ')} phrase...")
    notes = generate_melody(key_pc=req.key_pc, bars=req.bars, density=req.density, style=req.style)
    _progress(progress, "Generating melody...")
    snapshot = _require(request_fn, "get_project_state")
    track_name = req.track_name or TRACK_NAME
    track_id, item_id, track = _ensure_track_and_item(
        request_fn, snapshot, req.bars, progress, track_name=track_name
    )
    _clear_notes(request_fn, item_id)
    _write_notes(request_fn, item_id, notes, progress)
    snapshot = _require(request_fn, "get_project_state")
    track = _find_track(snapshot, track_id=track_id) or track
    instrument = _assign_instrument(request_fn, track_id, track, progress)
    listed = _require(request_fn, "get_midi_notes", {"itemId": item_id})
    live_count = len(listed.get("notes") or [])
    if live_count < 4:
        raise PrototypeError(
            f"REAPER only has {live_count} notes after insert.",
            layer="midi",
            payload=listed,
        )
    payload = _store(req, track_id, item_id, notes, instrument, live_count, track_name=track_name)
    _progress(progress, "Ready.")
    if play:
        payload["transport"] = _play(request_fn, progress)
    return payload


def _edit(
    req: MelodyRequest,
    request_fn: RequestFn,
    *,
    kind: str,
    progress: ProgressFn | None,
    play: bool,
) -> dict[str, Any]:
    stored = load_session()
    snapshot = _require(request_fn, "get_project_state")
    track = None
    if stored:
        track = _find_track(snapshot, track_id=str(stored.get("trackId") or ""))
    if track is None:
        track = _find_track(snapshot, name=str((stored or {}).get("trackName") or TRACK_NAME))
    if track is None:
        raise PrototypeError(
            "No prototype melody in the project yet. Create one first.",
            layer="session",
        )
    track_id = str(track.get("id") or "")
    item = _midi_item(track)
    if item is None:
        raise PrototypeError("Melody track has no MIDI item.", layer="midi")
    item_id = str(item.get("id") or "")
    current = notes_from_session(stored)
    if not current:
        listed = _require(request_fn, "get_midi_notes", {"itemId": item_id})
        current = []
        for row in listed.get("notes") or []:
            if isinstance(row, dict):
                current.append(
                    MelodyNote(
                        float(row.get("startQn") if row.get("startQn") is not None else row.get("start_qn") or 0.0),
                        float(row.get("lengthQn") if row.get("lengthQn") is not None else row.get("length_qn") or 1.0),
                        int(row.get("pitch") or 60),
                        int(row.get("velocity") or 70),
                    )
                )
    bars = int((stored or {}).get("bars") or req.bars)
    key_pc = int((stored or {}).get("keyPc") or req.key_pc)
    if kind == "simplify":
        _progress(progress, "Simplifying melody: fewer notes, more repetition...")
        notes = simplify_melody(current, bars=bars)
    else:
        _progress(progress, "Keeping bars 1–2, rewriting bars 3–8...")
        notes = rewrite_tail(
            current,
            keep_bars=2,
            key_pc=key_pc,
            bars=bars,
            style=str((stored or {}).get("style") or "melancholic"),
        )
    _clear_notes(request_fn, item_id)
    _write_notes(request_fn, item_id, notes, progress)
    instrument = {
        "name": (stored or {}).get("instrument") or "ReaSynth",
        "fxId": (stored or {}).get("fxId"),
        "reused": True,
    }
    listed = _require(request_fn, "get_midi_notes", {"itemId": item_id})
    spec = MelodyRequest(
        action="create",
        tempo_bpm=float((stored or {}).get("tempoBpm") or req.tempo_bpm),
        key_root=str((stored or {}).get("keyRoot") or req.key_root),
        mode=str((stored or {}).get("mode") or req.mode),
        bars=bars,
        density="sparse" if kind == "simplify" else str((stored or {}).get("density") or "sparse"),
        mood=str((stored or {}).get("mood") or req.mood),
        style=str((stored or {}).get("style") or req.style),
        track_name=str((stored or {}).get("trackName") or TRACK_NAME),
        raw=req.raw,
    )
    payload = _store(
        spec,
        track_id,
        item_id,
        notes,
        instrument,
        len(listed.get("notes") or []),
        track_name=spec.track_name,
    )
    payload["edit"] = kind
    payload["previousNoteCount"] = len(current)
    _progress(progress, "Ready.")
    if play:
        payload["transport"] = _play(request_fn, progress)
    return payload


def _store(
    req: MelodyRequest,
    track_id: str,
    item_id: str,
    notes: list[MelodyNote],
    instrument: dict[str, Any],
    live_count: int,
    *,
    track_name: str,
) -> dict[str, Any]:
    payload = {
        "trackId": track_id,
        "itemId": item_id,
        "trackName": track_name,
        "tempoBpm": req.tempo_bpm,
        "keyRoot": req.key_root,
        "mode": req.mode,
        "keyPc": req.key_pc,
        "bars": req.bars,
        "density": req.density,
        "mood": req.mood,
        "style": req.style,
        "instrument": instrument.get("name"),
        "fxId": instrument.get("fxId"),
        "noteCount": live_count,
        "notes": [note.to_dict() for note in notes],
    }
    save_session(payload)
    return payload
