"""Deterministic sparse/melancholic melody. Not an LLM and not create_midi_part."""

from __future__ import annotations

from dataclasses import asdict, dataclass

PPQ = 960
QN_PER_BAR = 4.0
TEMPLATE_BARS = 8
A_MINOR_PC = 9

# A minor, 8 bars, 4/4. Chord cells: i | i | VI | VI | III | III | VII | i
# Motif in bars 1–2 is reused in 3–4; bars 5–6 rise then drop; 7–8 land on tonic.
_TEMPLATE: tuple[tuple[float, float, int, int], ...] = (
    (0.0, 2.0, 64, 74),   # E4
    (2.0, 1.0, 67, 66),   # G4
    (4.0, 1.0, 65, 60),   # F4  (b6 color)
    (6.0, 2.0, 64, 70),   # E4
    (8.0, 2.0, 64, 74),   # motif repeat
    (10.0, 1.0, 67, 66),
    (12.0, 1.0, 69, 68),  # A4 variation
    (14.0, 2.0, 65, 70),  # F4
    (16.0, 2.0, 72, 78),  # C5 peak
    (18.0, 1.0, 69, 68),
    (20.0, 1.5, 67, 64),
    (22.0, 2.0, 60, 70),  # C4 drop
    (24.0, 2.0, 62, 66),  # D4
    (26.0, 1.0, 64, 64),
    (28.0, 1.0, 62, 58),
    (30.0, 2.0, 57, 76),  # A3 tonic
)

_TAIL_REWRITE: tuple[tuple[float, float, int, int], ...] = (
    (8.0, 2.0, 69, 72),   # A4
    (10.0, 2.0, 72, 70),  # C5
    (12.0, 1.0, 71, 62),  # B4 passing
    (14.0, 2.0, 69, 68),
    (16.0, 3.0, 65, 70),  # F4 long
    (20.0, 1.0, 64, 64),
    (22.0, 2.0, 60, 68),
    (24.0, 2.0, 59, 62),  # B3
    (26.0, 1.0, 60, 64),
    (28.0, 2.0, 57, 78),  # A3 held into the last bar
)

# Steve Lacy-ish: A minor pentatonic, 16th guitar stabs, off-beat entries, air on 1 and 3.
_FUNKY: tuple[tuple[float, float, int, int], ...] = (
    (0.75, 0.25, 69, 90),   # A4 late on beat 1
    (1.50, 0.25, 67, 78),   # G4
    (1.75, 0.25, 64, 86),   # E4
    (3.25, 0.25, 60, 74),   # C4 after a hole
    (3.50, 0.25, 64, 82),
    (4.50, 0.25, 69, 88),
    (5.00, 0.50, 72, 92),   # C5
    (6.75, 0.25, 69, 76),
    (7.50, 0.25, 67, 70),
    (8.75, 0.25, 69, 90),   # motif repeat
    (9.50, 0.25, 67, 78),
    (9.75, 0.25, 64, 86),
    (11.25, 0.25, 62, 74),  # D4 variation
    (11.50, 0.25, 64, 80),
    (12.50, 0.25, 69, 84),
    (13.00, 0.50, 67, 80),
    (14.75, 0.25, 60, 72),
    (16.75, 0.25, 72, 90),  # answer, more air
    (17.50, 0.25, 74, 82),  # D5
    (19.25, 0.50, 69, 86),
    (22.50, 0.25, 64, 68),
    (24.75, 0.25, 69, 90),  # hook return
    (25.50, 0.25, 67, 80),
    (25.75, 0.25, 64, 84),
    (27.25, 0.25, 60, 72),
    (29.50, 0.25, 57, 94),  # A3 off-beat land
    (31.00, 0.50, 57, 70),
)

_FUNKY_TAIL: tuple[tuple[float, float, int, int], ...] = (
    (8.75, 0.25, 72, 88),
    (9.50, 0.25, 69, 80),
    (9.75, 0.25, 67, 84),
    (11.50, 0.25, 64, 76),
    (12.75, 0.25, 69, 86),
    (14.50, 0.50, 60, 78),
    (16.75, 0.25, 67, 82),
    (19.25, 0.25, 64, 74),
    (21.50, 0.25, 62, 70),
    (24.50, 0.25, 69, 88),
    (25.75, 0.25, 64, 80),
    (29.50, 0.25, 57, 92),
    (31.00, 0.50, 57, 72),
)


