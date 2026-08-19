"""C++ project-state verification for the first-sound checkpoint."""

from __future__ import annotations

from typing import Any

from prototype.compose import MelodyNote, QN_PER_BAR, notes_in_bars


class VerifyError(RuntimeError):
    def __init__(self, message: str, *, payload: Any = None) -> None:
        super().__init__(message)
        self.payload = payload


def find_track(snapshot: dict[str, Any], track_id: str | None = None, name: str | None = None) -> dict[str, Any] | None:
    for track in snapshot.get("tracks") or []:
        if not isinstance(track, dict):
            continue
        if track_id and track.get("id") == track_id:
            return track
        if name and str(track.get("name") or "") == name:
            return track
    return None


def midi_item(track: dict[str, Any] | None) -> dict[str, Any] | None:
    if not track:
        return None
    for item in track.get("items") or []:
        if isinstance(item, dict) and str(item.get("type") or "").lower() == "midi":
            return item
    for item in track.get("items") or []:
        if isinstance(item, dict) and item.get("id"):
            return item
    return None


def item_notes(item: dict[str, Any] | None) -> list[dict[str, Any]]:
    if not item:
        return []
    rows = item.get("notes") or []
    return [row for row in rows if isinstance(row, dict)]


def notes_from_live(rows: list[dict[str, Any]]) -> list[MelodyNote]:
    out: list[MelodyNote] = []
    for row in rows:
        start = row.get("startQn")
        length = row.get("lengthQn")
        if start is None:
            start = row.get("start_qn") or 0.0
        if length is None:
            length = row.get("length_qn") or 1.0
        out.append(
            MelodyNote(
                float(start),
                float(length),
                int(row.get("pitch") or 60),
                int(row.get("velocity") or 70),
            )
        )
    return out


def synth_on_track(track: dict[str, Any] | None) -> bool:
    if not track:
        return False
    for fx in track.get("fx") or []:
        if not isinstance(fx, dict):
            continue
        if fx.get("enabled") is False:
            continue
        blob = f"{fx.get('name') or ''} {fx.get('ident') or ''} {fx.get('shortName') or ''}".lower()
        if "reasynth" in blob or "synth" in blob:
            return True
    return False


def track_audible_ready(track: dict[str, Any] | None, snapshot: dict[str, Any] | None = None) -> dict[str, Any]:
    track = track or {}
    master = (snapshot or {}).get("master") if isinstance(snapshot, dict) else {}
    master = master if isinstance(master, dict) else {}
    volume = float(track.get("volume") if track.get("volume") is not None else 1.0)
    master_volume = float(master.get("volume") if master.get("volume") is not None else 1.0)
    muted = bool(track.get("mute"))
    master_muted = bool(master.get("mute"))
    ready = (not muted) and (not master_muted) and volume >= 0.05 and master_volume >= 0.05
    return {
        "trackMuted": muted,
        "masterMuted": master_muted,
        "trackVolume": volume,
        "masterVolume": master_volume,
        "playbackPathReady": ready,
    }


def collect_peaks(snapshot: dict[str, Any], track: dict[str, Any] | None) -> dict[str, Any]:
    track = track or {}
    master = snapshot.get("master") if isinstance(snapshot.get("master"), dict) else {}
    measured = "peakL" in track or "peakR" in track or "peakL" in master or "peakR" in master
    peak_l = float(track.get("peakL") or 0.0)
    peak_r = float(track.get("peakR") or 0.0)
    master_l = float(master.get("peakL") or 0.0)
    master_r = float(master.get("peakR") or 0.0)
    peak = max(peak_l, peak_r, master_l, master_r)
    return {
        "measured": measured,
        "trackPeakL": peak_l,
        "trackPeakR": peak_r,
        "masterPeakL": master_l,
        "masterPeakR": master_r,
        "peak": peak,
    }


