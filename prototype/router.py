"""Deterministic first-sound router: inspect → compose → ReaScript → verify → play."""

from __future__ import annotations

import os
import time
from typing import Any, Callable

from prototype.compose import MelodyNote, generate_melody, rewrite_tail, simplify_melody
from prototype.job import parse_result_text, write_job
from prototype.parse import MelodyRequest, parse_melody_request
from prototype.session import append_log, load_session, log_path, notes_from_session, save_session, session_path
from prototype.verify import (
    VerifyError,
    certification,
    collect_peaks,
    find_track,
    midi_item,
    notes_from_live,
    synth_on_track,
    track_audible_ready,
    verify_create,
    verify_replace_range,
)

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
SCRIPT_NAME = "write_midi.lua"


class PrototypeError(RuntimeError):
    def __init__(self, message: str, *, layer: str = "prototype", payload: Any = None) -> None:
        super().__init__(message)
        self.layer = layer
        self.payload = payload


def _progress(cb: ProgressFn | None, message: str) -> None:
    append_log(message)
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


def format_debug(trace: dict[str, Any], success: bool) -> str:
    lines = [
        "[Hermes]",
        f"intent = {trace.get('intent')}",
        "",
        "[Router]",
        f"context = {trace.get('context')}",
        f"generation = {trace.get('generation')}",
        f"mutation = {trace.get('mutation')}",
        f"instrument = {trace.get('instrumentBackend')}",
        f"verification = {trace.get('verification')}",
        f"transport = {trace.get('transport')}",
        "",
        "[MusicEngine]",
    ]
    music = trace.get("music") or {}
    for key, value in music.items():
        lines.append(f"{key} = {value}")
    lines.extend(["", "[ReaScript]"])
    lua = trace.get("reascript") or {}
    if lua:
        for key, value in lua.items():
            lines.append(f"{key} = {value}")
    else:
        lines.append("skipped")
    lines.extend(["", "[C++ Verify]"])
    verify = trace.get("verify") or {}
    for key, value in verify.items():
        if key == "notes":
            continue
        lines.append(f"{key} = {value}")
    cert = trace.get("certification") or {}
    if cert:
        lines.extend(["", "[Certification]"])
        for key in (
            "midiCreated",
            "instrumentAssigned",
            "projectStateValid",
            "cppVerificationPassed",
            "playbackStarted",
            "audibleOutputConfirmed",
            "status",
        ):
            if key in cert:
                lines.append(f"{key} = {cert.get(key)}")
        peaks = cert.get("peaks") or {}
        if peaks:
            lines.append(f"peak = {peaks.get('peak')}")
    lines.append("")
    if success and (cert.get("audibleOutputConfirmed") is True):
        lines.append("SUCCESS")
    elif success:
        lines.append("STRUCTURALLY_VERIFIED")
    else:
        lines.append("FAILED")
    return "\n".join(lines)


def _live_notes(request_fn: RequestFn, item_id: str) -> list[MelodyNote]:
    listed = _require(request_fn, "get_midi_notes", {"itemId": item_id})
    return notes_from_live(listed.get("notes") or [])


def _fx_looks_like_synth(fx: dict[str, Any]) -> bool:
    blob = " ".join(str(fx.get(key) or "") for key in ("name", "ident", "shortName")).lower()
    return "reasynth" in blob or "synth" in blob


def _assign_instrument_cpp(
    request_fn: RequestFn, track_id: str, track: dict[str, Any] | None, progress: ProgressFn | None
) -> dict[str, Any]:
    for fx in track.get("fx") or [] if track else []:
        if isinstance(fx, dict) and _fx_looks_like_synth(fx):
            _progress(progress, f"Instrument already on track: {fx.get('name') or 'synth'}.")
            return {"name": fx.get("name") or "synth", "fxId": fx.get("id"), "reused": True, "backend": "cpp_insert_fx"}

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

    attempts: list[dict[str, Any]] = []
    if plugin_id:
        attempts.append({"trackId": track_id, "pluginId": plugin_id})
    if plugin_name:
        attempts.append({"trackId": track_id, "name": plugin_name})
    for name in INSTRUMENT_NAMES:
        attempts.append({"trackId": track_id, "name": name})

    inserted = None
    last_error = None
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
    _progress(progress, f"Assigning instrument... {inserted.get('name') or 'ReaSynth'}")
    return {
        "name": inserted.get("name") or "ReaSynth",
        "fxId": inserted.get("fxId") or inserted.get("id"),
        "reused": False,
        "backend": "cpp_insert_fx",
    }


