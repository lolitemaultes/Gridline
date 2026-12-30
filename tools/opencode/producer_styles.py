"""Style profiles for the Gridline producer workflow layer.

Each style is data: instrument/preset choices, drum step strings, bass and
chord rhythms, arpeggio shapes, section activity and a full mix/master plan.
``producer_plan.py`` turns a style + brief into a concrete JSON plan.
"""

from __future__ import annotations

from typing import Any, Dict, List


def _ch(role, name, plugin, preset, volume, pan, bus):
    return {
        "role": role, "name": name, "plugin": plugin, "preset": preset,
        "volume": volume, "pan": pan, "bus": bus,
    }


def _fx(kind, preset=None, params=None):
    return {"type": kind, "preset": preset, "params": params or {}}


def _standard_mix(
    *,
    target_lufs=-12.0,
    kick_threshold=-14.0,
    kick_ratio=4.0,
    kick_attack=0.008,
    bass_threshold=-16.0,
    bass_ratio=2.5,
    music_comp_threshold=-15.0,
    lead_comp_threshold=-18.0,
    reverb_preset="Hall",
    reverb_decay=2.6,
    reverb_predelay=18.0,
    reverb_volume=0.55,
    delay_preset="Dotted eighth",
    delay_feedback=0.38,
    delay_volume=0.50,
    chorus=True,
    has_snare=False,
    has_clap=False,
    master_eq=True,
):
    music_fx = [
        _fx("gl.eq", None, {"Band 1 type": 1, "Band 1 freq": 110,
                            "Band 2 freq": 420, "Band 2 gain": -1.5,
                            "Band 7 freq": 8000, "Band 7 gain": 1.5}),
    ]
    if chorus:
        music_fx.append(_fx("gl.chorus", "Classic", {"Mix": 0.16, "Depth": 0.4}))
    music_fx.append(_fx("gl.comp", "Gentle glue", {
        "Threshold": music_comp_threshold, "Ratio": 2.0, "Attack": 0.03,
        "Release": 0.25, "Makeup": 1.0,
    }))

    buses = [
        {"name": "Drums", "volume": 0.84, "pan": 0.0, "effects": [
            _fx("gl.comp", "Punchy drums", {
                "Threshold": kick_threshold, "Ratio": kick_ratio,
                "Attack": kick_attack, "Release": 0.11, "Makeup": 2.0,
            }),
            _fx("gl.eq", "Kick punch", {}),
        ]},
        {"name": "Bass", "volume": 0.82, "pan": 0.0, "effects": [
            _fx("gl.comp", "Gentle glue", {
                "Threshold": bass_threshold, "Ratio": bass_ratio,
                "Attack": 0.02, "Release": 0.18, "Makeup": 1.5,
            }),
            _fx("gl.eq", None, {"Band 1 freq": 70, "Band 1 gain": 1.5,
                                "Band 2 freq": 350, "Band 2 gain": -2.0,
                                "Band 7 freq": 7000, "Band 7 gain": 1.0}),
        ]},
        {"name": "Music", "volume": 0.76, "pan": 0.0, "effects": music_fx},
        {"name": "Lead", "volume": 0.72, "pan": 0.0, "effects": [
            _fx("gl.comp", "Gentle glue", {
                "Threshold": lead_comp_threshold, "Ratio": 3.0,
                "Attack": 0.01, "Release": 0.15, "Makeup": 1.5,
            }),
            _fx("gl.eq", "Vocal presence", {}),
        ]},
        {"name": "Reverb", "volume": reverb_volume, "return": True, "effects": [
            _fx("gl.reverb", reverb_preset, {
                "Dry": 0.0, "Wet": 1.0, "Decay time": reverb_decay,
                "Pre-delay": reverb_predelay, "Low cut": 180, "High cut": 7500,
            }),
        ]},
        {"name": "Delay", "volume": delay_volume, "return": True, "effects": [
            _fx("gl.delay", delay_preset, {"Dry": 0.0, "Wet": 1.0, "Feedback": delay_feedback}),
        ]},
    ]
    sends = [
        {"from": "Drums", "to": "Reverb", "level": 0.07},
        {"from": "Music", "to": "Reverb", "level": 0.26},
        {"from": "Music", "to": "Delay", "level": 0.08},
        {"from": "Lead", "to": "Delay", "level": 0.24},
        {"from": "Lead", "to": "Reverb", "level": 0.16},
    ]

    master_fx = []
    if master_eq:
        master_fx.append(_fx("gl.eq", "Flat", {
            "Band 1 freq": 90, "Band 1 gain": 0.8,
            "Band 7 freq": 9000, "Band 7 gain": 1.0,
        }))
    master_fx.extend([
        _fx("gl.comp", "Gentle glue", {
            "Threshold": -10.0, "Ratio": 2.0, "Attack": 0.02,
            "Release": 0.25, "Makeup": 0.0,
        }),
        _fx("gl.limiter", "Brickwall -1 dB", {"Ceiling": -1.0}),
    ])
    return {
        "buses": buses,
        "sends": sends,
        "master": {"volume": 0.8, "effects": master_fx},
        "target_lufs": target_lufs,
        "auto_gain": True,
        "limiter_ceiling": -1.0,
    }


LEAD_RHYTHMS: Dict[str, List[List[float]]] = {
    "sparse": [[0.0, 1.0], [1.5, 0.5], [2.5, 1.0], [3.5, 0.45]],
    "hook": [[0.0, 0.7], [0.75, 0.45], [1.5, 0.45], [2.0, 0.7], [2.75, 0.4], [3.25, 0.5]],
    "long": [[0.0, 1.75], [2.0, 1.5]],
    "riff": [[0.0, 0.45], [0.5, 0.45], [1.0, 0.45], [1.5, 0.45], [2.25, 0.45], [2.75, 0.45], [3.25, 0.6]],
    "call": [[0.5, 0.9], [1.75, 0.6], [3.0, 0.8]],
}

