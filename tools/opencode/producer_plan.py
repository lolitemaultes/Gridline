"""Turn a creative brief into an inspectable Gridline production plan.

A plan is a JSON-serialisable dict describing:

* song metadata, key and chord loop (for the chord lane)
* channels (instrument, preset, level, pan, bus)
* patterns with step-sequencer rows and piano-roll notes
* playlist clips and section markers
* automation clips with normalised point curves
* buses, return tracks, sends, master chain and loudness target

Nothing here touches a Gridline project: ``gridline_producer.py`` executes
plans through MCP tools.
"""

from __future__ import annotations

import copy
import random
import zlib
from typing import Any, Dict, List, Optional, Sequence

from producer_styles import LEAD_RHYTHMS, PROGRESSIONS, STYLES
from producer_theory import (
    chord_notes, chord_pool, chord_progression, chord_symbol, parse_chord, parse_key,
    progression_variants, steps_for_bars,
)

TEMPLATES: Dict[str, List[tuple]] = {
    "short": [
        ("intro", "Intro", 4),
        ("verse", "Verse", 4),
        ("chorus", "Chorus", 8),
        ("outro", "Outro", 4),
    ],
    "standard": [
        ("intro", "Intro", 4),
        ("verse", "Verse", 8),
        ("chorus", "Chorus", 8),
        ("break", "Break", 4),
        ("chorus", "Final Chorus", 8),
        ("outro", "Outro", 4),
    ],
    "extended": [
        ("intro", "Intro", 4),
        ("verse", "Verse", 8),
        ("chorus", "Chorus", 8),
        ("break", "Break", 4),
        ("verse", "Verse 2", 8),
        ("chorus", "Final Chorus", 8),
        ("outro", "Outro", 4),
    ],
}

LEAD_MOTIFS = [
    [0, 2, 1, 3, 2, 4, 1, 3],
    [1, 0, 2, 1, 3, 2, 4, 1],
    [2, 1, 3, 2, 4, 3, 1, 2],
    [0, 1, 2, 4, 3, 2, 1, 0],
    [3, 2, 4, 1, 3, 2, 0, 2],
]

SWEEP_VALUES = {
    "pad": {"intro": 0.24, "verse": 0.36, "chorus": 0.80, "break": 0.30, "outro": 0.50},
    "chords": {"intro": 0.26, "verse": 0.38, "chorus": 0.78, "break": 0.32, "outro": 0.48},
    "arp": {"intro": 0.30, "verse": 0.44, "chorus": 0.86, "break": 0.42, "outro": 0.54},
    "bass": {"intro": 0.28, "verse": 0.38, "chorus": 0.62, "break": 0.30, "outro": 0.46},
    "lead": {"intro": 0.40, "verse": 0.50, "chorus": 0.80, "break": 0.44, "outro": 0.50},
}


def _rng(seed: int, *parts: object) -> random.Random:
    token = "|".join(str(p) for p in parts).encode("utf-8")
    return random.Random((int(seed) * 1000003 + zlib.crc32(token)) & 0xFFFFFFFF)


def _clamp(v: float, lo: float, hi: float) -> float:
    return max(lo, min(hi, v))


def _bass_note_pitch(kind: str, root_pc: int, next_root_pc: int) -> int:
    root = 36 + root_pc
    if kind == "root":
        return root
    if kind == "oct":
        return root + 12
    if kind == "fifth":
        return root + 7
    if kind == "approach":
        if next_root_pc != root_pc:
            return 36 + next_root_pc - 1
        return root - 2
    if kind == "root_lo":
        return root - 12 if root - 12 >= 24 else root
    return root


def _bass_notes(style: Dict[str, Any], kind: str, chords: Sequence[str], bars: int) -> List[Dict[str, Any]]:
    table = style["bass"]
    events = table.get(kind) or table.get("verse") or []
    out: List[Dict[str, Any]] = []
    base_vel = 88 if float(style.get("swing", 0.0)) > 0.15 else 98
    for bar in range(bars):
        symbol = chords[bar % len(chords)]
        next_symbol = chords[(bar + 1) % len(chords)]
        root_pc, _ = parse_chord(symbol)
        next_root, _ = parse_chord(next_symbol)
        for beat, dur, note_kind in events:
            if beat >= 4:
                continue
            pitch = _bass_note_pitch(str(note_kind), root_pc, next_root)
            length = max(0.05, min(float(dur), 4.0 - float(beat) - 0.02))
            vel = _clamp(base_vel + (5 if abs(beat) < 1e-6 else 0), 40, 118)
            out.append({
                "start": round(bar * 4 + float(beat), 4),
                "length": round(length, 4),
                "pitch": int(pitch),
                "velocity": int(vel),
            })
    return out