def _clear_notes(request_fn: RequestFn, item_id: str) -> int:
    listed = _require(request_fn, "get_midi_notes", {"itemId": item_id})
    deleted = 0
    for row in list(listed.get("notes") or []):
        if not isinstance(row, dict):
            continue
        note_id = row.get("noteId") or row.get("id")
        if not note_id:
            continue
        _require(request_fn, "delete_midi_note", {"itemId": item_id, "noteId": note_id})
        deleted += 1
    return deleted


def _write_notes_cpp(request_fn: RequestFn, item_id: str, notes: list[MelodyNote], progress: ProgressFn | None) -> None:
    _progress(progress, f"Writing {len(notes)} MIDI notes via C++ fallback...")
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


def _ensure_track_and_item_cpp(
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
        track = find_track(snapshot, track_id=str(stored.get("trackId") or ""))
    if track is None:
        track = find_track(snapshot, name=track_name)
    if track is None:
        _progress(progress, f"Creating MIDI track '{track_name}'...")
        created = _require(request_fn, "create_track", {"name": track_name})
        track_id = str(created.get("trackId") or created.get("id") or "")
        if not track_id:
            raise PrototypeError("create_track did not return trackId", layer="reaper:create_track", payload=created)
        snapshot = _require(request_fn, "get_project_state")
        track = find_track(snapshot, track_id=track_id)
    else:
        track_id = str(track.get("id") or "")
        _progress(progress, "Reusing melody track...")
    item = midi_item(track)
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


def _mutate_lua(
    request_fn: RequestFn,
    *,
    action: str,
    track_name: str,
    bars: int,
    notes: list[MelodyNote],
    keep_bars: int,
    assign_instrument: bool,
    progress: ProgressFn | None,
) -> dict[str, Any] | None:
    job_text = write_job(
        session_path().with_name("melody_job.txt"),
        action=action,
        track_name=track_name,
        bars=bars,
        notes=notes,
        keep_bars=keep_bars,
        assign_instrument=assign_instrument,
    )
    response = request_fn("run_reascript", {"script": SCRIPT_NAME, "jobText": job_text})
    if not response.get("success"):
        error = response.get("error") or {}
        _progress(progress, f"ReaScript invoke unavailable: {error.get('message') or response}")
        return None
    result = response.get("result") if isinstance(response.get("result"), dict) else {}
    parsed = parse_result_text(str(result.get("resultText") or ""))
    if not parsed.get("ok") and not result.get("ok"):
        raise PrototypeError(
            str(parsed.get("error") or result.get("error") or "ReaScript reported failure"),
            layer="reascript",
            payload=result,
        )
    parsed["backend"] = "reascript"
    parsed["commandId"] = result.get("commandId")
    parsed["script"] = result.get("script")
    return parsed


def _mutate_cpp(
    request_fn: RequestFn,
    snapshot: dict[str, Any],
    *,
    track_name: str,
    bars: int,
    notes: list[MelodyNote],
    keep_bars: int,
    progress: ProgressFn | None,
) -> dict[str, Any]:
    track_id, item_id, track = _ensure_track_and_item_cpp(request_fn, snapshot, bars, progress, track_name=track_name)
    if keep_bars > 0:
        current = _live_notes(request_fn, item_id)
        cutoff = keep_bars * 4.0
        head = [note for note in current if note.start_qn < cutoff - 1e-6]
        tail = [note for note in notes if note.start_qn >= cutoff - 1e-6]
        _clear_notes(request_fn, item_id)
        _write_notes_cpp(request_fn, item_id, head + tail, progress)
        written = head + tail
    else:
        _clear_notes(request_fn, item_id)
        _write_notes_cpp(request_fn, item_id, notes, progress)
        written = notes
    return {
        "backend": "cpp_insert_midi_note",
        "trackId": track_id,
        "itemId": item_id,
        "track": track,
        "inserted": len(written),
        "deleted": None,
    }


def _play(request_fn: RequestFn, progress: ProgressFn | None, *, start_seconds: float = 0.0) -> dict[str, Any]:
    _require(request_fn, "stop")
    played = _require(request_fn, "play", {"startSeconds": float(start_seconds)})
    _progress(progress, "Playing from the start of the melody...")
    return played


def _require_audible() -> bool:
    flag = str(os.environ.get("REAPER_AI_REQUIRE_AUDIBLE") or "").strip().lower()
    if flag in {"1", "true", "yes"}:
        return True
    skip = str(os.environ.get("REAPER_AI_SKIP_AUDIBLE") or "").strip().lower()
    if skip in {"1", "true", "yes"}:
        return False
    return False


def _confirm_audible(
    request_fn: RequestFn,
    *,
    track_id: str,
    track_name: str,
    timeout_seconds: float = 1.25,
) -> tuple[dict[str, Any], dict[str, Any]]:
    deadline = time.time() + timeout_seconds
    best: dict[str, Any] = {"measured": False, "peak": 0.0}
    snapshot: dict[str, Any] = {}
    while time.time() < deadline:
        snapshot = _require(request_fn, "get_project_state")
        track = find_track(snapshot, track_id=track_id, name=track_name)
        peaks = collect_peaks(snapshot, track)
        if float(peaks.get("peak") or 0.0) >= float(best.get("peak") or 0.0):
            best = peaks
        if float(peaks.get("peak") or 0.0) >= 1e-4:
            return peaks, snapshot
        time.sleep(0.05)
    return best, snapshot


def _finish(
    *,
    payload: dict[str, Any],
    debug: dict[str, Any],
    snapshot: dict[str, Any],
    track: dict[str, Any] | None,
    verified: dict[str, Any],
    request_fn: RequestFn,
    progress: ProgressFn | None,
    play: bool,
    start_seconds: float = 0.0,
) -> dict[str, Any]:
    path = track_audible_ready(track, snapshot)
    track_id = str(verified.get("trackId") or (track or {}).get("id") or "")
    if track_id and float(path.get("trackVolume") or 0.0) < 0.05:
        _require(request_fn, "set_track_volume", {"trackId": track_id, "volume": 1.0})
        snapshot = _require(request_fn, "get_project_state")
        track = find_track(snapshot, track_id=track_id, name=str(payload.get("trackName") or "")) or track
        path = track_audible_ready(track, snapshot)
    debug["verify"] = {
        **{key: value for key, value in verified.items() if key != "notes"},
        **(debug.get("verify") or {}),
        **path,
    }
    playing = False
    peaks: dict[str, Any] = {"measured": False, "peak": 0.0}
    if play:
        if not path["playbackPathReady"]:
            raise VerifyError(
                "Melody is in the project but the playback path is muted or at zero volume.",
                payload=path,
            )
        transport = _play(request_fn, progress, start_seconds=start_seconds)
        payload["transport"] = transport
        playing = bool(transport.get("playing"))
        if not playing:
            after = _require(request_fn, "get_project_state")
            playing = bool((after.get("transport") or {}).get("playing"))
            snapshot = after
            track = find_track(snapshot, track_id=str(verified.get("trackId") or ""), name=str(payload.get("trackName") or "")) or track
        if not playing:
            raise VerifyError("C++ play did not start native transport.", payload=transport)
        peaks, snapshot = _confirm_audible(
            request_fn,
            track_id=str(verified.get("trackId") or ""),
            track_name=str(payload.get("trackName") or TRACK_NAME),
        )
        debug["transport"] = "action_play"
        payload["peaks"] = peaks
    audible = play and bool(peaks.get("measured")) and float(peaks.get("peak") or 0.0) >= 1e-4
    cert = certification(
        midi_created=int(verified.get("noteCount") or 0) > 0,
        instrument_assigned=bool(verified.get("instrumentOk")),
        project_state_valid=bool(verified.get("trackExists") and verified.get("itemValid") and verified.get("tempoOk")),
        cpp_verification_passed=True,
        playback_started=playing if play else False,
        audible_output_confirmed=audible,
        peaks=peaks,
    )
    if play and _require_audible() and not audible:
        raise VerifyError(
            "Transport is playing but C++ peak meters did not confirm audible output.",
            payload=cert,
        )
    debug["certification"] = cert
    payload["certification"] = cert
    payload["debug"] = debug
    payload["debugText"] = format_debug(debug, True)
    _progress(progress, payload["debugText"])
    save_session(payload)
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
    debug: dict[str, Any],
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
        "debug": debug,
        "debugText": format_debug(debug, True),
    }
    save_session(payload)
    return payload


