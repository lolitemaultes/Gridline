"""Music theory helpers for the Gridline producer workflow layer.

Pure Python, deterministic and dependency-free.  Everything here works on
MIDI note numbers / pitch classes and chord symbols Gridline's chord lane
understands (``Fm9 | Dbmaj7 | Abmaj7 | C7``).
"""

from __future__ import annotations

import re
from typing import Dict, List, Optional, Sequence, Tuple

NOTE_NAMES_FLAT = ["C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B"]
NOTE_NAMES_SHARP = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]
NOTE_PC = {
    "C": 0, "C#": 1, "Db": 1, "D": 2, "D#": 3, "Eb": 3, "E": 4, "Fb": 4, "E#": 5,
    "F": 5, "F#": 6, "Gb": 6, "G": 7, "G#": 8, "Ab": 8, "A": 9, "A#": 10, "Bb": 10,
    "B": 11, "Cb": 11, "B#": 0,
}

SCALES: Dict[str, List[int]] = {
    "major": [0, 2, 4, 5, 7, 9, 11],
    "ionian": [0, 2, 4, 5, 7, 9, 11],
    "minor": [0, 2, 3, 5, 7, 8, 10],
    "natural minor": [0, 2, 3, 5, 7, 8, 10],
    "aeolian": [0, 2, 3, 5, 7, 8, 10],
    "harmonic minor": [0, 2, 3, 5, 7, 8, 11],
    "dorian": [0, 2, 3, 5, 7, 9, 10],
    "phrygian": [0, 1, 3, 5, 7, 8, 10],
    "lydian": [0, 2, 4, 6, 7, 9, 11],
    "mixolydian": [0, 2, 4, 5, 7, 9, 10],
    "pentatonic minor": [0, 3, 5, 7, 10],
    "blues": [0, 3, 5, 6, 7, 10],
}

MODE_ALIASES = {
    "min": "minor", "m": "minor", "maj": "major", "": "major",
    "ionian": "major", "aeolian": "minor", "nat minor": "minor",
}

CHORD_INTERVALS: Dict[str, List[int]] = {
    "": [0, 4, 7],
    "m": [0, 3, 7],
    "maj7": [0, 4, 7, 11],
    "maj9": [0, 4, 7, 11, 14],
    "maj7#11": [0, 4, 7, 11, 18],
    "m7": [0, 3, 7, 10],
    "m9": [0, 3, 7, 10, 14],
    "m11": [0, 3, 7, 10, 14, 17],
    "7": [0, 4, 7, 10],
    "9": [0, 4, 7, 10, 14],
    "sus4": [0, 5, 7],
    "7sus4": [0, 5, 7, 10],
    "dim": [0, 3, 6],
    "dim7": [0, 3, 6, 9],
    "m7b5": [0, 3, 6, 10],
    "aug": [0, 4, 8],
    "6": [0, 4, 7, 9],
    "m6": [0, 3, 7, 9],
    "add9": [0, 4, 7, 14],
}

_CHORD_RE = re.compile(r"^([A-G][#b]?)(.*)$")


def note_to_pc(name: str) -> int:
    n = name.strip()
    n = n[0].upper() + n[1:]
    if n not in NOTE_PC:
        raise ValueError(f"unknown note {name!r}")
    return NOTE_PC[n]


def pc_to_note(pc: int, prefer_flats: bool = True) -> str:
    names = NOTE_NAMES_FLAT if prefer_flats else NOTE_NAMES_SHARP
    return names[pc % 12]


def parse_key(text: str) -> Dict[str, object]:
    """Parse 'F minor', 'C# minor', 'D major', 'A min', 'G dorian'..."""
    parts = text.strip().split()
    if not parts:
        raise ValueError("empty key")
    tonic_name = parts[0]
    tonic = note_to_pc(tonic_name)
    mode_text = " ".join(parts[1:]).lower() if len(parts) > 1 else "major"
    mode = MODE_ALIASES.get(mode_text, mode_text)
    if mode not in SCALES:
        raise ValueError(f"unknown mode {mode_text!r}; try major, minor, dorian, phrygian, lydian, mixolydian, harmonic minor")
    third = SCALES[mode][2] if len(SCALES[mode]) > 2 else 4
    family = "minor" if third <= 3 else "major"
    rel_major = (tonic + 3) % 12 if family == "minor" else tonic
    flat_majors = {5, 10, 3, 8, 1, 6, 11}
    if "#" in tonic_name:
        prefer_flats = False
    elif "b" in tonic_name:
        prefer_flats = True
    elif rel_major in flat_majors:
        prefer_flats = True
    else:
        prefer_flats = False
    canonical = f"{pc_to_note(tonic, prefer_flats)} {mode}"
    return {
        "name": canonical,
        "tonic": tonic,
        "tonic_name": pc_to_note(tonic, prefer_flats),
        "mode": mode,
        "family": family,
        "prefer_flats": prefer_flats,
    }