def _chord_notes_for(style: Dict[str, Any], kind: str, chords: Sequence[str], bars: int) -> List[Dict[str, Any]]:
    table = style["chords"]
    events = table.get(kind) or table.get("verse") or []
    out: List[Dict[str, Any]] = []
    for bar in range(bars):
        symbol = chords[bar % len(chords)]
        for beat, dur, vel, voices in events:
            if beat >= 4 or vel <= 0:
                continue
            octave = 4 if float(dur) <= 0.55 else 3
            pitches = chord_notes(symbol, octave=octave, voices=4)
            if voices:
                pitches = pitches[: int(voices)]
            length = max(0.05, min(float(dur), 4.0 - float(beat) - 0.02))
            for pitch in pitches:
                out.append({
                    "start": round(bar * 4 + float(beat), 4),
                    "length": round(length, 4),
                    "pitch": int(pitch),
                    "velocity": int(_clamp(vel, 20, 120)),
                })
    return out


def _pad_notes(kind: str, chords: Sequence[str], bars: int) -> List[Dict[str, Any]]:
    vel = {"intro": 60, "verse": 64, "chorus": 76, "break": 66, "outro": 58}.get(kind, 64)
    out: List[Dict[str, Any]] = []
    for bar in range(bars):
        symbol = chords[bar % len(chords)]
        pitches = chord_notes(symbol, octave=3, voices=4)
        for i, pitch in enumerate(pitches):
            out.append({
                "start": round(bar * 4.0, 4),
                "length": 3.94,
                "pitch": int(pitch),
                "velocity": int(_clamp(vel - (4 if i == 0 else 0), 20, 110)),
            })
    return out


def _arp_notes(style: Dict[str, Any], kind: str, chords: Sequence[str], bars: int,
               pattern_key: str, seed: int) -> List[Dict[str, Any]]:
    table = style["arp"]
    cfg = table.get(kind) or table.get("verse")
    if not cfg:
        return []
    step = float(cfg["step"])
    dur = float(cfg["dur"])
    vel = float(cfg["vel"])
    seq = list(cfg["seq"])
    if pattern_key == "chorus_b":
        seq = [seq[-1]] + seq[:-1]
    out: List[Dict[str, Any]] = []
    for bar in range(bars):
        symbol = chords[bar % len(chords)]
        pool = chord_pool(symbol, octave=4)
        i = 0
        beat = 0.0
        while beat < 4.0 - 1e-9:
            idx = seq[i % len(seq)] % len(pool)
            pitch = pool[idx]
            accent = 8 if abs(beat - round(beat)) < 1e-6 else (3 if abs(beat * 2 - round(beat * 2)) < 1e-6 else -4)
            length = max(0.05, min(dur, 4.0 - beat - 0.01))
            out.append({
                "start": round(bar * 4 + beat, 4),
                "length": round(length, 4),
                "pitch": int(pitch),
                "velocity": int(_clamp(vel + accent, 36, 118)),
            })
            beat = round(beat + step, 6)
            i += 1
    return out


def _lead_notes(style: Dict[str, Any], kind: str, chords: Sequence[str], bars: int,
                pattern_key: str, seed: int) -> List[Dict[str, Any]]:
    table = style["lead"]
    rhythm_name = table.get(kind) or table.get("chorus") or "hook"
    if rhythm_name not in LEAD_RHYTHMS:
        rhythm_name = "hook"
    if pattern_key == "chorus_b":
        rhythm_name = "riff" if "riff" in LEAD_RHYTHMS else rhythm_name
    rhythm = LEAD_RHYTHMS[rhythm_name]
    rng = _rng(seed, "lead", pattern_key)
    motif = LEAD_MOTIFS[rng.randrange(len(LEAD_MOTIFS))]
    base_vel = {"intro": 86, "verse": 92, "chorus": 102, "break": 82, "outro": 86}.get(kind, 94)
    out: List[Dict[str, Any]] = []
    event_i = 0
    for bar in range(bars):
        symbol = chords[bar % len(chords)]
        pool = chord_pool(symbol, octave=4)
        for beat, dur in rhythm:
            if beat >= 4:
                continue
            idx = motif[event_i % len(motif)] % len(pool)
            pitch = pool[idx]
            length = max(0.05, min(float(dur), 4.0 - float(beat) - 0.02))
            vel = _clamp(base_vel + (6 if abs(beat) < 1e-6 else 0), 30, 120)
            out.append({
                "start": round(bar * 4 + float(beat), 4),
                "length": round(length, 4),
                "pitch": int(pitch),
                "velocity": int(vel),
            })
            event_i += 1
    return out