# Progression chrome: (semitone offset from tonic, chord quality)
PROGRESSIONS: Dict[str, Dict[str, List[List[tuple]]]] = {
    "minor": {
        "uplifting": [
            [(0, "m9"), (8, "maj7"), (3, "maj7"), (10, "7")],
            [(0, "m7"), (8, "maj7"), (10, "7"), (3, "maj7")],
        ],
        "dark": [
            [(0, "m"), (8, "maj7"), (5, "m7"), (7, "m")],
            [(0, "m9"), (1, "maj7"), (8, "maj7"), (7, "m7")],
        ],
        "chill": [
            [(0, "m9"), (5, "m9"), (8, "maj7"), (7, "m7")],
            [(0, "m7"), (3, "maj7"), (8, "maj7"), (10, "7")],
        ],
        "energetic": [
            [(0, "m"), (10, ""), (8, "maj"), (10, "")],
            [(0, "m7"), (8, "maj7"), (10, "7"), (8, "maj7")],
        ],
    },
    "major": {
        "uplifting": [
            [(0, "maj7"), (7, ""), (9, "m7"), (5, "maj7")],
            [(0, "maj9"), (5, "maj7"), (9, "m7"), (7, "7sus4")],
        ],
        "dark": [
            [(9, "m7"), (5, "maj7"), (0, "maj7"), (7, "7")],
            [(0, "m7"), (8, "maj7"), (3, "maj7"), (10, "7")],
        ],
        "chill": [
            [(0, "maj7"), (9, "m7"), (5, "maj7"), (7, "7sus4")],
            [(0, "maj9"), (2, "m7"), (5, "maj7"), (9, "m7")],
        ],
        "energetic": [
            [(0, ""), (5, ""), (9, "m"), (7, "")],
            [(0, "add9"), (10, ""), (5, "add9"), (7, "")],
        ],
    },
}