def _resolve_request(capability: str, arguments: dict[str, Any] | None) -> MelodyRequest:
    arguments = arguments or {}
    utterance = str(arguments.get("utterance") or arguments.get("text") or "").strip()
    parsed = parse_melody_request(utterance) if utterance else None
    action = "create"
    if capability.endswith("simplify"):
        action = "simplify"
    elif capability.endswith("replace_range"):
        action = "rewrite_tail"
    elif parsed:
        action = parsed.action
    req = parsed or MelodyRequest(action=action, raw=utterance)
    req.action = action  # type: ignore[assignment]
    if "tempo_bpm" in arguments and arguments["tempo_bpm"] is not None:
        req.tempo_bpm = float(arguments["tempo_bpm"])
        req.tempo_explicit = True
    if "key" in arguments and arguments["key"]:
        req.key_root = str(arguments["key"]).strip()
    if "mode" in arguments and arguments["mode"]:
        req.mode = str(arguments["mode"]).strip()
    if "bars" in arguments and arguments["bars"] is not None:
        req.bars = max(1, int(float(arguments["bars"])))
    if "density" in arguments and arguments["density"]:
        req.density = str(arguments["density"])
    if "mood" in arguments and arguments["mood"]:
        req.mood = str(arguments["mood"])
        if req.mood == "melancholic":
            req.style = "melancholic"
            req.track_name = TRACK_NAME
    if capability.endswith("create") and not utterance:
        req.action = "create"
        req.density = req.density or "sparse"
        req.mood = req.mood or "melancholic"
        req.style = req.style or "melancholic"
    return req