@dataclass(frozen=True)
class MelodyNote:
    start_qn: float
    length_qn: float
    pitch: int
    velocity: int = 70

    def to_dict(self) -> dict:
        return asdict(self)

    def transposed(self, semitones: int) -> "MelodyNote":
        pitch = min(96, max(36, self.pitch + semitones))
        return MelodyNote(self.start_qn, self.length_qn, pitch, self.velocity)

    def shifted(self, qn: float) -> "MelodyNote":
        return MelodyNote(self.start_qn + qn, self.length_qn, self.pitch, self.velocity)

    def bar_index(self) -> int:
        return int(self.start_qn // QN_PER_BAR)

    def musical_start(self) -> dict[str, int]:
        total = int(round(self.start_qn * PPQ))
        qn_i, tick = divmod(total, PPQ)
        bar, beat0 = divmod(qn_i, int(QN_PER_BAR))
        return {"bar": bar + 1, "beat": beat0 + 1, "tick": tick}


def _from_rows(rows: tuple[tuple[float, float, int, int], ...], shift: int) -> list[MelodyNote]:
    return [MelodyNote(start, length, pitch, vel).transposed(shift) for start, length, pitch, vel in rows]


def transpose_from_a_minor(key_pc: int) -> int:
    return int(key_pc) - A_MINOR_PC


def generate_melody(*, key_pc: int = 9, bars: int = 8, density: str = "sparse", style: str = "melancholic") -> list[MelodyNote]:
    shift = transpose_from_a_minor(key_pc)
    template = _FUNKY if style == "funky_guitar" else _TEMPLATE
    notes = _from_rows(template, shift)
    total = max(1, int(bars)) * QN_PER_BAR
    if bars != TEMPLATE_BARS:
        tiled: list[MelodyNote] = []
        offset = 0.0
        while offset + 0.01 < total:
            for note in notes:
                start = note.start_qn + offset
                if start >= total - 0.05:
                    break
                length = min(note.length_qn, total - start)
                tiled.append(MelodyNote(start, length, note.pitch, note.velocity))
            offset += TEMPLATE_BARS * QN_PER_BAR
        notes = tiled
    notes = [note for note in notes if note.start_qn < total - 0.05]
    if density == "dense" and style != "funky_guitar":
        extra = []
        for note in notes:
            if note.length_qn >= 1.5:
                passing = min(96, max(36, note.pitch + 2))
                extra.append(MelodyNote(note.start_qn + 1.0, 0.5, passing, max(48, note.velocity - 12)))
        notes = sorted(notes + extra, key=lambda row: (row.start_qn, row.pitch))
    return notes


def simplify_melody(notes: list[MelodyNote], *, bars: int = 8) -> list[MelodyNote]:
    """Fewer notes, longer values, motif stamped across the 8 bars."""
    total = max(1, int(bars)) * QN_PER_BAR
    motif = [note for note in notes if note.start_qn < 8.0]
    if len(motif) >= 2:
        low = min(motif, key=lambda row: row.start_qn)
        high = max(motif, key=lambda row: row.pitch)
    elif notes:
        low = notes[0]
        high = notes[0]
    else:
        return generate_melody(bars=bars)
    out: list[MelodyNote] = []
    cycle = 0
    while cycle * 8.0 < total:
        base = cycle * 8.0
        first = MelodyNote(base, 3.0, low.pitch, low.velocity)
        second = MelodyNote(base + 4.0, 3.0, high.pitch, max(58, high.velocity - 6))
        if first.start_qn < total:
            out.append(first)
        if second.start_qn < total:
            length = min(second.length_qn, total - second.start_qn)
            if length >= 0.25:
                out.append(MelodyNote(second.start_qn, length, second.pitch, second.velocity))
        cycle += 1
    return out


def rewrite_tail(notes: list[MelodyNote], *, keep_bars: int = 2, key_pc: int = 9, bars: int = 8, style: str = "melancholic") -> list[MelodyNote]:
    cutoff = keep_bars * QN_PER_BAR
    head = [note for note in notes if note.start_qn < cutoff - 1e-6]
    shift = transpose_from_a_minor(key_pc)
    rows = _FUNKY_TAIL if style == "funky_guitar" else _TAIL_REWRITE
    tail = [
        note
        for note in _from_rows(rows, shift)
        if note.start_qn >= cutoff - 1e-6 and note.start_qn < bars * QN_PER_BAR
    ]
    if not tail:
        tail = [
            MelodyNote(cutoff, 2.0, 60 + shift, 70),
            MelodyNote(bars * QN_PER_BAR - 2.0, 2.0, 57 + shift, 76),
        ]
    return head + tail


def notes_in_bars(notes: list[MelodyNote], start_bar: int, end_bar: int) -> list[MelodyNote]:
    lo = (start_bar - 1) * QN_PER_BAR
    hi = end_bar * QN_PER_BAR
    return [note for note in notes if lo - 1e-6 <= note.start_qn < hi - 1e-6]