def _sweep_points(sections: Sequence[Dict[str, Any]], role: str, total_beats: float) -> List[Dict[str, float]]:
    values = SWEEP_VALUES.get(role, SWEEP_VALUES["pad"])
    points: List[Dict[str, float]] = []
    for section in sections:
        pos = float(section["startBeat"])
        val = float(values.get(section["kind"], 0.5))
        if points and abs(points[-1]["position"] - pos) < 1e-6:
            points[-1]["value"] = val
        else:
            points.append({"position": round(pos, 4), "value": val})
    last_val = points[-1]["value"] if points else 0.5
    points.append({"position": round(total_beats, 4), "value": last_val})
    return points


def build_plan(
    *,
    style: str = "house",
    title: str = "Untitled",
    key: Optional[str] = None,
    tempo: Optional[float] = None,
    mood: Optional[str] = None,
    template: str = "standard",
    target_lufs: Optional[float] = None,
    seed: int = 0,
    author: str = "",
    swing: Optional[float] = None,
) -> Dict[str, Any]:
    if style not in STYLES:
        raise ValueError(f"unknown style {style!r}; choices: {', '.join(STYLES)}")
    if template not in TEMPLATES:
        raise ValueError(f"unknown template {template!r}; choices: {', '.join(TEMPLATES)}")
    profile = STYLES[style]
    key_text = key or profile["key"]
    parsed_key = parse_key(key_text)
    family = str(parsed_key["family"])
    mood_name = (mood or profile["mood"]).lower()
    if mood_name not in PROGRESSIONS[family]:
        raise ValueError(f"unknown mood {mood_name!r}; choices: {', '.join(PROGRESSIONS[family])}")
    if tempo is None:
        tempo = float(profile["tempo"])
    if target_lufs is None:
        target_lufs = float(profile["target_lufs"])
    if swing is None:
        swing = float(profile.get("swing", 0.0))

    rng = _rng(seed, style, title, "progression")
    options = PROGRESSIONS[family][mood_name]
    prog_steps = options[rng.randrange(len(options))]
    chords = chord_progression(parsed_key, prog_steps)
    variants = progression_variants(parsed_key, chords)

    sections: List[Dict[str, Any]] = []
    seen_kinds: Dict[str, int] = {}
    pattern_keys: List[str] = []
    bar = 0
    for base_kind, name, bars in TEMPLATES[template]:
        occurrence = seen_kinds.get(base_kind, 0)
        seen_kinds[base_kind] = occurrence + 1
        if base_kind == "chorus" and occurrence > 0:
            pattern_key = "chorus_b"
        else:
            pattern_key = base_kind
        if pattern_key not in pattern_keys:
            pattern_keys.append(pattern_key)
        sections.append({
            "kind": base_kind,
            "pattern": pattern_key,
            "name": name,
            "bars": int(bars),
            "startBar": bar,
            "startBeat": bar * 4,
            "lengthBeats": int(bars) * 4,
        })
        bar += int(bars)
    total_bars = bar
    total_beats = total_bars * 4
    pattern_track = {pk: i + 1 for i, pk in enumerate(pattern_keys)}

    channel_roles = [c["role"] for c in profile["channels"]]
    pattern_bars = 4
    patterns: List[Dict[str, Any]] = []
    for pattern_key in pattern_keys:
        base_kind = "chorus" if pattern_key == "chorus_b" else pattern_key
        active = [r for r in profile["active"].get(base_kind, []) if r in channel_roles]
        chord_loop = variants["verse"] if base_kind in ("verse", "intro", "outro") else variants[base_kind]
        steps: Dict[str, List[int]] = {}
        notes: Dict[str, List[Dict[str, Any]]] = {}
        humanize = 6 if float(swing) > 0.12 else 0
        for role in active:
            if role in profile["drums"] and role in channel_roles:
                table = profile["drums"][role]
                text = table.get(base_kind) or table.get("verse") or table.get("intro") or ""
                prng = _rng(seed, pattern_key, role)
                steps[role] = steps_for_bars(text, pattern_bars, 16, prng, humanize)
            elif role == "bass":
                notes[role] = _bass_notes(profile, base_kind, chord_loop, pattern_bars)
            elif role == "chords":
                notes[role] = _chord_notes_for(profile, base_kind, chord_loop, pattern_bars)
            elif role == "pad":
                notes[role] = _pad_notes(base_kind, chord_loop, pattern_bars)
            elif role == "arp":
                notes[role] = _arp_notes(profile, base_kind, chord_loop, pattern_bars, pattern_key, seed)
            elif role == "lead":
                notes[role] = _lead_notes(profile, base_kind, chord_loop, pattern_bars, pattern_key, seed)
        patterns.append({
            "key": pattern_key,
            "name": pattern_key.replace("_", " ").title(),
            "kind": base_kind,
            "bars": pattern_bars,
            "stepsPerBar": 16,
            "track": pattern_track[pattern_key],
            "steps": steps,
            "notes": notes,
        })

    # Chord lane: one chord per bar across the whole arrangement.
    chord_lane: List[Dict[str, Any]] = []
    for section in sections:
        base_kind = section["kind"]
        loop = variants[base_kind] if base_kind in variants else variants["verse"]
        for i in range(int(section["bars"])):
            chord_lane.append({
                "symbol": loop[i % len(loop)],
                "start": int(section["startBeat"]) + i * 4,
                "length": 4,
            })

    clips: List[Dict[str, Any]] = []
    for section in sections:
        clips.append({
            "pattern": section["pattern"],
            "track": int(pattern_track[section["pattern"]]),
            "start": int(section["startBeat"]),
            "length": int(section["lengthBeats"]),
            "loop": True,
        })

    markers = [{
        "position": int(section["startBeat"]),
        "name": section["name"],
    } for section in sections]

    automation: List[Dict[str, Any]] = []
    auto_track = len(pattern_keys) + 4
    channels_by_role = {c["role"]: c for c in profile["channels"]}
    for idx, role in enumerate(profile.get("sweeps", [])):
        ch = channels_by_role.get(role)
        if not ch or ch["plugin"] not in ("gl.analog", "gl.synth"):
            continue
        points = _sweep_points(sections, role, total_beats)
        automation.append({
            "name": f"{ch['name']} Filter",
            "target": {"role": role},
            "param": "Cutoff",
            "start": 0,
            "length": total_beats,
            "track": auto_track + idx,
            "points": points,
        })
    outro = next((s for s in sections if s["kind"] == "outro"), None)
    if outro is not None:
        length = float(outro["lengthBeats"])
        automation.append({
            "name": "Master Fade Out",
            "target": {"mixer": "master"},
            "param": "volume",
            "start": int(outro["startBeat"]),
            "length": int(outro["lengthBeats"]),
            "track": auto_track + len(automation),
            "points": [
                {"position": 0.0, "value": 0.64},
                {"position": round(length * 0.5, 2), "value": 0.64},
                {"position": round(length, 2), "value": 0.0},
            ],
        })

    mix = copy.deepcopy(profile["mix"])
    mix["target_lufs"] = float(target_lufs)
    mix.setdefault("auto_gain", True)

    channels = copy.deepcopy(profile["channels"])
    return {
        "format": "gridline-producer-plan/1",
        "style": style,
        "styleLabel": profile["label"],
        "description": profile["description"],
        "template": template,
        "seed": int(seed),
        "song": {
            "title": title,
            "author": author,
            "genre": profile["genre"],
            "tempo": float(tempo),
            "key": str(parsed_key["name"]),
            "mode": str(parsed_key["mode"]),
            "mood": mood_name,
            "swing": float(swing),
            "timeSignature": "4/4",
            "bars": total_bars,
            "beats": total_beats,
            "targetLufs": float(target_lufs),
            "comments": f"Created with the OpenCode producer workflow ({style}, {template}).",
        },
        "theory": {
            "key": str(parsed_key["name"]),
            "tonic": int(parsed_key["tonic"]),
            "mode": str(parsed_key["mode"]),
            "family": family,
            "progression": list(chords),
            "progressions": variants,
        },
        "channels": channels,
        "patterns": patterns,
        "chordLane": chord_lane,
        "arrangement": {
            "clips": clips,
            "markers": markers,
            "sections": sections,
        },
        "automation": automation,
        "mix": mix,
    }