def run_capability(
    capability: str,
    arguments: dict[str, Any] | None,
    request_fn: RequestFn,
    *,
    progress: ProgressFn | None = None,
    play: bool = True,
) -> dict[str, Any]:
    req = _resolve_request(capability, arguments)
    ping = request_fn("ping")
    if not ping.get("success"):
        raise PrototypeError(
            "REAPER extension is not responding on 127.0.0.1:19847.",
            layer="ipc",
            payload=ping,
        )
    if req.action == "create":
        return _create(req, request_fn, progress=progress, play=play)
    kind = "simplify" if req.action == "simplify" else "rewrite_tail"
    return _edit(req, request_fn, kind=kind, progress=progress, play=play)


def run_prototype(
    utterance: str,
    request_fn: RequestFn,
    *,
    progress: ProgressFn | None = None,
    play: bool = True,
) -> dict[str, Any]:
    req = parse_melody_request(utterance)
    if req is None:
        raise PrototypeError("Utterance is not a first-sound melody command.", layer="parse")
    capability = {
        "create": "melody.create",
        "simplify": "melody.simplify",
        "rewrite_tail": "melody.replace_range",
    }[req.action]
    return run_capability(capability, {"utterance": utterance}, request_fn, progress=progress, play=play)


def _create(
    req: MelodyRequest,
    request_fn: RequestFn,
    *,
    progress: ProgressFn | None,
    play: bool,
) -> dict[str, Any]:
    debug: dict[str, Any] = {
        "intent": "melody.create",
        "context": "cpp_bridge",
        "generation": "melody_engine",
        "mutation": "pending",
        "instrumentBackend": "pending",
        "verification": "cpp_bridge",
        "transport": "action_play" if play else "skipped",
        "music": {},
        "reascript": {},
        "verify": {},
    }
    try:
        _progress(progress, "Interpreting musical request...")
        _progress(
            progress,
            f"Key {req.key_root} {req.mode}, {req.bars} bars, tempo {req.tempo_bpm:g} BPM...",
        )
        _progress(progress, f"Setting tempo to {req.tempo_bpm:g} BPM...")
        _require(request_fn, "set_tempo", {"bpm": float(req.tempo_bpm)})
        _progress(progress, "C++ inspect...")
        snapshot = _require(request_fn, "get_project_state")
        _progress(progress, f"Planning {req.bars}-bar {req.style.replace('_', ' ')} phrase...")
        notes = generate_melody(key_pc=req.key_pc, bars=req.bars, density=req.density, style=req.style)
        debug["music"] = {
            "key": f"{req.key_root} {req.mode}",
            "bars": req.bars,
            "tempoBpm": req.tempo_bpm,
            "density": req.density,
            "style": req.style,
            "generatedNotes": len(notes),
        }
        _progress(progress, f"Music engine generated {len(notes)} notes.")
        track_name = req.track_name or TRACK_NAME
        lua = _mutate_lua(
            request_fn,
            action="replace_all",
            track_name=track_name,
            bars=req.bars,
            notes=notes,
            keep_bars=0,
            assign_instrument=True,
            progress=progress,
        )
        mutation = "reascript"
        cpp_meta: dict[str, Any] = {}
        if lua is None:
            _progress(progress, "Falling back to C++ MIDI insert.")
            cpp_meta = _mutate_cpp(
                request_fn, snapshot, track_name=track_name, bars=req.bars, notes=notes, keep_bars=0, progress=progress
            )
            mutation = "cpp_insert_midi_note"
            debug["reascript"] = {"skipped": True, "reason": "run_reascript unavailable or failed"}
        else:
            debug["reascript"] = {
                "item": track_name,
                "deletedNotes": lua.get("deleted"),
                "insertedNotes": lua.get("inserted"),
                "instrument": lua.get("instrument"),
                "script": lua.get("script") or SCRIPT_NAME,
            }
        debug["mutation"] = mutation
        snapshot = _require(request_fn, "get_project_state")
        track = find_track(snapshot, name=track_name)
        item = midi_item(track)
        track_id = str((track or {}).get("id") or cpp_meta.get("trackId") or "")
        item_id = str((item or {}).get("id") or cpp_meta.get("itemId") or "")
        instrument = {
            "name": (lua or {}).get("instrument") or "ReaSynth",
            "fxId": None,
            "reused": bool((lua or {}).get("instrumentReused")),
            "backend": "reascript" if lua and (lua.get("instrument") or "") else "pending",
        }
        if not synth_on_track(track):
            instrument = _assign_instrument_cpp(request_fn, track_id, track, progress)
            snapshot = _require(request_fn, "get_project_state")
            track = find_track(snapshot, track_id=track_id, name=track_name) or track
        debug["instrumentBackend"] = instrument.get("backend") or mutation
        verified = verify_create(
            snapshot,
            track_name=track_name,
            bars=req.bars,
            tempo_bpm=req.tempo_bpm,
            min_notes=4,
            require_synth=True,
        )
        debug["verify"] = {key: value for key, value in verified.items() if key != "notes"}
        payload = _store(
            req,
            str(verified.get("trackId") or track_id),
            str(verified.get("itemId") or item_id),
            notes,
            instrument,
            int(verified.get("noteCount") or 0),
            track_name=track_name,
            debug=debug,
        )
        _progress(progress, "Ready.")
        payload = _finish(
            payload=payload,
            debug=debug,
            snapshot=snapshot,
            track=track,
            verified=verified,
            request_fn=request_fn,
            progress=progress,
            play=play,
        )
        append_log("SUCCESS " + str(log_path()))
        return payload
    except (PrototypeError, VerifyError) as exc:
        debug["verify"] = {"error": str(exc)}
        text = format_debug(debug, False)
        append_log(text)
        if isinstance(exc, VerifyError):
            raise PrototypeError(str(exc), layer="verify", payload=exc.payload) from exc
        raise


