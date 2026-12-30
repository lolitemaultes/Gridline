"""Execution engine: apply production plans to Gridline through MCP.

The engine works identically against a headless ``gridline mcp <project>``
server and the running app via ``--attach``.  It is deliberately built from
small, explicit MCP tool calls (no screen scraping, no Lua required), so it
also works with the already-running app even when its binary predates newer
scripting fixes.
"""

from __future__ import annotations

import copy
import json
import os
import shutil
import time
from collections import Counter
from typing import Any, Dict, List, Optional, Sequence, Tuple

from gridline_mcp import McpClient, find_gridline, is_error, unwrap
from producer_plan import classify_channel_role, validate_plan
from producer_styles import STYLES


class ProducerError(RuntimeError):
    """A workflow-level failure with a readable message."""


def _brief(obj: Any, limit: int = 300) -> str:
    if isinstance(obj, str):
        return obj[:limit]
    try:
        return json.dumps(obj, ensure_ascii=False)[:limit]
    except Exception:
        return str(obj)[:limit]


class Session:
    """One persistent MCP session with readable errors and call counting."""

    def __init__(
        self,
        project: Optional[str] = None,
        *,
        attach: bool = False,
        endpoint: Optional[str] = None,
        export_dir: Optional[str] = None,
        gridline: Optional[str] = None,
        read_only: bool = False,
        backup: bool = False,
        verbose: bool = False,
        log=None,
    ):
        self.log = log or (lambda _msg: None)
        self.verbose = verbose
        self.attach = attach
        self.export_dir = export_dir
        self.project_path: Optional[str] = None
        self.backup_path: Optional[str] = None
        self.call_count = 0
        if attach:
            server_args = ["--attach"] + (["--endpoint", endpoint] if endpoint else [])
        else:
            if not project:
                raise ProducerError("a project path is required unless --attach is used")
            server_args = [project]
            self.project_path = project
            if export_dir:
                server_args += ["--export-dir", export_dir]
            if read_only:
                server_args.append("--read-only")
            if backup and os.path.exists(project):
                stamp = time.strftime("%Y%m%d-%H%M%S")
                self.backup_path = f"{project}.bak-{stamp}"
                shutil.copy2(project, self.backup_path)
                self.log(f"backup: {self.backup_path}")
        self.client = McpClient(find_gridline(gridline), server_args, verbose=verbose)

    def _rpc(self, tool: str, arguments: Optional[Dict[str, Any]]):
        """One tools/call with retry/backoff when Gridline's MCP rate limiter fires."""
        args = arguments or {}
        for attempt in range(40):
            try:
                return self.client.call(tool, args)
            except RuntimeError as exc:
                if "Rate limit" in str(exc) and attempt < 39:
                    time.sleep(0.12)
                    continue
                raise
        raise ProducerError(f"{tool}: rate limit retries exhausted")

    def call(self, tool: str, arguments: Optional[Dict[str, Any]] = None, *, optional: bool = False):
        self.call_count += 1
        try:
            result = self._rpc(tool, arguments)
        except RuntimeError as exc:
            if optional:
                return None
            raise ProducerError(f"{tool}: {exc}") from None
        if is_error(result):
            payload = unwrap(result)
            if optional:
                return None
            raise ProducerError(f"{tool} failed: {_brief(payload)}")
        if self.verbose:
            self.log(f"  ✓ {tool}")
        return unwrap(result)

    def try_call(self, tool: str, arguments: Optional[Dict[str, Any]] = None) -> Tuple[bool, Any]:
        self.call_count += 1
        try:
            result = self._rpc(tool, arguments)
        except RuntimeError as exc:
            return False, str(exc)
        if is_error(result):
            return False, unwrap(result)
        return True, unwrap(result)

    def close(self) -> None:
        try:
            self.client.close()
        except Exception:
            pass

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()
        return False


# ---------------------------------------------------------------------------
# Analysis