def classify_channel_role(name: str, plugin: str = "") -> str:
    """Guess a mix bus role from a channel name / instrument for ``mix``."""
    n = name.lower()
    if any(w in n for w in ("kick", "snare", "clap", "hat", "cymbal", "rim", "tom", "perc", "drum", "shaker", "break")):
        return "drums"
    if any(w in n for w in ("bass", "sub", "808")):
        return "bass"
    if any(w in n for w in ("lead", "solo", "arp", "pluck", "melody", "bell", "stab")):
        return "lead"
    if any(w in n for w in ("chord", "pad", "key", "piano", "rhodes", "string", "synth", "organ", "gtr", "guitar", "vox", "vocal")):
        return "music"
    if plugin in ("gl.kick", "gl.snare", "gl.clap", "gl.hat", "gl.drumkit"):
        return "drums"
    return "music"


def validate_plan(plan: Dict[str, Any]) -> List[str]:
    """Return a list of problems; empty means the plan is internally coherent."""
    problems: List[str] = []
    channels = plan.get("channels") or []
    roles = [c.get("role") for c in channels]
    names = [c.get("name") for c in channels]
    if len(set(roles)) != len(roles):
        problems.append("duplicate channel roles")
    if len(set(names)) != len(names):
        problems.append("duplicate channel names")
    buses = {b["name"] for b in plan.get("mix", {}).get("buses", [])}
    for ch in channels:
        if ch.get("bus") and ch["bus"] not in buses:
            problems.append(f"channel {ch.get('name')} routes to unknown bus {ch.get('bus')}")
    roleset = set(roles)
    for pattern in plan.get("patterns", []):
        for role in list(pattern.get("steps", {}).keys()) + list(pattern.get("notes", {}).keys()):
            if role not in roleset:
                problems.append(f"pattern {pattern.get('name')} writes missing role {role}")
        for role, step_list in pattern.get("steps", {}).items():
            expected = int(pattern.get("bars", 1)) * int(pattern.get("stepsPerBar", 16))
            if len(step_list) != expected:
                problems.append(f"pattern {pattern.get('name')} {role} has {len(step_list)} steps, expected {expected}")
        for role, note_list in pattern.get("notes", {}).items():
            for note in note_list:
                if not (0 <= int(note.get("pitch", -1)) <= 127):
                    problems.append(f"pattern {pattern.get('name')} {role} has invalid pitch {note.get('pitch')}")
                if float(note.get("length", 0)) <= 0:
                    problems.append(f"pattern {pattern.get('name')} {role} has non-positive note length")
    mix = plan.get("mix", {})
    for send in mix.get("sends", []):
        frm = send.get("from")
        if frm and frm not in buses:
            problems.append(f"send from unknown bus {frm}")
        if send.get("from_role") and send["from_role"] not in roleset:
            problems.append(f"send from unknown role {send.get('from_role')}")
        if send.get("to") not in buses:
            problems.append(f"send to unknown bus {send.get('to')}")
    for auto in plan.get("automation", []):
        target = auto.get("target", {})
        if "role" in target and target["role"] not in roleset:
            problems.append(f"automation {auto.get('name')} targets missing role {target['role']}")
        points = auto.get("points", [])
        if len(points) < 1:
            problems.append(f"automation {auto.get('name')} has no points")
        last = -1e9
        for pt in points:
            if pt["position"] < last:
                problems.append(f"automation {auto.get('name')} points are out of order")
                break
            if not (0.0 <= pt["value"] <= 1.0):
                problems.append(f"automation {auto.get('name')} value {pt['value']} outside 0..1")
            last = pt["position"]
    if not plan.get("patterns"):
        problems.append("plan has no patterns")
    return problems