def _edit(
    req: MelodyRequest,
    request_fn: RequestFn,
    *,
    kind: str,
    progress: ProgressFn | None,
    play: bool,
) -> dict[str, Any]:
    intent = "melody.simplify" if kind == "simplify" else "melody.replace_range"
    debug: dict[str, Any] = {
        "intent": intent,
        "context": "cpp_bridge",
        "generation": "melody_engine",
        "mutation": "pending",
        "instrumentBackend": "reused",
        "verification": "cpp_bridge",
        "transport": "action_play" if play else "skipped",
        "music": {},
        "reascript": {},
        "verify": {},
    }
    try:
        stored = load_session()
        snapshot = _require(request_fn, "get_project_state")
        track = None
        if stored:
            track = find_track(snapshot, track_id=str(stored.get("trackId") or ""))
        if track is None:
            track = find_track(snapshot, name=str((stored or {}).get("trackName") or TRACK_NAME))
        if track is None:
            raise PrototypeError("No prototype melody in the project yet. Create one first.", layer="session")
        track_id = str(track.get("id") or "")
        item = midi_item(track)
        if item is None:
            raise PrototypeError("Melody track has no MIDI item.", layer="midi")
        item_id = str(item.get("id") or "")
        current = _live_notes(request_fn, item_id)
        if not current:
            current = notes_from_session(stored)
        bars = int((stored or {}).get("bars") or req.bars)
        key_pc = int((stored or {}).get("keyPc") or req.key_pc)
        style = str((stored or {}).get("style") or "melancholic")
        keep_bars = 0
        if kind == "simplify":
            _progress(progress, "Simplifying melody: fewer notes, more repetition...")
            notes = simplify_melody(current, bars=bars)
            lua_action = "replace_all"
            debug["music"] = {"previousNotes": len(current), "generatedNotes": len(notes), "density": "sparser"}
        else:
            _progress(progress, "Keeping bars 1–2, rewriting bars 3–8...")
            notes = rewrite_tail(current, keep_bars=2, key_pc=key_pc, bars=bars, style=style)
            lua_action = "replace_range"
            keep_bars = 2
            debug["music"] = {
                "preserveBars": "1-2",
                "rewriteBars": "3-8",
                "generatedNotes": len([note for note in notes if note.start_qn >= 8.0 - 1e-6]),
            }
        track_name = str((stored or {}).get("trackName") or TRACK_NAME)
        lua = _mutate_lua(
            request_fn,
            action=lua_action,
            track_name=track_name,
            bars=bars,
            notes=notes,
            keep_bars=keep_bars,
            assign_instrument=False,
            progress=progress,
        )
        if lua is None:
            _mutate_cpp(
                request_fn,
                snapshot,
                track_name=track_name,
                bars=bars,
                notes=notes,
                keep_bars=keep_bars,
                progress=progress,
            )
            debug["mutation"] = "cpp_insert_midi_note"
            debug["reascript"] = {"skipped": True}
        else:
            debug["mutation"] = "reascript"
            debug["reascript"] = {
                "item": f"{track_name}",
                "deletedNotes": lua.get("deleted"),
                "insertedNotes": lua.get("inserted"),
            }
        snapshot = _require(request_fn, "get_project_state")
        track = find_track(snapshot, track_id=track_id, name=track_name) or track
        item = midi_item(track)
        after = notes_from_live((item or {}).get("notes") or [])
        if not after and item:
            after = _live_notes(request_fn, str(item.get("id") or item_id))
        verified = verify_create(
            snapshot,
            track_name=track_name,
            bars=bars,
            tempo_bpm=float((stored or {}).get("tempoBpm") or req.tempo_bpm),
            min_notes=2,
            require_synth=True,
        )
        range_info: dict[str, Any] = {}
        if kind != "simplify":
            range_info = verify_replace_range(current, after, keep_bars=2, total_bars=bars)
        elif len(after) >= len(current):
            raise VerifyError(
                "Simplify should reduce note density.",
                payload={"before": len(current), "after": len(after)},
            )
        debug["verify"] = {
            **{key: value for key, value in verified.items() if key != "notes"},
            **range_info,
        }
        spec = MelodyRequest(
            action="create",
            tempo_bpm=float((stored or {}).get("tempoBpm") or req.tempo_bpm),
            key_root=str((stored or {}).get("keyRoot") or req.key_root),
            mode=str((stored or {}).get("mode") or req.mode),
            bars=bars,
            density="sparse" if kind == "simplify" else str((stored or {}).get("density") or "sparse"),
            mood=str((stored or {}).get("mood") or req.mood),
            style=style,
            track_name=track_name,
            raw=req.raw,
        )
        instrument = {
            "name": (stored or {}).get("instrument") or "ReaSynth",
            "fxId": (stored or {}).get("fxId"),
            "reused": True,
            "backend": "reused",
        }
        payload = _store(
            spec,
            str(verified.get("trackId") or track_id),
            str(verified.get("itemId") or item_id),
            after or notes,
            instrument,
            int(verified.get("noteCount") or 0),
            track_name=track_name,
            debug=debug,
        )
        payload["edit"] = kind
        payload["previousNoteCount"] = len(current)
        _progress(progress, "Ready.")
        payload = _finish(
            payload=payload,
            debug=debug,
            snapshot=snapshot,
            track=track,
            verified=verified,
            request_fn=request_fn,
            progress=progress,
            play=play,
        )
        return payload
    except (PrototypeError, VerifyError) as exc:
        debug["verify"] = {"error": str(exc)}
        append_log(format_debug(debug, False))
        if isinstance(exc, VerifyError):
            raise PrototypeError(str(exc), layer="verify", payload=exc.payload) from exc
        raise