def certification(
    *,
    midi_created: bool,
    instrument_assigned: bool,
    project_state_valid: bool,
    cpp_verification_passed: bool,
    playback_started: bool,
    audible_output_confirmed: bool,
    peaks: dict[str, Any] | None = None,
) -> dict[str, Any]:
    flags = {
        "midiCreated": bool(midi_created),
        "instrumentAssigned": bool(instrument_assigned),
        "projectStateValid": bool(project_state_valid),
        "cppVerificationPassed": bool(cpp_verification_passed),
        "playbackStarted": bool(playback_started),
        "audibleOutputConfirmed": bool(audible_output_confirmed),
    }
    structural = all(
        flags[key]
        for key in ("midiCreated", "instrumentAssigned", "projectStateValid", "cppVerificationPassed")
    )
    if all(flags.values()):
        status = "audio_verified"
    elif structural and flags["playbackStarted"]:
        status = "structurally_verified"
    elif structural:
        status = "executed"
    else:
        status = "failed"
    return {**flags, "status": status, "peaks": peaks or {}}


def item_covers_bars(item: dict[str, Any] | None, bars: int, tempo_bpm: float) -> bool:
    if not item:
        return False
    length = float(item.get("lengthSeconds") or 0.0)
    expected = max(1, int(bars)) * (60.0 / max(1.0, float(tempo_bpm))) * QN_PER_BAR
    return length + 0.05 >= expected * 0.85


def note_signature(notes: list[MelodyNote]) -> list[tuple[float, int, float]]:
    return [(round(note.start_qn, 4), note.pitch, round(note.length_qn, 4)) for note in notes]


def verify_create(
    snapshot: dict[str, Any],
    *,
    track_name: str,
    bars: int,
    tempo_bpm: float,
    min_notes: int,
    require_synth: bool,
) -> dict[str, Any]:
    track = find_track(snapshot, name=track_name)
    if not track:
        raise VerifyError(f"Expected track {track_name!r} is missing.", payload=snapshot)
    item = midi_item(track)
    if not item:
        raise VerifyError("Expected MIDI item is missing.", payload=track)
    live = item_notes(item)
    if len(live) < min_notes:
        raise VerifyError(
            f"Expected at least {min_notes} MIDI notes, found {len(live)}.",
            payload=live,
        )
    if abs(float(snapshot.get("tempo") or 0.0) - float(tempo_bpm)) > 0.08:
        raise VerifyError(
            f"Project tempo should be {tempo_bpm:g}, found {snapshot.get('tempo')}.",
            payload=snapshot.get("tempo"),
        )
    if not item_covers_bars(item, bars, tempo_bpm):
        raise VerifyError("MIDI item is shorter than the requested bar length.", payload=item)
    if require_synth and not synth_on_track(track):
        raise VerifyError("No audible instrument (ReaSynth/synth) on the melody track.", payload=track)
    path = track_audible_ready(track, snapshot)
    return {
        "trackExists": True,
        "itemValid": True,
        "noteCount": len(live),
        "tempoOk": True,
        "itemLengthOk": True,
        "instrumentOk": synth_on_track(track),
        "trackMuted": path["trackMuted"],
        "masterMuted": path["masterMuted"],
        "playbackPathReady": path["playbackPathReady"],
        "trackId": track.get("id"),
        "itemId": item.get("id"),
        "notes": live,
    }


def verify_replace_range(
    before: list[MelodyNote],
    after: list[MelodyNote],
    *,
    keep_bars: int = 2,
    total_bars: int = 8,
) -> dict[str, Any]:
    kept_before = notes_in_bars(before, 1, keep_bars)
    kept_after = notes_in_bars(after, 1, keep_bars)
    head_ok = note_signature(kept_before) == note_signature(kept_after)
    old_tail = note_signature(notes_in_bars(before, keep_bars + 1, total_bars))
    new_tail = note_signature(notes_in_bars(after, keep_bars + 1, total_bars))
    tail_changed = old_tail != new_tail and bool(new_tail)
    if not head_ok:
        raise VerifyError(
            f"Bars 1-{keep_bars} changed but should have been preserved.",
            payload={"before": [note.to_dict() for note in kept_before], "after": [note.to_dict() for note in kept_after]},
        )
    if not tail_changed:
        raise VerifyError(
            f"Bars {keep_bars + 1}-{total_bars} did not change.",
            payload={"old": old_tail, "new": new_tail},
        )
    return {
        "bars1to2Unchanged": head_ok,
        "bars3to8Changed": tail_changed,
        "preservedBars": keep_bars,
    }