def parse_chord(symbol: str) -> Tuple[int, str]:
    m = _CHORD_RE.match(symbol.strip())
    if not m:
        raise ValueError(f"cannot parse chord {symbol!r}")
    root = note_to_pc(m.group(1))
    suffix = m.group(2)
    if suffix not in CHORD_INTERVALS:
        raise ValueError(f"unsupported chord quality {suffix!r} in {symbol!r}")
    return root, suffix


def chord_symbol(tonic: int, offset: int, suffix: str, prefer_flats: bool = True) -> str:
    return f"{pc_to_note(tonic + offset, prefer_flats)}{suffix}"


def chord_notes(symbol: str, octave: int = 4, voices: Optional[int] = None) -> List[int]:
    """MIDI pitches of a chord whose root sits in ``octave`` (C4 = 60)."""
    root, suffix = parse_chord(symbol)
    intervals = CHORD_INTERVALS[suffix]
    if voices is not None:
        intervals = intervals[:voices]
    base = 12 * (octave + 1) + root
    return [base + iv for iv in intervals]


def chord_pool(symbol: str, octave: int = 4) -> List[int]:
    """Chord tones extended over two octaves for arpeggios and melodies."""
    notes = chord_notes(symbol, octave)
    pool = sorted(set(notes + [n + 12 for n in notes[:4]]))
    return pool


def scale_pitches(key: Dict[str, object], octave: int = 4) -> List[int]:
    tonic = int(key["tonic"])
    intervals = SCALES[str(key["mode"])]
    base = 12 * (octave + 1) + tonic
    return [base + iv for iv in intervals]


def scale_pitch(key: Dict[str, object], degree: int, octave: int = 4) -> int:
    """Degree can be negative or > 6 and wraps octaves."""
    intervals = SCALES[str(key["mode"])]
    n = len(intervals)
    oct_wrap, deg = divmod(degree, n)
    return 12 * (octave + 1) + int(key["tonic"]) + 12 * oct_wrap + intervals[deg]


def transpose_symbol(symbol: str, semitones: int, prefer_flats: bool = True) -> str:
    root, suffix = parse_chord(symbol)
    return f"{pc_to_note(root + semitones, prefer_flats)}{suffix}"


def humanize_steps(text: str, rng=None, jitter: int = 0) -> List[int]:
    """Turn a 16-step drum string into velocities.

    Characters: ``X`` accent (115), ``x`` hit (92), ``o`` ghost (60), ``-``
    softer ghost (42), ``.`` or space silent.  ``|`` bar separators are ignored
    for single-bar strings; a 32-character string returns two bars.
    """
    chars = [c for c in text if c not in " |\t"]
    values = []
    for c in chars:
        if c == "X":
            v = 115
        elif c == "x":
            v = 92
        elif c == "o":
            v = 60
        elif c == "-":
            v = 42
        else:
            v = 0
        if v and rng is not None and jitter:
            v = max(20, min(127, v + rng.randint(-jitter, jitter)))
        values.append(v)
    return values


def steps_for_bars(text: str, bars: int, steps_per_bar: int = 16, rng=None, jitter: int = 0) -> List[int]:
    """Repeat a 1-bar step string over ``bars`` bars, with small variation."""
    one = humanize_steps(text, rng, jitter)
    if not one:
        return [0] * (bars * steps_per_bar)
    if len(one) != steps_per_bar:
        one = (one * ((steps_per_bar + len(one) - 1) // len(one)))[:steps_per_bar]
    return one * bars


def chord_progression(key: Dict[str, object], plan: Sequence[Sequence[object]],
                      chorus: bool = False) -> List[str]:
    """Build chord symbols from a progression of (semitone_offset, suffix)."""
    prefer_flats = bool(key["prefer_flats"])
    tonic = int(key["tonic"])
    chords = []
    for offset, suffix in plan:
        chords.append(chord_symbol(tonic, int(offset), str(suffix), prefer_flats))
    return chords


def progression_variants(key: Dict[str, object], prog: List[str]) -> Dict[str, List[str]]:
    """Derive verse/chorus/break/outro chord loops from one base progression."""
    n = len(prog)
    rotated = prog[2:] + prog[:2] if n > 2 else list(reversed(prog))
    return {
        "verse": list(prog),
        "intro": list(prog),
        "chorus": rotated,
        "break": list(reversed(prog)),
        "outro": list(prog),
    }