def _bar_of(position_beats: float) -> int:
    return int(float(position_beats) // 4) + 1


def _suggest_styles(song: Dict[str, Any], channels: Sequence[Dict[str, Any]]) -> List[Dict[str, Any]]:
    tempo = float(song.get("tempo") or 0.0)
    genre = str(song.get("genre") or "").lower()
    title = str(song.get("title") or "").lower()
    channel_names = " ".join(str(c.get("name", "")).lower() for c in channels)
    scored = []
    for sid, prof in STYLES.items():
        score = 0.0
        reasons = []
        diff = abs(tempo - float(prof["tempo"]))
        if diff <= 4:
            score += 3.0
            reasons.append(f"tempo {tempo:.0f} BPM is bang on ({prof['tempo']} BPM)")
        elif diff <= 12:
            score += 2.0
            reasons.append(f"tempo {tempo:.0f} BPM is close to {prof['tempo']} BPM")
        elif diff <= 25:
            score += 0.8
            reasons.append(f"tempo is within range of {prof['tempo']} BPM")
        label = str(prof["label"]).lower()
        genre_words = [w for w in ("house", "techno", "trance", "synthwave", "lofi", "lo-fi", "hip-hop", "hip hop", "trap", "ambient", "drum", "dnb", "bass") if w in label]
        if genre and any(w in genre for w in genre_words):
            score += 4.0
            reasons.append(f"genre '{song.get('genre')}' matches")
        elif genre and (sid in genre or sid.replace("and", " ") in genre):
            score += 3.0
            reasons.append(f"genre '{song.get('genre')}' matches")
        if sid in title:
            score += 1.5
            reasons.append("title hints at the style")
        hints = {
            "ambient": ("pad", "texture", "atmos", "drone"),
            "hiphop": ("808", "trap", "beat"),
            "drumandbass": ("break", "jungle", "amen"),
            "lofi": ("chill", "rain", "dust"),
        }
        for hint in hints.get(sid, ()):
            if hint in title or hint in channel_names:
                score += 0.7
                break
        if score > 0:
            scored.append({"style": sid, "label": prof["label"], "score": round(score, 2), "reasons": reasons})
    scored.sort(key=lambda r: (-r["score"], r["style"]))
    return scored[:3]


def analyze_project(session: Session, *, measure: bool = True) -> Dict[str, Any]:
    song = session.call("get_song")
    channels_res = session.call("list_channels")
    channels = channels_res.get("channels", []) if isinstance(channels_res, dict) else []
    patterns = session.call("list_patterns").get("patterns", [])
    playlist = session.call("get_playlist")
    mixer = session.call("get_mixer")
    automation = session.call("get_automation").get("automation", [])
    markers = session.call("get_markers").get("markers", [])
    chord_lane = session.call("chord_lane", {"action": "list"})
    counts = song.get("counts", {})

    loudness = None
    if measure and counts.get("clips", 0) > 0 and float(song.get("lengthBars") or 0) > 0:
        ok, res = session.try_call("analyze_loudness", {"wait": True})
        if ok and isinstance(res, dict):
            loudness = res

    clips = playlist.get("clips", [])
    pattern_clips = [c for c in clips if c.get("kind") == "pattern"]
    auto_clips = [c for c in clips if c.get("kind") == "automation"]
    sections = []
    for marker in sorted(markers, key=lambda m: float(m.get("position", 0))):
        sections.append({
            "name": marker.get("name", ""),
            "position": marker.get("position", 0),
            "bar": _bar_of(marker.get("position", 0)),
            "timeSignature": marker.get("timeSignature") or marker.get("signature"),
        })
    structure = []
    for clip in sorted(pattern_clips, key=lambda c: (float(c.get("start", 0)), int(c.get("track", 0)))):
        structure.append({
            "clip": clip.get("clip"),
            "pattern": clip.get("pattern"),
            "name": clip.get("name"),
            "track": clip.get("track"),
            "start": clip.get("start"),
            "startBar": _bar_of(clip.get("start", 0)),
            "length": clip.get("length"),
            "muted": clip.get("muted", False),
        })

    mixer_tracks = mixer.get("tracks", [])
    inserts = []
    for tr in mixer_tracks:
        if int(tr.get("mixer", 0)) == 0:
            continue
        used = int(tr.get("channels") and len(tr.get("channels", [])) or 0) > 0 or bool(tr.get("effects")) or bool(tr.get("sends"))
        if used and (tr.get("channels") or tr.get("effects") or any(s.get("to") != 0 for s in tr.get("sends", []))):
            inserts.append({
                "mixer": tr.get("mixer"),
                "name": tr.get("name"),
                "volume": tr.get("volume"),
                "pan": tr.get("pan"),
                "channels": tr.get("channels", []),
                "effects": [fx.get("plugin") for fx in tr.get("effects", [])],
                "sends": tr.get("sends", []),
            })
    master = next((tr for tr in mixer_tracks if int(tr.get("mixer", 0)) == 0), {})

    chords = chord_lane.get("chords", [])
    keys = chord_lane.get("keys", [])
    progression = []
    for chord in chords:
        progression.append({
            "symbol": chord.get("symbol"),
            "start": chord.get("start"),
            "length": chord.get("length"),
            "bar": _bar_of(chord.get("start", 0)),
        })

    observations: List[str] = []
    ch_names = [str(c.get("name", "")).lower() for c in channels]
    if not channels:
        observations.append("The project has no channels yet; there is nothing arranged to play or render.")
    else:
        has_bass = any(any(w in n for w in ("bass", "sub", "808")) for n in ch_names)
        has_chords = any(any(w in n for w in ("chord", "pad", "key", "piano", "string", "organ")) for n in ch_names)
        has_drums = any(any(w in n for w in ("kick", "snare", "clap", "hat", "drum", "perc")) for n in ch_names)
        if not has_bass:
            observations.append("No dedicated bass/sub channel was detected; the low end may feel thin.")
        if not has_chords:
            observations.append("No chord/pad/keys channel was detected; harmony is implied only by individual notes.")
        if not has_drums:
            observations.append("No drum/percussion channels detected; rhythm relies on melodic parts.")
    if not pattern_clips:
        observations.append("The playlist is empty; patterns exist but no clips are arranged.")
    if not markers:
        observations.append("No section markers; structure is not labelled in the timeline.")
    if not chords:
        observations.append("The chord lane is empty; chord-aware tools (Autox, chord tones) have no harmonic guide.")
    if not keys:
        observations.append("No key set in the key track; pitch-aware composing tools will guess.")
    fx_types = [fx.get("plugin") for tr in mixer_tracks for fx in tr.get("effects", [])]
    if channels and not fx_types:
        observations.append("No effects are loaded in the mixer; the mix is raw.")
    if channels and "gl.limiter" not in fx_types:
        observations.append("Master has no limiter; watch peaks before exporting.")
    if not automation:
        observations.append("No automation clips; the arrangement is static.")
    if structure:
        starts = sorted(set(c["start"] for c in structure))
        if len(starts) == 1:
            observations.append("Only one clip region starts on the playlist; the arrangement may be a single loop.")
    observed_names = set(ch_names)
    suggestions = _suggest_styles(song, channels)

    return {
        "mode": "live-app" if song.get("appConnected") else "headless",
        "projectFile": song.get("projectFile", ""),
        "modified": bool(song.get("modified", False)),
        "editsAllowed": bool(song.get("editsAllowed", True)),
        "song": {
            "title": song.get("title", ""),
            "author": song.get("author", ""),
            "genre": song.get("genre", ""),
            "tempo": song.get("tempo"),
            "timeSignature": song.get("timeSignature"),
            "swing": song.get("swing", 0),
            "swingFeel": song.get("swingFeel", ""),
            "lengthBars": song.get("lengthBars", 0),
            "lengthBeats": song.get("lengthBeats", 0),
            "lengthSeconds": song.get("lengthSeconds", 0),
            "masterPitch": song.get("masterPitch", 0),
            "counts": counts,
        },
        "harmony": {
            "key": str(keys[0].get("name")) if keys else None,
            "keys": keys,
            "chords": progression,
            "progression": [c["symbol"] for c in progression],
        },
        "sections": sections,
        "structure": structure,
        "channels": channels,
        "patterns": patterns,
        "mixer": {
            "master": {
                "volume": master.get("volume"),
                "pan": master.get("pan"),
                "effects": master.get("effects", []),
            },
            "inserts": inserts,
            "insertCount": counts.get("mixerTracks", 0),
            "totalClips": playlist.get("totalClips", len(clips)),
            "automationClipsInPlaylist": len(auto_clips),
        },
        "automation": automation,
        "markers": markers,
        "loudness": loudness,
        "observations": observations,
        "suggestions": suggestions,
    }


def format_analysis(report: Dict[str, Any]) -> str:
    song = report["song"]
    lines = []
    where = "live app" if report["mode"] == "live-app" else "headless"
    file_part = report.get("projectFile") or "untitled"
    mod = " (modified)" if report.get("modified") else ""
    lines.append(f"PROJECT  {song['title'] or '(untitled)'}  —  {where}, {file_part}{mod}")
    lines.append(
        f"  {song['tempo']} BPM  {song['timeSignature']}  {song['lengthBars']} bars / {song['lengthSeconds']} s  "
        f"swing {song['swing']}{' (' + song['swingFeel'] + ')' if song.get('swingFeel') else ''}"
    )
    meta = ", ".join(x for x in (song.get("genre"), song.get("author")) if x)
    if meta:
        lines.append(f"  {meta}")
    counts = song.get("counts", {})
    lines.append(
        "  counts: " + ", ".join(f"{k}={v}" for k, v in counts.items())
    )
    harm = report["harmony"]
    if harm["key"] or harm["progression"]:
        lines.append(f"HARMONY  key: {harm['key'] or '(none)'}")
        if harm["progression"]:
            lines.append("  chords: " + " | ".join(harm["progression"][:32]) + (" ..." if len(harm["progression"]) > 32 else ""))
    elif report["sections"] or report["structure"]:
        lines.append("HARMONY  (no key or chords in the chord lane)")
    if report["sections"]:
        lines.append("SECTIONS")
        for sec in report["sections"]:
            lines.append(f"  bar {sec['bar']:>3} (beat {sec['position']}): {sec['name']}")
    if report["structure"]:
        lines.append(f"PLAYLIST  {len(report['structure'])} pattern clip(s)")
        by_track: Dict[Any, List[Dict[str, Any]]] = {}
        for entry in report["structure"]:
            by_track.setdefault(entry["track"], []).append(entry)
        for track in sorted(by_track, key=lambda t: (t is None, t)):
            parts = [f"{e['name']} @ bar {e['startBar']} ({e['length']} beats)" for e in by_track[track]]
            lines.append(f"  track {track}: " + "; ".join(parts))
    if report["channels"]:
        lines.append(f"CHANNELS ({len(report['channels'])})")
        for ch in report["channels"]:
            flags = []
            if ch.get("muted"):
                flags.append("muted")
            if int(ch.get("mixer", 0) or 0) != 0:
                flags.append(f"-> mixer {ch.get('mixer')}")
            lines.append(
                f"  {ch.get('channel'):>2}. {ch.get('name'):<14} {ch.get('plugin'):<10} "
                f"vol {ch.get('volume')} pan {ch.get('pan'):>4} notes {ch.get('notes', 0)}"
                + (" [" + ", ".join(flags) + "]" if flags else "")
            )
    if report["patterns"]:
        lines.append(f"PATTERNS ({len(report['patterns'])})")
        for pat in report["patterns"]:
            used = pat.get("channels", [])
            lines.append(f"  {pat.get('pattern'):>2}. {pat.get('name'):<14} {pat.get('bars')} bars, {pat.get('stepsPerBar')} steps/bar, {len(used)} active channel(s)")
    mix = report["mixer"]
    master_fx = [fx.get("plugin") for fx in mix["master"].get("effects", [])]
    lines.append(f"MIXER  master vol {mix['master'].get('volume')}  effects: {', '.join(master_fx) or '(none)'}")
    for tr in mix["inserts"]:
        sends = [f"->{s.get('to')}@{s.get('level')}" for s in tr.get("sends", []) if s.get("to") != 0]
        lines.append(
            f"  insert {tr['mixer']:>2} {tr['name']:<12} vol {tr['volume']} pan {tr['pan']} "
            f"channels {tr['channels']} fx {tr['effects'] or '-'}"
            + (" sends " + ", ".join(sends) if sends else "")
        )
    if report["automation"]:
        lines.append(f"AUTOMATION ({len(report['automation'])})")
        for auto in report["automation"]:
            lines.append(f"  {auto.get('name')} -> {auto.get('target')} ({auto.get('pointCount')} pts, {auto.get('placements')} placement(s))")
    if report.get("loudness"):
        lo = report["loudness"]
        lines.append(
            f"LOUDNESS  {lo.get('lufs')} LUFS  peak {lo.get('peakDb')} dBFS  rms {lo.get('rmsDb')} dB  "
            f"{lo.get('seconds')} s  clipped {lo.get('clippedSamples')}"
            + ("  [SILENT]" if lo.get("silent") else "")
        )
    if report["observations"]:
        lines.append("OBSERVATIONS")
        for note in report["observations"]:
            lines.append("  - " + note)
    if report["suggestions"]:
        lines.append("STYLE SUGGESTIONS")
        for sug in report["suggestions"]:
            lines.append(f"  - {sug['label']} ({sug['style']}): " + "; ".join(sug["reasons"]))
    return "\n".join(lines)


# ---------------------------------------------------------------------------
# Mixing helpers


def _apply_mix(session: Session, mix: Dict[str, Any], targets: Sequence[Dict[str, Any]],
               log) -> Dict[str, Any]:
    """Create buses, route channels, load effects/sends and master chain."""
    bus_ids: Dict[str, int] = {}
    bus_slots: Dict[str, List[str]] = {}
    for bus in mix.get("buses", []):
        name = bus["name"]
        if name in bus_ids:
            continue
        res = session.call("add_mixer_track", {"name": name})
        mid = res.get("mixer") if isinstance(res, dict) else None
        if mid is None:
            raise ProducerError(f"add_mixer_track returned no mixer id for {name}")
        bus_ids[name] = int(mid)
        session.call("edit_mixer_track", {
            "mixer": int(mid),
            "volume": float(bus.get("volume", 0.8)),
            "pan": float(bus.get("pan", 0.0)),
        })
        loaded: List[str] = []
        for idx, fx in enumerate(bus.get("effects", []), start=1):
            args: Dict[str, Any] = {"mixer": int(mid), "plugin": fx["type"], "slot": idx}
            if fx.get("preset"):
                args["preset"] = fx["preset"]
            res = session.call("add_plugin", args)
            slot = int(res.get("slot", idx)) if isinstance(res, dict) else idx
            for pname, pval in (fx.get("params") or {}).items():
                session.call("set_parameter", {
                    "mixer": int(mid), "slot": slot, "param": pname, "value": pval,
                })
            loaded.append(fx["type"])
        bus_slots[name] = loaded
        log(f"  bus {name}: mixer {mid}, effects {', '.join(loaded) or '-'}")

    # Route channels to their buses.
    target_by_role: Dict[str, str] = {}
    for target in targets:
        bus_name = target.get("bus")
        if bus_name not in bus_ids:
            raise ProducerError(f"channel {target.get('name', target['channel_id'])} routes to missing bus {bus_name}")
        session.call("edit_channel", {"channel": int(target["channel_id"]), "mixer": bus_ids[bus_name]})
        if target.get("role"):
            target_by_role[str(target["role"])] = bus_name

    # Sends between buses / returns.
    for send in mix.get("sends", []):
        from_name = send.get("from")
        if not from_name and send.get("from_role"):
            from_name = target_by_role.get(str(send["from_role"]))
        to_name = send.get("to")
        if from_name not in bus_ids or to_name not in bus_ids:
            raise ProducerError(f"send {send} references a missing bus")
        session.call("set_send", {
            "mixer": bus_ids[from_name], "to": bus_ids[to_name],
            "level": float(send.get("level", 1.0)),
        })

    # Master chain: reuse an existing effect of the same type (so mixing a
    # project that already has a master limiter doesn't stack a second one),
    # otherwise load the effect into a free slot.
    mixer = session.call("get_mixer")
    master = next((tr for tr in mixer.get("tracks", []) if int(tr.get("mixer", 0)) == 0), None)
    existing_master = (master or {}).get("effects", [])
    used = {int(fx.get("slot", 0)) for fx in existing_master}
    free_slots = [s for s in range(1, 11) if s not in used]
    master_by_type: Dict[str, int] = {}
    for fx in existing_master:
        master_by_type.setdefault(str(fx.get("plugin")), int(fx.get("slot", 0)))
    limiter_slot: Optional[int] = None
    master_loaded: List[str] = []
    for fx in mix["master"].get("effects", []):
        reused = master_by_type.get(fx["type"])
        if reused is not None:
            actual_slot = reused
        else:
            if not free_slots:
                raise ProducerError("master has no free effect slots")
            slot = free_slots.pop(0)
            args: Dict[str, Any] = {"mixer": 0, "plugin": fx["type"], "slot": slot}
            if fx.get("preset"):
                args["preset"] = fx["preset"]
            res = session.call("add_plugin", args)
            actual_slot = int(res.get("slot", slot)) if isinstance(res, dict) else slot
            master_by_type[fx["type"]] = actual_slot
        for pname, pval in (fx.get("params") or {}).items():
            session.call("set_parameter", {
                "mixer": 0, "slot": actual_slot, "param": pname, "value": pval,
            })
        master_loaded.append(fx["type"])
        if fx["type"] == "gl.limiter":
            limiter_slot = actual_slot
    session.call("edit_mixer_track", {"mixer": 0, "volume": float(mix["master"].get("volume", 0.8))})
    log(f"  master: effects {', '.join(master_loaded) or '-'}")
    return {
        "bus_ids": bus_ids,
        "bus_slots": bus_slots,
        "master_loaded": master_loaded,
        "limiter_slot": limiter_slot,
    }


def _auto_level(session: Session, mix: Dict[str, Any], limiter_slot: Optional[int], log) -> Dict[str, Any]:
    target = float(mix.get("target_lufs", -12.0))
    result: Dict[str, Any] = {"target_lufs": target, "applied": False, "limiter_slot": limiter_slot}
    if not mix.get("auto_gain", True):
        return result
    ok, res = session.try_call("analyze_loudness", {"wait": True})
    if not ok or not isinstance(res, dict):
        result["error"] = _brief(res)
        return result
    if res.get("silent") or res.get("lufs") is None:
        result["error"] = "render is silent; cannot level"
        return result
    initial = res
    current = res
    history = [res]
    if limiter_slot is not None:
        def read_gain() -> float:
            params = session.call("get_parameters", {"mixer": 0, "slot": limiter_slot}).get("params", [])
            for param in params:
                if param.get("name") == "Gain":
                    return float(param.get("value", 0.0))
            return 0.0
        gain = read_gain()
        for _ in range(3):
            lufs = float(current.get("lufs", -70.0))
            delta = target - lufs
            if abs(delta) <= 0.25:
                break
            new_gain = max(-36.0, min(24.0, gain + delta))
            if abs(new_gain - gain) < 1e-3:
                break
            session.call("set_parameter", {"mixer": 0, "slot": limiter_slot, "param": "Gain", "value": round(new_gain, 2)})
            gain = new_gain
            ok, res = session.try_call("analyze_loudness", {"wait": True})
            if not ok or not isinstance(res, dict) or res.get("silent"):
                break
            current = res
            history.append(res)
    else:
        mixer = session.call("get_mixer")
        master = next((tr for tr in mixer.get("tracks", []) if int(tr.get("mixer", 0)) == 0), {})
        volume = float(master.get("volume", 0.8))
        for _ in range(3):
            lufs = float(current.get("lufs", -70.0))
            delta = target - lufs
            if abs(delta) <= 0.25:
                break
            new_volume = max(0.02, min(1.25, volume * (10.0 ** (delta / 20.0))))
            if abs(new_volume - volume) < 1e-4:
                break
            session.call("edit_mixer_track", {"mixer": 0, "volume": round(new_volume, 4)})
            volume = new_volume
            ok, res = session.try_call("analyze_loudness", {"wait": True})
            if not ok or not isinstance(res, dict) or res.get("silent"):
                break
            current = res
            history.append(res)
    result.update({
        "applied": True,
        "initial_lufs": initial.get("lufs"),
        "initial_peak": initial.get("peakDb"),
        "final": current,
        "passes": len(history) - 1,
    })
    log(f"  auto-level: {initial.get('lufs')} -> {current.get('lufs')} LUFS (target {target}, {len(history) - 1} pass(es))")
    return result


# ---------------------------------------------------------------------------
# Apply a production plan


def apply_production(
    session: Session,
    plan: Dict[str, Any],
    *,
    render_path: Optional[str] = None,
    save: bool = False,
    save_as: Optional[str] = None,
    allow_existing: bool = False,
    log=None,
) -> Dict[str, Any]:
    log = log or (lambda _msg: None)
    problems = validate_plan(plan)
    if problems:
        raise ProducerError("plan validation failed: " + "; ".join(problems[:5]))
    song0 = session.call("get_song")
    if song0.get("appConnected") and not song0.get("editsAllowed", False):
        raise ProducerError("the running Gridline app does not allow AI edits (Settings > Integrations)")
    counts0 = song0.get("counts", {})
    if not allow_existing and (int(counts0.get("channels", 0)) > 0 or int(counts0.get("clips", 0)) > 0):
        raise ProducerError(
            "project is not empty "
            f"({counts0.get('channels', 0)} channels, {counts0.get('clips', 0)} clips). "
            "produce targets a new/empty project; use 'mix' on existing projects or pass --allow-existing."
        )
    # Snapshot what was already there so verification can check the delta when
    # appending to an existing project (--allow-existing).
    existing_content = (
        int(counts0.get("channels", 0)) > 0 or int(counts0.get("clips", 0)) > 0
        or int(counts0.get("markers", 0)) > 0 or int(counts0.get("automationClips", 0)) > 0
        or int(counts0.get("patterns", 0)) > 1
        or int((song0.get("chordLane") or {}).get("chords", 0)) > 0
        or int((song0.get("chordLane") or {}).get("keyChanges", 0)) > 0
    )
    if existing_content:
        base_playlist = session.call("get_playlist")
        base_auto = session.call("get_automation").get("automation", [])
        base_chords = session.call("chord_lane", {"action": "list"})
        baseline = {
            "patternClips": sum(1 for c in base_playlist.get("clips", []) if c.get("kind") == "pattern"),
            "markers": len(session.call("get_markers").get("markers", [])),
            "automationIds": [a.get("automation") for a in base_auto],
            "automationNames": [str(a.get("name")) for a in base_auto],
            "chords": len(base_chords.get("chords", [])),
        }
    else:
        baseline = {"patternClips": 0, "markers": 0, "automationIds": [], "automationNames": [], "chords": 0}

    song = plan["song"]
    log(f"produce: {song['title']} — {plan['styleLabel']}, {song['tempo']:.0f} BPM, {song['key']}, {song['bars']} bars")
    session.call("set_song", {
        "title": song["title"],
        "author": song.get("author", ""),
        "genre": song.get("genre", ""),
        "tempo": float(song["tempo"]),
        "numerator": 4,
        "denominator": 4,
        "swing": float(song.get("swing", 0.0)),
        "comments": song.get("comments", ""),
    })

    # Chord lane
    chords = plan.get("chordLane", [])
    if chords:
        session.call("chord_lane", {"action": "set_key", "key": plan["theory"]["key"], "position": 0})
        text = " ".join(c["symbol"] for c in chords)
        session.call("chord_lane", {"action": "type", "text": text, "start": chords[0]["start"], "each": 4})

    # Channels
    role_to_channel: Dict[str, int] = {}
    for ch in plan["channels"]:
        args: Dict[str, Any] = {
            "name": ch["name"], "plugin": ch["plugin"], "volume": float(ch.get("volume", 0.78)),
            "pan": float(ch.get("pan", 0.0)),
        }
        if ch.get("preset"):
            args["preset"] = ch["preset"]
        res = session.call("add_channel", args)
        cid = res.get("channel") if isinstance(res, dict) else None
        if cid is None:
            raise ProducerError(f"add_channel returned no channel id for {ch['name']}")
        role_to_channel[ch["role"]] = int(cid)
    log(f"  channels: {len(role_to_channel)} added")

    # Patterns
    existing_patterns = session.call("list_patterns").get("patterns", [])
    reusable = None
    if len(existing_patterns) == 1:
        ep = existing_patterns[0]
        if not ep.get("channels") and ep.get("name") == "Pattern 1" and int(counts0.get("clips", 0)) == 0:
            reusable = int(ep["pattern"])
    pattern_numbers: Dict[str, int] = {}
    for idx, pat in enumerate(plan["patterns"]):
        if idx == 0 and reusable is not None:
            session.call("edit_pattern", {
                "pattern": reusable, "name": pat["name"], "bars": pat["bars"],
                "stepsPerBar": pat.get("stepsPerBar", 16),
            })
            num = reusable
        else:
            res = session.call("add_pattern", {
                "name": pat["name"], "bars": pat["bars"], "stepsPerBar": pat.get("stepsPerBar", 16),
            })
            num = int(res["pattern"]) if isinstance(res, dict) and "pattern" in res else None
            if num is None:
                raise ProducerError(f"add_pattern returned no pattern number for {pat['name']}")
        pattern_numbers[pat["key"]] = num
        for role, steps in pat.get("steps", {}).items():
            session.call("set_steps", {
                "pattern": num, "channel": role_to_channel[role],
                "steps": [int(v) for v in steps],
            })
        for role, notes in pat.get("notes", {}).items():
            clean = [{
                "start": float(n["start"]), "length": float(n["length"]),
                "pitch": int(n["pitch"]), "velocity": int(n["velocity"]),
            } for n in notes]
            session.call("set_notes", {
                "pattern": num, "channel": role_to_channel[role], "notes": clean, "mode": "replace",
            })
    log(f"  patterns: {', '.join(p['name'] for p in plan['patterns'])}")

    # Arrangement: clips + markers
    for clip in plan["arrangement"]["clips"]:
        session.call("add_clip", {
            "pattern": pattern_numbers[clip["pattern"]],
            "track": int(clip["track"]),
            "start": float(clip["start"]),
            "length": float(clip["length"]),
            "loop": bool(clip.get("loop", True)),
        })
    for marker in plan["arrangement"]["markers"]:
        session.call("add_marker", {"position": float(marker["position"]), "name": marker["name"]})
    log(f"  arrangement: {len(plan['arrangement']['clips'])} clips, {len(plan['arrangement']['markers'])} markers")

    # Mix
    targets = []
    for ch in plan["channels"]:
        targets.append({
            "role": ch["role"], "name": ch["name"],
            "channel_id": role_to_channel[ch["role"]], "bus": ch["bus"],
        })
    mix_info = _apply_mix(session, plan["mix"], targets, log)

    # Automation
    for auto in plan.get("automation", []):
        target = auto.get("target", {})
        args: Dict[str, Any] = {
            "param": auto["param"], "name": auto["name"],
            "points": [{"position": float(pt["position"]), "value": float(pt["value"])} for pt in auto["points"]],
            "start": float(auto.get("start", 0)), "length": float(auto.get("length", 16)),
        }
        if "role" in target:
            args["channel"] = role_to_channel[target["role"]]
        elif target.get("mixer") == "master":
            args["mixer"] = 0
        elif "bus" in target:
            args["mixer"] = mix_info["bus_ids"][target["bus"]]
        elif target.get("mixer") is not None:
            args["mixer"] = int(target["mixer"])
        if auto.get("track") is not None:
            args["track"] = int(auto["track"])
        session.call("add_automation", args)
    if plan.get("automation"):
        log(f"  automation: {', '.join(a['name'] for a in plan['automation'])}")

    # Master loudness
    level_info = _auto_level(session, plan["mix"], mix_info["limiter_slot"], log)

    # Render
    render_info = None
    if render_path:
        render_info = session.call("render_audio", {
            "path": render_path, "wait": True, "scope": "song", "bits": 24, "sampleRate": 44100,
        })
        log(f"  rendered: {render_info.get('path')} ({render_info.get('seconds')} s, {render_info.get('lufs')} LUFS)")

    # Save (--save-as implies --save)
    saved = False
    saved_path = None
    if save or save_as:
        if session.attach and not save_as:
            raise ProducerError("live-app renders can be saved, but saving the project needs an explicit --save-as path")
        res = session.call("save_project", {"path": save_as} if save_as else {})
        saved = True
        saved_path = res.get("path") if isinstance(res, dict) else (save_as or session.project_path)
        log(f"  saved: {saved_path}")

    verification = verify_production(
        session, plan, mix_info=mix_info, level_info=level_info,
        render_info=render_info, render_path=render_path,
        baseline=baseline, role_to_channel=role_to_channel, pattern_numbers=pattern_numbers,
    )
    verification.update({
        "title": song["title"],
        "style": plan["style"],
        "template": plan["template"],
        "backup": session.backup_path,
        "saved": saved,
        "savedPath": saved_path,
        "calls": session.call_count,
    })
    return verification


# ---------------------------------------------------------------------------
# Verification


def _check(checks: List[Dict[str, Any]], name: str, ok: bool, detail: str = "") -> None:
    checks.append({"name": name, "ok": bool(ok), "detail": detail})


def verify_production(
    session: Session,
    plan: Dict[str, Any],
    *,
    mix_info: Optional[Dict[str, Any]] = None,
    level_info: Optional[Dict[str, Any]] = None,
    render_info: Optional[Dict[str, Any]] = None,
    render_path: Optional[str] = None,
    baseline: Optional[Dict[str, Any]] = None,
    role_to_channel: Optional[Dict[str, int]] = None,
    pattern_numbers: Optional[Dict[str, int]] = None,
) -> Dict[str, Any]:
    baseline = baseline or {}
    role_to_channel = role_to_channel or {}
    pattern_numbers = pattern_numbers or {}
    baseline_pattern_clips = int(baseline.get("patternClips", 0))
    baseline_markers = int(baseline.get("markers", 0))
    baseline_chords = int(baseline.get("chords", 0))
    baseline_auto_ids = {a for a in baseline.get("automationIds", []) if a is not None}
    baseline_auto_names = [str(n) for n in baseline.get("automationNames", [])]
    checks: List[Dict[str, Any]] = []
    song = session.call("get_song")
    channels_res = session.call("list_channels")
    actual_channels = channels_res.get("channels", []) if isinstance(channels_res, dict) else []
    patterns_res = session.call("list_patterns")
    actual_patterns = patterns_res.get("patterns", []) if isinstance(patterns_res, dict) else []
    playlist = session.call("get_playlist")
    mixer = session.call("get_mixer")
    automation = session.call("get_automation").get("automation", [])
    markers = session.call("get_markers").get("markers", [])
    chord_lane = session.call("chord_lane", {"action": "list"})

    planned_song = plan["song"]
    _check(checks, "title", song.get("title") == planned_song["title"],
           f"{song.get('title')!r}")
    _check(checks, "tempo", abs(float(song.get("tempo", 0)) - float(planned_song["tempo"])) < 1e-3,
           f"{song.get('tempo')} BPM")
    _check(checks, "length bars", int(song.get("lengthBars") or 0) == int(planned_song["bars"]),
           f"{song.get('lengthBars')} bars")

    # Channels (look up by the ids the build recorded, so duplicate channel
    # names in an --allow-existing project cannot confuse the checks)
    channel_by_id = {int(c["channel"]): c for c in actual_channels}
    missing = []
    name_to_id: Dict[str, int] = {}
    for ch in plan["channels"]:
        cid = role_to_channel.get(ch["role"])
        if cid is None:
            match = next((c for c in actual_channels if c.get("name") == ch["name"]), None)
            cid = int(match["channel"]) if match else None
        if cid is None or cid not in channel_by_id or channel_by_id[cid].get("name") != ch["name"]:
            missing.append(ch["name"])
        else:
            name_to_id[ch["role"]] = int(cid)
    _check(checks, "channels present", not missing,
           f"{len(actual_channels)} channels" + (f", missing {missing}" if missing else ""))

    # Bus routing and effects
    mixer_tracks = mixer.get("tracks", [])
    track_by_id = {int(tr.get("mixer", 0)): tr for tr in mixer_tracks}
    track_by_name: Dict[str, Dict[str, Any]] = {}
    for tr in mixer_tracks:
        if int(tr.get("mixer", 0)) == 0:
            continue
        name = tr.get("name")
        if name not in track_by_name or int(tr.get("mixer", 0)) > int(track_by_name[name].get("mixer", 0)):
            track_by_name[name] = tr
    routing_ok = True
    routing_detail = []
    for ch in plan["channels"]:
        cid = name_to_id.get(ch["role"])
        if cid is None:
            routing_ok = False
            continue
        actual = channel_by_id[cid]
        tr = track_by_id.get(int(actual.get("mixer", 0)), {})
        if tr.get("name") != ch["bus"]:
            routing_ok = False
            routing_detail.append(f"{ch['name']}->{tr.get('name')} expected {ch['bus']}")
    _check(checks, "channel routing to buses", routing_ok, "; ".join(routing_detail) or "all match")

    bus_ok = True
    bus_detail = []
    for bus in plan["mix"].get("buses", []):
        tr = track_by_name.get(bus["name"])
        if not tr:
            bus_ok = False
            bus_detail.append(f"{bus['name']} missing")
            continue
        actual_types = [fx.get("plugin") for fx in tr.get("effects", [])]
        expected_types = [fx["type"] for fx in bus.get("effects", [])]
        if actual_types[: len(expected_types)] != expected_types:
            bus_ok = False
            bus_detail.append(f"{bus['name']} effects {actual_types} != {expected_types}")
    _check(checks, "buses and effects", bus_ok, "; ".join(bus_detail) or f"{len(plan['mix'].get('buses', []))} buses")

    # Sends
    send_ok = True
    send_detail = []
    for send in plan["mix"].get("sends", []):
        src = track_by_name.get(send["from"])
        dst = track_by_name.get(send["to"])
        if not src or not dst:
            send_ok = False
            continue
        found = any(int(s.get("to", -1)) == int(dst["mixer"]) and
                    abs(float(s.get("level", -1)) - float(send["level"])) < 0.01
                    for s in src.get("sends", []))
        if not found:
            send_ok = False
            send_detail.append(f"{send['from']}->{send['to']}@{send['level']}")
    _check(checks, "sends", send_ok, "; ".join(send_detail) or f"{len(plan['mix'].get('sends', []))} sends")

    # Master effects
    master = next((tr for tr in mixer_tracks if int(tr.get("mixer", 0)) == 0), {})
    master_types = [fx.get("plugin") for fx in master.get("effects", [])]
    expected_master = [fx["type"] for fx in plan["mix"]["master"].get("effects", [])]
    _check(checks, "master effects", all(t in master_types for t in expected_master),
           f"{master_types}")

    # Patterns and content counts (by pattern number recorded during the build)
    actual_by_number = {int(p.get("pattern", 0)): p for p in actual_patterns}
    actual_by_name = {p.get("name"): p for p in actual_patterns}
    patterns_ok = True
    pattern_detail = []
    for pat in plan["patterns"]:
        num = pattern_numbers.get(pat["key"])
        act = actual_by_number.get(int(num)) if num is not None else None
        if act is None:
            act = actual_by_name.get(pat["name"])
        if not act:
            patterns_ok = False
            pattern_detail.append(f"{pat['name']} missing")
            continue
        if int(act.get("bars", 0)) != int(pat["bars"]):
            patterns_ok = False
            pattern_detail.append(f"{pat['name']} bars {act.get('bars')} != {pat['bars']}")
        entries = {int(e["channel"]): e for e in act.get("channels", []) if "channel" in e}
        for role, steps in pat.get("steps", {}).items():
            cid = name_to_id.get(role)
            expected = sum(1 for v in steps if int(v) > 0)
            actual = int(entries.get(cid, {}).get("steps", 0)) if cid is not None else -1
            if expected != actual:
                patterns_ok = False
                pattern_detail.append(f"{pat['name']}/{role} steps {actual} != {expected}")
        for role, notes in pat.get("notes", {}).items():
            cid = name_to_id.get(role)
            expected = len(notes)
            actual = int(entries.get(cid, {}).get("notes", 0)) if cid is not None else -1
            if expected != actual:
                patterns_ok = False
                pattern_detail.append(f"{pat['name']}/{role} notes {actual} != {expected}")
    _check(checks, "patterns and note/step counts", patterns_ok,
           "; ".join(pattern_detail[:8]) or f"{len(plan['patterns'])} patterns")

    # Playlist clips
    pattern_clips = [c for c in playlist.get("clips", []) if c.get("kind") == "pattern"]
    expected_clips = plan["arrangement"]["clips"]
    expected_total_clips = baseline_pattern_clips + len(expected_clips)
    clips_ok = len(pattern_clips) == expected_total_clips
    clips_detail = []
    if clips_ok:
        for clip in expected_clips:
            expected_pattern = pattern_numbers.get(clip["pattern"])
            matches = [
                c for c in pattern_clips
                if int(c.get("track", 0)) == int(clip["track"])
                and abs(float(c.get("start", -1)) - float(clip["start"])) < 0.01
                and abs(float(c.get("length", -1)) - float(clip["length"])) < 0.01
                and (expected_pattern is None or int(c.get("pattern", -1)) == int(expected_pattern))
            ]
            if not matches:
                clips_ok = False
                clips_detail.append(f"missing clip {clip['pattern']} track {clip['track']} start {clip['start']}")
    else:
        clips_detail.append(f"{len(pattern_clips)} pattern clips, expected {expected_total_clips}")
    _check(checks, "playlist clips", clips_ok, "; ".join(clips_detail[:5]) or f"{len(pattern_clips)} clips")

    # Markers
    expected_markers = plan["arrangement"]["markers"]
    markers_ok = len(markers) == baseline_markers + len(expected_markers)
    marker_detail = []
    if markers_ok:
        for expected in expected_markers:
            if not any(abs(float(m.get("position", -1)) - float(expected["position"])) < 0.02
                       and m.get("name") == expected["name"] for m in markers):
                markers_ok = False
                marker_detail.append(f"marker {expected['name']}@{expected['position']} missing")
    else:
        marker_detail.append(f"{len(markers)} markers, expected {baseline_markers + len(expected_markers)}")
    _check(checks, "markers", markers_ok, "; ".join(marker_detail[:5]) or f"{len(markers)} markers")

    # Harmony
    chords = chord_lane.get("chords", [])
    keys = chord_lane.get("keys", [])
    planned_chords = plan.get("chordLane", [])
    _check(checks, "chord lane", len(chords) == baseline_chords + len(planned_chords),
           f"{len(chords)} chords, expected {baseline_chords + len(planned_chords)}")
    expected_key = (plan.get("theory") or {}).get("key")
    key_ok = any(k.get("name") == expected_key for k in keys) or not planned_chords
    _check(checks, "key set", key_ok,
           str(next((k.get("name") for k in keys if k.get("name") == expected_key), keys[0].get("name") if keys else "no key")))
    if planned_chords and chords:
        new_chords = chords[baseline_chords: baseline_chords + len(planned_chords)]
        mismatches = [
            (a.get("symbol"), b["symbol"]) for a, b in zip(new_chords, planned_chords)
            if a.get("symbol") != b["symbol"]
        ]
        _check(checks, "chord symbols", not mismatches, f"{len(mismatches)} mismatches" if mismatches else "all match")

    # Automation (ignore clips that were already present before --allow-existing)
    if baseline_auto_ids:
        new_automation = [a for a in automation if a.get("automation") not in baseline_auto_ids]
    elif baseline_auto_names:
        remaining = Counter(baseline_auto_names)
        new_automation = []
        for a in automation:
            nm = str(a.get("name"))
            if remaining.get(nm, 0) > 0:
                remaining[nm] -= 1
            else:
                new_automation.append(a)
    else:
        new_automation = list(automation)
    auto_names = sorted(str(a.get("name")) for a in new_automation)
    expected_auto_names = sorted(a["name"] for a in plan.get("automation", []))
    _check(checks, "automation clips", auto_names == expected_auto_names, f"{auto_names}")
    if auto_names == expected_auto_names:
        points_ok = True
        detail = []
        by_name = {a.get("name"): a for a in new_automation}
        for auto in plan.get("automation", []):
            act = by_name[auto["name"]]
            if int(act.get("pointCount", -1)) != len(auto["points"]):
                points_ok = False
                detail.append(f"{auto['name']} {act.get('pointCount')} != {len(auto['points'])} points")
        _check(checks, "automation points", points_ok, "; ".join(detail) or "all match")

    # Loudness / clipping
    final_audio = (level_info or {}).get("final") if level_info else None
    if not final_audio:
        ok, res = session.try_call("analyze_loudness", {"wait": True})
        final_audio = res if ok and isinstance(res, dict) else None
    target = float(plan["song"].get("targetLufs", -12.0))
    if final_audio and final_audio.get("lufs") is not None:
        lufs = float(final_audio["lufs"])
        peak = float(final_audio["peakDb"])
        _check(checks, "loudness target", abs(lufs - target) <= 1.0,
               f"{lufs} LUFS (target {target}, diff {lufs - target:+.2f})")
        _check(checks, "peak headroom", peak <= -0.5, f"{peak} dBFS")
        _check(checks, "no clipping", int(final_audio.get("clippedSamples", 0)) == 0,
               f"{final_audio.get('clippedSamples')} clipped samples")
        _check(checks, "not silent", not final_audio.get("silent", False),
               f"rms {final_audio.get('rmsDb')} dB")
    else:
        _check(checks, "loudness measurement", False, "no loudness result")

    # Render file
    if render_path:
        info = render_info or {}
        path = info.get("path")
        file_ok = bool(path and os.path.exists(path) and os.path.getsize(path) > 44)
        _check(checks, "render file written", file_ok,
               f"{path} ({os.path.getsize(path) if path and os.path.exists(path) else 0} bytes)")
        if info:
            _check(checks, "render loudness matches analysis",
                   final_audio is None or abs(float(info.get("lufs", -999)) - float(final_audio.get("lufs", -999))) <= 0.5,
                   f"{info.get('lufs')} LUFS")

    passed = all(c["ok"] for c in checks)
    return {
        "ok": passed,
        "checks": checks,
        "song": {
            "title": song.get("title"), "tempo": song.get("tempo"),
            "lengthBars": song.get("lengthBars"), "lengthSeconds": song.get("lengthSeconds"),
            "counts": song.get("counts", {}),
        },
        "channels": [{"channel": c.get("channel"), "name": c.get("name"), "plugin": c.get("plugin"),
                      "mixer": c.get("mixer")} for c in actual_channels],
        "patterns": [{"pattern": p.get("pattern"), "name": p.get("name"), "bars": p.get("bars")}
                     for p in actual_patterns],
        "loudness": final_audio,
        "autoGain": {
            **{k: v for k, v in (level_info or {}).items() if k != "final"},
            **({"final_lufs": (level_info or {}).get("final", {}).get("lufs")}
               if isinstance((level_info or {}).get("final"), dict) else {}),
        },
        "render": render_info,
        "chordLane": {"chords": len(chords), "key": str(keys[0].get("name")) if keys else None},
        "automation": [{"name": a.get("name"), "target": a.get("target"), "pointCount": a.get("pointCount")}
                       for a in automation],
        "markers": markers,
        "patternsCreated": len(plan["patterns"]),
        "calls": session.call_count,
        "backup": session.backup_path,
    }


def format_production_report(report: Dict[str, Any]) -> str:
    status = "PASSED" if report.get("ok") else "ATTENTION NEEDED"
    lines = [f"VERIFY {status}  —  {report.get('title')} [{report.get('style')}/{report.get('template')}]"]
    song = report.get("song", {})
    counts = song.get("counts", {})
    lines.append(
        f"  song: {song.get('title')}  {song.get('tempo')} BPM  {song.get('lengthBars')} bars / {song.get('lengthSeconds')} s  "
        f"({counts.get('channels')} channels, {counts.get('patterns')} patterns, {counts.get('clips')} clips, "
        f"{counts.get('automationClips')} automation, {counts.get('mixerTracks')} mixer tracks)"
    )
    if report.get("loudness"):
        lo = report["loudness"]
        lines.append(f"  loudness: {lo.get('lufs')} LUFS, peak {lo.get('peakDb')} dBFS, rms {lo.get('rmsDb')} dB, "
                     f"{lo.get('seconds')} s, clipped {lo.get('clippedSamples')}")
    if report.get("autoGain", {}).get("applied"):
        ag = report["autoGain"]
        lines.append(f"  auto-gain: {ag.get('initial_lufs')} -> {ag.get('final_lufs')} LUFS in {ag.get('passes')} pass(es)")
    if report.get("render"):
        r = report["render"]
        lines.append(f"  render: {r.get('path')} ({r.get('seconds')} s, {r.get('bits')}-bit, {r.get('sampleRate')} Hz)")
    if report.get("savedPath"):
        lines.append(f"  saved: {report['savedPath']}")
    if report.get("backup"):
        lines.append(f"  backup: {report['backup']}")
    lines.append(f"  checks ({sum(1 for c in report.get('checks', []) if c['ok'])}/{len(report.get('checks', []))}):")
    for check in report.get("checks", []):
        mark = "✓" if check["ok"] else "✗"
        lines.append(f"    {mark} {check['name']}: {check.get('detail', '')}")
    return "\n".join(lines)


# ---------------------------------------------------------------------------
# Mix an existing project by role names


def apply_mix_profile(
    session: Session,
    profile: str,
    *,
    target_lufs: Optional[float] = None,
    render_path: Optional[str] = None,
    save: bool = False,
    save_as: Optional[str] = None,
    log=None,
) -> Dict[str, Any]:
    log = log or (lambda _msg: None)
    if profile not in STYLES:
        raise ProducerError(f"unknown mix profile {profile!r}; choices: {', '.join(STYLES)}")
    song0 = session.call("get_song")
    if song0.get("appConnected") and not song0.get("editsAllowed", False):
        raise ProducerError("the running Gridline app does not allow AI edits (Settings > Integrations)")
    channels = session.call("list_channels").get("channels", [])
    if not channels:
        raise ProducerError("project has no channels to mix")
    mix = copy.deepcopy(STYLES[profile]["mix"])
    if target_lufs is not None:
        mix["target_lufs"] = float(target_lufs)
    bus_map = {"drums": "Drums", "bass": "Bass", "music": "Music", "lead": "Lead"}
    targets = []
    for ch in channels:
        role = classify_channel_role(str(ch.get("name", "")), str(ch.get("plugin", "")))
        targets.append({"role": ch.get("name"), "name": ch.get("name"),
                        "channel_id": int(ch["channel"]), "bus": bus_map[role]})
    log(f"mix: {profile} profile -> {len(targets)} channels, target {mix['target_lufs']} LUFS")
    mix_info = _apply_mix(session, mix, targets, log)
    level_info = _auto_level(session, mix, mix_info["limiter_slot"], log)
    render_info = None
    if render_path:
        render_info = session.call("render_audio", {
            "path": render_path, "wait": True, "scope": "song", "bits": 24, "sampleRate": 44100,
        })
        log(f"  rendered: {render_info.get('path')} ({render_info.get('lufs')} LUFS)")
    saved = False
    saved_path = None
    if save or save_as:
        if session.attach and not save_as:
            raise ProducerError("live-app renders can be saved, but saving the project needs an explicit --save-as path")
        res = session.call("save_project", {"path": save_as} if save_as else {})
        saved = True
        saved_path = res.get("path") if isinstance(res, dict) else (save_as or session.project_path)
        log(f"  saved: {saved_path}")
    # Lightweight verification for an existing mix
    checks: List[Dict[str, Any]] = []
    channels_after = session.call("list_channels").get("channels", [])
    by_id = {int(c["channel"]): c for c in channels_after}
    mixer = session.call("get_mixer")
    tracks = mixer.get("tracks", [])
    # When duplicate bus names exist (mixing a project twice), match the newest track.
    by_name: Dict[str, Dict[str, Any]] = {}
    for tr in tracks:
        if int(tr.get("mixer", 0)) == 0:
            continue
        name = tr.get("name")
        if name not in by_name or int(tr.get("mixer", 0)) > int(by_name[name].get("mixer", 0)):
            by_name[name] = tr
    routed_ok = True
    for target in targets:
        tr = by_name.get(target["bus"])
        if not tr or int(by_id[target["channel_id"]].get("mixer", 0)) != int(tr["mixer"]):
            routed_ok = False
    _check(checks, "channels routed to new buses", routed_ok, f"{len(targets)} channels")
    fx_ok = True
    for bus in mix["buses"]:
        tr = by_name.get(bus["name"])
        if not tr:
            fx_ok = False
            continue
        actual = [fx.get("plugin") for fx in tr.get("effects", [])]
        expected = [fx["type"] for fx in bus.get("effects", [])]
        if actual[: len(expected)] != expected:
            fx_ok = False
    _check(checks, "bus effects loaded", fx_ok, f"{len(mix['buses'])} buses")
    audio = (level_info.get("final") if level_info else None)
    target = float(mix.get("target_lufs", -12.0))
    if audio and audio.get("lufs") is not None:
        _check(checks, "loudness target", abs(float(audio["lufs"]) - target) <= 1.0,
               f"{audio['lufs']} LUFS (target {target})")
        _check(checks, "no clipping", int(audio.get("clippedSamples", 0)) == 0,
               f"{audio.get('clippedSamples')} clipped samples, peak {audio.get('peakDb')} dBFS")
    else:
        _check(checks, "loudness measurement", False, "no loudness result")
    if render_path:
        path = (render_info or {}).get("path")
        _check(checks, "render file written", bool(path and os.path.exists(path) and os.path.getsize(path) > 44),
               f"{path}")
    return {
        "ok": all(c["ok"] for c in checks),
        "checks": checks,
        "title": song0.get("title", ""),
        "style": profile,
        "template": "mix-only",
        "song": {"title": song0.get("title"), "tempo": song0.get("tempo"),
                 "lengthBars": song0.get("lengthBars"), "lengthSeconds": song0.get("lengthSeconds"),
                 "counts": session.call("get_song").get("counts", {})},
        "loudness": audio,
        "autoGain": {
            **{k: v for k, v in (level_info or {}).items() if k != "final"},
            **({"final_lufs": (level_info or {}).get("final", {}).get("lufs")}
               if isinstance((level_info or {}).get("final"), dict) else {}),
        },
        "render": render_info,
        "saved": saved,
        "savedPath": saved_path,
        "backup": session.backup_path,
        "calls": session.call_count,
    }