STYLES: Dict[str, Dict[str, Any]] = {
    "house": {
        "label": "House", "genre": "House", "tempo": 124, "key": "F minor",
        "mood": "uplifting", "swing": 0.04, "target_lufs": -11.5,
        "description": "Four-on-the-floor kick, offbeat open hats, pumping offbeat bass, warm chord stabs and plucky arps.",
        "channels": [
            _ch("kick", "Kick", "gl.kick", "Punchy", 0.92, 0.0, "Drums"),
            _ch("clap", "Clap", "gl.clap", "Snap", 0.62, 0.06, "Drums"),
            _ch("hat", "Hat", "gl.hat", "Closed", 0.42, -0.16, "Drums"),
            _ch("perc", "Open Hat", "gl.hat", "Open", 0.34, 0.2, "Drums"),
            _ch("bass", "Bass", "gl.analog", "Rubber Bass", 0.82, 0.0, "Bass"),
            _ch("chords", "Chords", "gl.keys", "Classic tine", 0.56, 0.14, "Music"),
            _ch("pad", "Pad", "gl.synth", "Soft Pad", 0.48, -0.12, "Music"),
            _ch("arp", "Arp", "gl.synth", "Detuned Pluck", 0.44, 0.22, "Music"),
            _ch("lead", "Lead", "gl.synth", "Bright Saw Lead", 0.46, 0.0, "Lead"),
        ],
        "active": {
            "intro": ["hat", "perc", "pad", "chords", "arp"],
            "verse": ["kick", "clap", "hat", "perc", "bass", "chords", "arp"],
            "chorus": ["kick", "clap", "hat", "perc", "bass", "chords", "pad", "arp", "lead"],
            "break": ["pad", "chords", "arp", "lead", "perc"],
            "outro": ["kick", "clap", "hat", "perc", "bass", "chords", "pad"],
        },
        "drums": {
            "kick": {"verse": "X...X...X...X...", "chorus": "X...X...X...X...", "outro": "X...X...X...X..."},
            "clap": {"verse": "....X.......X...", "chorus": "....X.......X...", "outro": "....x.......x..."},
            "hat": {"intro": "x.x.x.x.x.x.x.x.", "verse": "X.x.x.x.X.x.x.x.", "chorus": "X.x.X.x.X.x.X.x.", "outro": "x.x.x.x.x.x.x.x."},
            "perc": {"intro": "..x...x...x...x.", "verse": "..x...x...x...x.", "chorus": "..x...x...x...x.", "break": "..o...o...o...o.", "outro": "..x...x...x...x."},
        },
        "bass": {
            "verse": [[0.5, 0.42, "root"], [1.5, 0.42, "root"], [2.5, 0.42, "root"], [3.5, 0.42, "root"]],
            "chorus": [[0.5, 0.4, "root"], [1.5, 0.4, "root"], [2.5, 0.4, "oct"], [3.5, 0.4, "root"]],
            "outro": [[0.5, 0.42, "root"], [1.5, 0.42, "root"], [2.5, 0.42, "root"], [3.5, 0.42, "root"]],
        },
        "chords": {
            "intro": [[0.0, 3.8, 68, 0]], "break": [[0.0, 3.8, 70, 0]],
            "verse": [[0.5, 0.32, 84, 0], [1.5, 0.32, 88, 0], [2.5, 0.32, 84, 0], [3.5, 0.32, 88, 0]],
            "chorus": [[0.5, 0.36, 90, 0], [1.5, 0.36, 94, 0], [2.5, 0.36, 90, 0], [3.5, 0.36, 94, 0]],
            "outro": [[0.5, 0.32, 78, 0], [1.5, 0.32, 80, 0], [2.5, 0.32, 78, 0], [3.5, 0.32, 80, 0]],
        },
        "arp": {
            "intro": {"step": 0.5, "dur": 0.42, "vel": 64, "seq": [0, 2, 1, 3, 2, 4, 3, 1]},
            "verse": {"step": 0.25, "dur": 0.2, "vel": 68, "seq": [0, 1, 2, 3, 2, 1, 2, 3, 0, 1, 2, 3, 4, 3, 2, 1]},
            "chorus": {"step": 0.25, "dur": 0.2, "vel": 76, "seq": [0, 2, 1, 3, 2, 4, 3, 5, 4, 3, 2, 1, 2, 3, 4, 5]},
            "break": {"step": 0.5, "dur": 0.42, "vel": 62, "seq": [0, 2, 1, 3, 2, 4, 3, 1]},
        },
        "lead": {"chorus": "hook", "break": "long", "intro": "call"},
        "sweeps": ["pad", "arp", "bass"],
        "mix": _standard_mix(target_lufs=-11.5, has_clap=True, reverb_decay=2.2, reverb_predelay=16,
                             delay_preset="Dotted eighth", delay_feedback=0.34, chorus=True),
    },
    "techno": {
        "label": "Techno", "genre": "Techno", "tempo": 132, "key": "A minor",
        "mood": "dark", "swing": 0.0, "target_lufs": -10.5,
        "description": "Relentless four-on-the-floor, rolling bass, metallic percussion and hypnotic filtered stabs.",
        "channels": [
            _ch("kick", "Kick", "gl.kick", "Punchy", 0.95, 0.0, "Drums"),
            _ch("clap", "Clap", "gl.clap", "Default", 0.54, 0.02, "Drums"),
            _ch("hat", "Hat", "gl.hat", "Closed", 0.38, -0.2, "Drums"),
            _ch("perc", "Metal Perc", "gl.hat", "Metallic", 0.34, 0.24, "Drums"),
            _ch("bass", "Bass", "gl.analog", "Rubber Bass", 0.84, 0.0, "Bass"),
            _ch("chords", "Stab", "gl.analog", "Sync Scream", 0.4, 0.1, "Music"),
            _ch("pad", "Pad", "gl.synth", "Soft Pad", 0.46, -0.1, "Music"),
            _ch("arp", "Arp", "gl.synth", "Detuned Pluck", 0.42, 0.22, "Music"),
            _ch("lead", "Lead", "gl.analog", "Glass Pluck", 0.42, -0.05, "Lead"),
        ],
        "active": {
            "intro": ["hat", "perc", "pad", "arp"],
            "verse": ["kick", "clap", "hat", "perc", "bass", "chords", "arp"],
            "chorus": ["kick", "clap", "hat", "perc", "bass", "chords", "pad", "arp", "lead"],
            "break": ["pad", "chords", "arp", "lead", "perc"],
            "outro": ["kick", "clap", "hat", "perc", "bass", "pad"],
        },
        "drums": {
            "kick": {"verse": "X...X...X...X...", "chorus": "X...X...X...X...", "outro": "X...X...X...X..."},
            "clap": {"verse": "....x.......x...", "chorus": "....X.......X...", "outro": "....x.......x..."},
            "hat": {"intro": "x.x.x.x.x.x.x.x.", "verse": "..x...x...x...x.", "chorus": "x.x.x.x.x.x.x.x.", "outro": "..x...x...x...x."},
            "perc": {"intro": "....x..x....x.x.", "verse": "....x..x....x.x.", "chorus": "..o.x..x..o.x.x.", "break": "....o..o....o.o.", "outro": "....x..x....x.x."},
        },
        "bass": {
            "verse": [[0.0, 0.22, "root"], [0.5, 0.22, "root"], [1.0, 0.22, "root"], [1.5, 0.22, "root"],
                      [2.0, 0.22, "root"], [2.5, 0.22, "root"], [3.0, 0.22, "root"], [3.5, 0.22, "oct"]],
            "chorus": [[0.0, 0.22, "root"], [0.5, 0.22, "root"], [1.0, 0.22, "root"], [1.5, 0.22, "root"],
                       [2.0, 0.22, "root"], [2.5, 0.22, "root"], [3.0, 0.22, "oct"], [3.5, 0.22, "fifth"]],
            "outro": [[0.0, 0.22, "root"], [0.5, 0.22, "root"], [1.0, 0.22, "root"], [1.5, 0.22, "root"],
                      [2.0, 0.22, "root"], [2.5, 0.22, "root"], [3.0, 0.22, "root"], [3.5, 0.22, "root"]],
        },
        "chords": {
            "intro": [[0.0, 3.8, 62, 0]], "break": [[0.0, 3.8, 66, 0]],
            "verse": [[0.0, 0.25, 82, 0], [0.75, 0.25, 86, 0], [2.5, 0.3, 88, 0]],
            "chorus": [[0.0, 0.25, 90, 0], [0.75, 0.25, 92, 0], [1.5, 0.25, 94, 0], [2.5, 0.3, 92, 0], [3.25, 0.25, 96, 0]],
            "outro": [[0.0, 3.8, 74, 0]],
        },
        "arp": {
            "intro": {"step": 0.5, "dur": 0.4, "vel": 62, "seq": [0, 2, 1, 3, 2, 4, 3, 1]},
            "verse": {"step": 0.25, "dur": 0.2, "vel": 68, "seq": [0, 1, 2, 1, 3, 2, 1, 2, 0, 1, 2, 1, 4, 3, 2, 1]},
            "chorus": {"step": 0.25, "dur": 0.2, "vel": 76, "seq": [0, 2, 3, 2, 1, 3, 4, 3, 2, 4, 5, 4, 3, 2, 1, 3]},
            "break": {"step": 0.5, "dur": 0.42, "vel": 62, "seq": [0, 2, 1, 3, 2, 4, 3, 1]},
        },
        "lead": {"chorus": "call", "break": "long", "intro": "sparse"},
        "sweeps": ["pad", "arp", "bass"],
        "mix": _standard_mix(target_lufs=-10.5, has_clap=True, kick_threshold=-12.0, kick_ratio=5.0,
                             bass_threshold=-14.0, bass_ratio=3.5, reverb_preset="Dark chamber",
                             reverb_decay=3.0, reverb_predelay=22, reverb_volume=0.5,
                             delay_preset="Tape echo", delay_feedback=0.42, delay_volume=0.55,
                             chorus=False, music_comp_threshold=-16.0, lead_comp_threshold=-19.0),
    },
    "trance": {
        "label": "Trance", "genre": "Trance", "tempo": 138, "key": "E minor",
        "mood": "uplifting", "swing": 0.0, "target_lufs": -11.0,
        "description": "Driving kick, rolling bass, lush pads, soaring supersaw lead and sparkling 16th arpeggios.",
        "channels": [
            _ch("kick", "Kick", "gl.kick", "Punchy", 0.92, 0.0, "Drums"),
            _ch("clap", "Clap", "gl.clap", "Wide", 0.58, 0.0, "Drums"),
            _ch("hat", "Hat", "gl.hat", "Closed", 0.36, -0.18, "Drums"),
            _ch("perc", "Open Hat", "gl.hat", "Open", 0.3, 0.2, "Drums"),
            _ch("bass", "Bass", "gl.analog", "Rubber Bass", 0.8, 0.0, "Bass"),
            _ch("chords", "Chords", "gl.analog", "Trance Stack", 0.5, 0.12, "Music"),
            _ch("pad", "Pad", "gl.synth", "Soft Pad", 0.54, -0.12, "Music"),
            _ch("arp", "Arp", "gl.synth", "Detuned Pluck", 0.48, 0.22, "Music"),
            _ch("lead", "Lead", "gl.synth", "Bright Saw Lead", 0.5, 0.0, "Lead"),
        ],
        "active": {
            "intro": ["hat", "perc", "pad", "arp"],
            "verse": ["kick", "clap", "hat", "perc", "bass", "chords", "pad", "arp"],
            "chorus": ["kick", "clap", "hat", "perc", "bass", "chords", "pad", "arp", "lead"],
            "break": ["pad", "chords", "arp", "lead"],
            "outro": ["kick", "clap", "hat", "perc", "bass", "chords", "pad", "arp"],
        },
        "drums": {
            "kick": {"verse": "X...X...X...X...", "chorus": "X...X...X...X...", "outro": "X...X...X...X..."},
            "clap": {"verse": "....X.......X...", "chorus": "....X.......X...", "outro": "....x.......x..."},
            "hat": {"intro": "x.x.x.x.x.x.x.x.", "verse": "..x...x...x...x.", "chorus": "x.x.x.x.x.x.x.x.", "outro": "..x...x...x...x."},
            "perc": {"intro": "..x...x...x...x.", "verse": "..x...x...x...x.", "chorus": "..x...x...x...x.", "outro": "..x...x...x...x."},
        },
        "bass": {
            "verse": [[0.5, 0.42, "root"], [1.5, 0.42, "root"], [2.5, 0.42, "root"], [3.5, 0.42, "root"]],
            "chorus": [[0.5, 0.4, "root"], [1.5, 0.4, "root"], [2.5, 0.4, "root"], [3.5, 0.4, "oct"]],
            "outro": [[0.5, 0.42, "root"], [1.5, 0.42, "root"], [2.5, 0.42, "root"], [3.5, 0.42, "root"]],
        },
        "chords": {
            "intro": [[0.0, 3.8, 66, 0]], "break": [[0.0, 3.8, 72, 0]],
            "verse": [[0.5, 0.35, 82, 0], [1.5, 0.35, 86, 0], [2.5, 0.35, 82, 0], [3.5, 0.35, 86, 0]],
            "chorus": [[0.5, 0.36, 92, 0], [1.5, 0.36, 92, 0], [2.5, 0.36, 92, 0], [3.5, 0.36, 92, 0]],
            "outro": [[0.0, 3.8, 74, 0]],
        },
        "arp": {
            "intro": {"step": 0.25, "dur": 0.2, "vel": 62, "seq": [0, 1, 2, 3, 2, 1, 2, 3, 0, 1, 2, 3, 4, 3, 2, 1]},
            "verse": {"step": 0.25, "dur": 0.2, "vel": 70, "seq": [0, 2, 4, 2, 1, 3, 5, 3, 0, 2, 4, 2, 3, 5, 4, 2]},
            "chorus": {"step": 0.25, "dur": 0.2, "vel": 78, "seq": [0, 2, 4, 5, 4, 2, 1, 3, 5, 4, 2, 1, 0, 2, 4, 6]},
            "break": {"step": 0.5, "dur": 0.42, "vel": 64, "seq": [0, 2, 1, 3, 2, 4, 3, 1]},
        },
        "lead": {"chorus": "hook", "break": "long", "intro": "call"},
        "sweeps": ["pad", "arp", "bass"],
        "mix": _standard_mix(target_lufs=-11.0, has_clap=True, reverb_preset="Hall",
                             reverb_decay=3.2, reverb_predelay=24, reverb_volume=0.6,
                             delay_preset="Dotted eighth", delay_feedback=0.36, delay_volume=0.52,
                             chorus=True, lead_comp_threshold=-17.0, music_comp_threshold=-14.0),
    },
    "synthwave": {
        "label": "Synthwave", "genre": "Synthwave", "tempo": 108, "key": "C minor",
        "mood": "uplifting", "swing": 0.04, "target_lufs": -12.0,
        "description": "Retro 80s drums, gated snare size, pulsing octave bass, analog string pads and a neon arpeggio.",
        "channels": [
            _ch("kick", "Kick", "gl.kick", "Punchy", 0.9, 0.0, "Drums"),
            _ch("snare", "Snare", "gl.snare", "Fat", 0.64, 0.0, "Drums"),
            _ch("hat", "Hat", "gl.hat", "Closed", 0.36, -0.18, "Drums"),
            _ch("bass", "Bass", "gl.synth", "Warm Bass", 0.82, 0.0, "Bass"),
            _ch("chords", "Strings", "gl.analog", "PWM Strings", 0.54, 0.14, "Music"),
            _ch("pad", "Pad", "gl.synth", "Soft Pad", 0.54, -0.14, "Music"),
            _ch("arp", "Arp", "gl.synth", "Detuned Pluck", 0.48, 0.24, "Music"),
            _ch("lead", "Lead", "gl.synth", "Bright Saw Lead", 0.5, 0.0, "Lead"),
        ],
        "active": {
            "intro": ["hat", "pad", "chords", "arp"],
            "verse": ["kick", "snare", "hat", "bass", "chords", "pad", "arp"],
            "chorus": ["kick", "snare", "hat", "bass", "chords", "pad", "arp", "lead"],
            "break": ["pad", "chords", "arp", "lead"],
            "outro": ["kick", "snare", "hat", "bass", "chords", "pad", "arp"],
        },
        "drums": {
            "kick": {"verse": "X.......X.......", "chorus": "X...X...X...X...", "outro": "X.......X......."},
            "snare": {"verse": "....X.......X...", "chorus": "....X.......X..o", "outro": "....X.......X..."},
            "hat": {"intro": "x.x.x.x.x.x.x.x.", "verse": "X.x.x.x.X.x.x.x.", "chorus": "X.x.X.x.X.x.x.xx", "outro": "x.x.x.x.x.x.x.x."},
        },
        "bass": {
            "verse": [[0.0, 0.42, "root"], [0.5, 0.42, "root"], [1.0, 0.42, "root"], [1.5, 0.42, "root"],
                      [2.0, 0.42, "root"], [2.5, 0.42, "root"], [3.0, 0.42, "root"], [3.5, 0.42, "root"]],
            "chorus": [[0.0, 0.42, "root"], [0.5, 0.42, "root"], [1.0, 0.42, "oct"], [1.5, 0.42, "root"],
                       [2.0, 0.42, "root"], [2.5, 0.42, "root"], [3.0, 0.42, "oct"], [3.5, 0.42, "root"]],
            "outro": [[0.0, 0.42, "root"], [0.5, 0.42, "root"], [1.0, 0.42, "root"], [1.5, 0.42, "root"],
                      [2.0, 0.42, "root"], [2.5, 0.42, "root"], [3.0, 0.42, "root"], [3.5, 0.42, "root"]],
        },
        "chords": {
            "intro": [[0.0, 3.8, 68, 0]], "break": [[0.0, 3.8, 70, 0]],
            "verse": [[0.0, 1.9, 80, 0], [2.0, 1.9, 82, 0]],
            "chorus": [[0.0, 1.9, 88, 0], [2.0, 1.9, 90, 0]],
            "outro": [[0.0, 3.8, 72, 0]],
        },
        "arp": {
            "intro": {"step": 0.25, "dur": 0.2, "vel": 62, "seq": [0, 1, 2, 3, 2, 1, 2, 3, 0, 1, 2, 3, 4, 3, 2, 1]},
            "verse": {"step": 0.25, "dur": 0.2, "vel": 70, "seq": [0, 2, 1, 3, 2, 4, 3, 1, 0, 2, 1, 3, 4, 3, 2, 1]},
            "chorus": {"step": 0.25, "dur": 0.2, "vel": 78, "seq": [0, 2, 4, 2, 1, 3, 5, 3, 2, 4, 6, 4, 3, 5, 4, 2]},
            "break": {"step": 0.5, "dur": 0.42, "vel": 64, "seq": [0, 2, 1, 3, 2, 4, 3, 1]},
        },
        "lead": {"chorus": "hook", "break": "long", "intro": "call"},
        "sweeps": ["pad", "arp", "bass"],
        "mix": _standard_mix(target_lufs=-12.0, has_snare=True, reverb_preset="Plate",
                             reverb_decay=2.8, reverb_predelay=20, reverb_volume=0.6,
                             delay_preset="Quarter note", delay_feedback=0.36, delay_volume=0.52,
                             chorus=True, kick_threshold=-15.0),
    },
    "lofi": {
        "label": "Lo-fi Hip-hop", "genre": "Lo-fi Hip-hop", "tempo": 84, "key": "D minor",
        "mood": "chill", "swing": 0.32, "target_lufs": -14.0,
        "description": "Dusty swung boom-bap drums, round sub bass, mellow Rhodes chords, warm pads and a sleepy pluck melody.",
        "channels": [
            _ch("kick", "Kick", "gl.kick", "Lo-fi", 0.88, 0.0, "Drums"),
            _ch("snare", "Snare", "gl.snare", "Tight", 0.58, 0.0, "Drums"),
            _ch("hat", "Hat", "gl.hat", "Soft shaker", 0.34, -0.14, "Drums"),
            _ch("perc", "Perc", "gl.hat", "Metallic", 0.28, 0.22, "Drums"),
            _ch("bass", "Bass", "gl.analog", "Fingered Bass", 0.8, 0.0, "Bass"),
            _ch("chords", "Keys", "gl.keys", "Soft", 0.58, 0.12, "Music"),
            _ch("pad", "Pad", "gl.synth", "Soft Pad", 0.44, -0.12, "Music"),
            _ch("arp", "Arp", "gl.synth", "Detuned Pluck", 0.34, 0.2, "Music"),
            _ch("lead", "Lead", "gl.analog", "Glass Pluck", 0.42, -0.06, "Lead"),
        ],
        "active": {
            "intro": ["hat", "perc", "chords", "pad", "arp"],
            "verse": ["kick", "snare", "hat", "perc", "bass", "chords", "arp"],
            "chorus": ["kick", "snare", "hat", "perc", "bass", "chords", "pad", "arp", "lead"],
            "break": ["chords", "pad", "arp", "lead"],
            "outro": ["kick", "snare", "hat", "bass", "chords", "pad", "arp"],
        },
        "drums": {
            "kick": {"verse": "X......x..X.....", "chorus": "X......x..X..x..", "outro": "X......x..X....."},
            "snare": {"verse": "....X.......X...", "chorus": "....X..o....X..o", "outro": "....X.......X..."},
            "hat": {"intro": "x.x.x.x.x.x.x.x.", "verse": "X.x.x.x.X.x.x.x.", "chorus": "X.x.x.x.X.x.x.xx", "outro": "x.x.x.x.x.x.x.x."},
            "perc": {"intro": "......x.......x.", "verse": "......x.......x.", "chorus": "......x...o...x.", "break": "......o.......o.", "outro": "......x.......x."},
        },
        "bass": {
            "verse": [[0.0, 1.2, "root"], [1.75, 0.65, "root"], [2.5, 0.9, "root"], [3.5, 0.35, "approach"]],
            "chorus": [[0.0, 1.1, "root"], [1.5, 0.55, "fifth"], [2.25, 0.6, "root"], [3.0, 0.75, "root"], [3.75, 0.2, "oct"]],
            "outro": [[0.0, 1.4, "root"], [2.0, 1.2, "root"], [3.5, 0.35, "approach"]],
        },
        "chords": {
            "intro": [[0.0, 3.8, 64, 0]], "break": [[0.0, 3.8, 68, 0]],
            "verse": [[0.0, 1.8, 78, 0], [2.25, 1.5, 74, 0]],
            "chorus": [[0.0, 1.8, 84, 0], [2.0, 1.6, 80, 0]],
            "outro": [[0.0, 1.8, 68, 0], [2.25, 1.5, 64, 0]],
        },
        "arp": {
            "intro": {"step": 0.5, "dur": 0.42, "vel": 54, "seq": [0, 2, 1, 3, 2, 4, 3, 1]},
            "verse": {"step": 0.5, "dur": 0.4, "vel": 56, "seq": [0, 2, 1, 3, 2, 4, 3, 1]},
            "chorus": {"step": 0.25, "dur": 0.2, "vel": 64, "seq": [0, 2, 1, 3, 2, 4, 3, 1, 2, 3, 1, 2, 4, 3, 2, 1]},
            "break": {"step": 0.5, "dur": 0.42, "vel": 54, "seq": [0, 2, 1, 3, 2, 4, 3, 1]},
        },
        "lead": {"chorus": "call", "break": "long", "intro": "call"},
        "sweeps": ["pad", "bass"],
        "mix": _standard_mix(target_lufs=-14.0, has_snare=True, kick_threshold=-16.0, kick_ratio=3.0,
                             kick_attack=0.015, bass_threshold=-18.0, bass_ratio=2.0,
                             music_comp_threshold=-16.0, lead_comp_threshold=-20.0,
                             reverb_preset="Room", reverb_decay=1.9, reverb_predelay=12, reverb_volume=0.42,
                             delay_preset="Tape echo", delay_feedback=0.32, delay_volume=0.4, chorus=True),
    },
    "hiphop": {
        "label": "Hip-hop / Trap", "genre": "Hip-hop", "tempo": 90, "key": "G minor",
        "mood": "dark", "swing": 0.12, "target_lufs": -10.5,
        "description": "Deep 808 kick and sub bass, snappy snare with fast hats, dark keys and an atmospheric bell pluck.",
        "channels": [
            _ch("kick", "Kick", "gl.kick", "Deep 808", 0.95, 0.0, "Drums"),
            _ch("snare", "Snare", "gl.snare", "Tight", 0.62, 0.0, "Drums"),
            _ch("hat", "Hat", "gl.hat", "Closed", 0.4, -0.12, "Drums"),
            _ch("perc", "Perc", "gl.clap", "Default", 0.5, 0.14, "Drums"),
            _ch("bass", "808 Bass", "gl.synth", "Sub Sine", 0.88, 0.0, "Bass"),
            _ch("chords", "Keys", "gl.keys", "Classic tine", 0.52, 0.12, "Music"),
            _ch("pad", "Pad", "gl.synth", "Soft Pad", 0.46, -0.12, "Music"),
            _ch("arp", "Bells", "gl.analog", "Ring Bells", 0.34, 0.22, "Music"),
            _ch("lead", "Lead", "gl.synth", "Detuned Pluck", 0.4, 0.0, "Lead"),
        ],
        "active": {
            "intro": ["hat", "pad", "chords", "arp"],
            "verse": ["kick", "snare", "hat", "perc", "bass", "chords", "arp"],
            "chorus": ["kick", "snare", "hat", "perc", "bass", "chords", "pad", "arp", "lead"],
            "break": ["chords", "pad", "arp", "lead"],
            "outro": ["kick", "snare", "hat", "bass", "chords", "pad"],
        },
        "drums": {
            "kick": {"verse": "X......x..X.....", "chorus": "X......x..X..x..", "outro": "X......x..X....."},
            "snare": {"verse": "....X.......X...", "chorus": "....X.......X..o", "outro": "....X.......X..."},
            "hat": {"intro": "x.x.x.x.x.x.x.x.", "verse": "X.x.x.xxX.x.x.x.", "chorus": "X.xxx.x.X.xxx.xx", "outro": "X.x.x.x.X.x.x.x."},
            "perc": {"intro": "................", "verse": "......x.......o.", "chorus": "....o.x.......x.", "break": "................", "outro": "......x........."},
        },
        "bass": {
            "verse": [[0.0, 0.9, "root"], [1.5, 0.55, "root"], [2.25, 0.4, "fifth"], [2.75, 0.8, "root"], [3.75, 0.25, "oct"]],
            "chorus": [[0.0, 0.85, "root"], [1.25, 0.5, "root"], [2.0, 0.65, "root"], [2.75, 0.4, "fifth"], [3.25, 0.65, "root"]],
            "outro": [[0.0, 1.2, "root"], [2.0, 1.0, "root"], [3.5, 0.35, "approach"]],
        },
        "chords": {
            "intro": [[0.0, 3.8, 62, 0]], "break": [[0.0, 3.8, 66, 0]],
            "verse": [[0.0, 1.6, 76, 0], [2.25, 1.4, 72, 0]],
            "chorus": [[0.0, 1.7, 82, 0], [2.0, 1.5, 78, 0]],
            "outro": [[0.0, 1.8, 66, 0], [2.25, 1.4, 62, 0]],
        },
        "arp": {
            "intro": {"step": 0.5, "dur": 0.42, "vel": 54, "seq": [0, 2, 1, 3, 2, 4, 3, 1]},
            "verse": {"step": 0.5, "dur": 0.42, "vel": 58, "seq": [0, 2, 4, 2, 1, 3, 5, 3]},
            "chorus": {"step": 0.25, "dur": 0.22, "vel": 66, "seq": [0, 2, 4, 2, 1, 3, 5, 3, 2, 4, 6, 4, 3, 5, 4, 2]},
            "break": {"step": 0.5, "dur": 0.42, "vel": 54, "seq": [0, 2, 4, 2, 1, 3, 5, 3]},
        },
        "lead": {"chorus": "call", "break": "long", "intro": "sparse"},
        "sweeps": ["pad", "bass"],
        "mix": _standard_mix(target_lufs=-10.5, has_snare=True, kick_threshold=-11.0, kick_ratio=5.0,
                             bass_threshold=-14.0, bass_ratio=3.5, music_comp_threshold=-16.0,
                             lead_comp_threshold=-19.0, reverb_preset="Dark chamber",
                             reverb_decay=2.6, reverb_predelay=18, reverb_volume=0.48,
                             delay_preset="Slapback", delay_feedback=0.3, delay_volume=0.42,
                             chorus=False),
    },
    "ambient": {
        "label": "Ambient", "genre": "Ambient", "tempo": 76, "key": "D major",
        "mood": "chill", "swing": 0.0, "target_lufs": -16.0,
        "description": "Slow evolving pads, wide analog chords, gentle sub bass and sparse plucked fragments in long reverb.",
        "channels": [
            _ch("kick", "Soft Kick", "gl.kick", "Deep 808", 0.6, 0.0, "Drums"),
            _ch("hat", "Shaker", "gl.hat", "Soft shaker", 0.24, -0.2, "Drums"),
            _ch("perc", "Perc", "gl.clap", "Room", 0.28, 0.2, "Drums"),
            _ch("bass", "Sub Bass", "gl.synth", "Sub Sine", 0.66, 0.0, "Bass"),
            _ch("chords", "Chords", "gl.analog", "Velvet Pad", 0.54, 0.12, "Music"),
            _ch("pad", "Pad", "gl.synth", "Soft Pad", 0.56, -0.12, "Music"),
            _ch("arp", "Arp", "gl.synth", "Detuned Pluck", 0.36, 0.22, "Music"),
            _ch("lead", "Lead", "gl.analog", "Glass Pluck", 0.38, 0.0, "Lead"),
        ],
        "active": {
            "intro": ["pad", "chords", "arp"],
            "verse": ["kick", "hat", "perc", "bass", "chords", "pad", "arp"],
            "chorus": ["kick", "hat", "perc", "bass", "chords", "pad", "arp", "lead"],
            "break": ["pad", "chords", "arp", "lead"],
            "outro": ["pad", "chords", "bass", "arp", "hat"],
        },
        "drums": {
            "kick": {"verse": "X...............", "chorus": "X.......o.......", "outro": "X..............."},
            "hat": {"intro": "....x.......x...", "verse": "....x.......x...", "chorus": "....x...o...x...", "outro": "....o.......o..."},
            "perc": {"intro": "........x.......", "verse": "........x.......", "chorus": "........x.......", "outro": "........o......."},
        },
        "bass": {
            "verse": [[0.0, 3.7, "root"]],
            "chorus": [[0.0, 3.6, "root"], [2.0, 1.7, "fifth"]],
            "outro": [[0.0, 3.7, "root"]],
        },
        "chords": {
            "intro": [[0.0, 3.8, 62, 0]], "break": [[0.0, 3.8, 64, 0]],
            "verse": [[0.0, 3.8, 72, 0]],
            "chorus": [[0.0, 3.8, 78, 0]],
            "outro": [[0.0, 3.8, 64, 0]],
        },
        "arp": {
            "intro": {"step": 1.0, "dur": 0.9, "vel": 52, "seq": [0, 2, 1, 3]},
            "verse": {"step": 1.0, "dur": 0.9, "vel": 56, "seq": [0, 2, 1, 3]},
            "chorus": {"step": 0.5, "dur": 0.42, "vel": 60, "seq": [0, 2, 1, 3, 2, 4, 3, 1]},
            "break": {"step": 1.0, "dur": 0.9, "vel": 52, "seq": [0, 2, 4, 2]},
        },
        "lead": {"chorus": "long", "break": "long", "intro": "long"},
        "sweeps": ["pad", "chords", "arp"],
        "mix": _standard_mix(target_lufs=-16.0, kick_threshold=-18.0, kick_ratio=2.0,
                             kick_attack=0.02, bass_threshold=-18.0, bass_ratio=2.0,
                             music_comp_threshold=-17.0, lead_comp_threshold=-21.0,
                             reverb_preset="Huge ambience", reverb_decay=5.5, reverb_predelay=32,
                             reverb_volume=0.72, delay_preset="Diffused wash", delay_feedback=0.42,
                             delay_volume=0.6, chorus=True, master_eq=False),
    },
    "drumandbass": {
        "label": "Drum & Bass", "genre": "Drum & Bass", "tempo": 174, "key": "B minor",
        "mood": "energetic", "swing": 0.0, "target_lufs": -10.5,
        "description": "Fast two-step breakbeat, deep rolling sub bass, atmospheric pads, filtered arps and a sharp lead.",
        "channels": [
            _ch("kick", "Kick", "gl.kick", "Punchy", 0.93, 0.0, "Drums"),
            _ch("snare", "Snare", "gl.snare", "Tight", 0.72, 0.0, "Drums"),
            _ch("hat", "Hat", "gl.hat", "Closed", 0.38, -0.16, "Drums"),
            _ch("perc", "Open Hat", "gl.hat", "Open", 0.3, 0.2, "Drums"),
            _ch("bass", "Bass", "gl.analog", "Rubber Bass", 0.86, 0.0, "Bass"),
            _ch("chords", "Chords", "gl.analog", "PWM Strings", 0.48, 0.12, "Music"),
            _ch("pad", "Pad", "gl.synth", "Soft Pad", 0.5, -0.12, "Music"),
            _ch("arp", "Arp", "gl.synth", "Detuned Pluck", 0.44, 0.22, "Music"),
            _ch("lead", "Lead", "gl.synth", "Bright Saw Lead", 0.48, 0.0, "Lead"),
        ],
        "active": {
            "intro": ["hat", "perc", "pad", "arp"],
            "verse": ["kick", "snare", "hat", "perc", "bass", "chords", "pad", "arp"],
            "chorus": ["kick", "snare", "hat", "perc", "bass", "chords", "pad", "arp", "lead"],
            "break": ["pad", "chords", "arp", "lead"],
            "outro": ["kick", "snare", "hat", "perc", "bass", "pad"],
        },
        "drums": {
            "kick": {"verse": "X.........X.....", "chorus": "X.....X...X.....", "outro": "X.........X....."},
            "snare": {"verse": "....X.......X...", "chorus": "....X..o....X..o", "outro": "....X.......X..."},
            "hat": {"intro": "x.x.x.x.x.x.x.x.", "verse": "X.x.x.x.X.x.x.x.", "chorus": "X.xxx.x.X.xxx.xx", "outro": "x.x.x.x.x.x.x.x."},
            "perc": {"intro": "..x...x...x...x.", "verse": "..x...x...x...x.", "chorus": "..x..xx...x...x.", "break": "..o...o...o...o.", "outro": "..x...x...x...x."},
        },
        "bass": {
            "verse": [[0.0, 0.8, "root"], [0.75, 0.5, "root"], [1.5, 0.55, "root"], [2.5, 0.75, "root"], [3.5, 0.4, "fifth"]],
            "chorus": [[0.0, 0.7, "root"], [0.75, 0.45, "oct"], [1.5, 0.55, "root"], [2.25, 0.5, "root"], [3.0, 0.45, "oct"], [3.5, 0.4, "fifth"]],
            "outro": [[0.0, 0.9, "root"], [1.5, 0.6, "root"], [2.5, 0.8, "root"], [3.5, 0.4, "root"]],
        },
        "chords": {
            "intro": [[0.0, 3.8, 64, 0]], "break": [[0.0, 3.8, 68, 0]],
            "verse": [[0.0, 1.9, 76, 0], [2.0, 1.9, 78, 0]],
            "chorus": [[0.0, 1.9, 84, 0], [2.0, 1.9, 86, 0]],
            "outro": [[0.0, 3.8, 68, 0]],
        },
        "arp": {
            "intro": {"step": 0.5, "dur": 0.42, "vel": 62, "seq": [0, 2, 1, 3, 2, 4, 3, 1]},
            "verse": {"step": 0.25, "dur": 0.2, "vel": 68, "seq": [0, 2, 1, 3, 2, 4, 3, 1, 0, 2, 1, 3, 4, 3, 2, 1]},
            "chorus": {"step": 0.25, "dur": 0.2, "vel": 76, "seq": [0, 2, 4, 2, 1, 3, 5, 3, 2, 4, 6, 4, 3, 5, 4, 2]},
            "break": {"step": 0.5, "dur": 0.42, "vel": 64, "seq": [0, 2, 1, 3, 2, 4, 3, 1]},
        },
        "lead": {"chorus": "hook", "break": "long", "intro": "call"},
        "sweeps": ["pad", "arp", "bass"],
        "mix": _standard_mix(target_lufs=-10.5, has_snare=True, kick_threshold=-12.0, kick_ratio=4.5,
                             bass_threshold=-14.0, bass_ratio=3.0, music_comp_threshold=-16.0,
                             lead_comp_threshold=-18.0, reverb_preset="Hall", reverb_decay=2.4,
                             reverb_predelay=15, reverb_volume=0.5, delay_preset="Dotted eighth",
                             delay_feedback=0.34, delay_volume=0.48, chorus=False),
    },
}