def plan_summary(plan: Dict[str, Any]) -> str:
    song = plan["song"]
    lines = [
        f"{song['title']}  [{plan['styleLabel']}]  {song['tempo']:.1f} BPM  {song['key']}  {song['bars']} bars",
        f"  mood={song['mood']} template={plan['template']} target={song['targetLufs']:.1f} LUFS swing={song['swing']:.2f} seed={plan['seed']}",
        f"  progression: {' | '.join(plan['theory']['progression'])}",
        f"  channels ({len(plan['channels'])}): " + ", ".join(
            f"{c['name']}={c['plugin']}:{c.get('preset','')}" for c in plan["channels"]),
        "  patterns: " + ", ".join(
            f"{p['name']} ({p['bars']} bars, {len(p['notes'])} melodic/{len(p['steps'])} drum rows)" for p in plan["patterns"]),
        "  sections: " + ", ".join(
            f"{s['name']} {s['startBar']}..{s['startBar'] + s['bars']} [{s['kind']}]"
            for s in plan["arrangement"]["sections"]),
        f"  clips: {len(plan['arrangement']['clips'])}  markers: {len(plan['arrangement']['markers'])}  chord lane: {len(plan['chordLane'])}",
        f"  automation ({len(plan['automation'])}): " + ", ".join(a["name"] for a in plan["automation"]),
        "  mix buses: " + ", ".join(
            b["name"] + ("*" if b.get("return") else "") + f" ({len(b.get('effects', []))} fx)"
            for b in plan["mix"]["buses"]),
        "  master: " + ", ".join(fx["type"] for fx in plan["mix"]["master"]["effects"]),
    ]
    return "\n".join(lines)
