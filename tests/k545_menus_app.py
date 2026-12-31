#!/usr/bin/env python3
# Gridline - K-545: every menu, with every submenu, in every language: each row that is a sentence or a command is in the
# language chosen (no row left in English in the middle of a translated menu), and the menu is drawn whole, with no row
# cut at its side. Rows that are names (plugins, presets, colours of a theme, "MIDI") may stay as they are: they are the
# rows of a menu of names (NAMED) or on the short list per language (SAME). Real app, hidden, silent, own config and HOME.
# usage: k545_menus_app.py <gridline-app> <outdir> [language ...]
import json
import os
import re
import shutil
import subprocess
import sys

APP, OUT = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
HERE = os.path.dirname(os.path.abspath(__file__))
SONG = os.path.join(HERE, "fixtures", "test_song.gridline.json")
MENUS = ("file edit add patterns view layouts options tools help channel chsample rack pattern track clip playlist piano pianotools "
         "pianoselect marker markers mixer slot knob plugin record typing patclip arrclip autoclip audioclip chop timesel "
         "audiosource autosource patternsource").split()
STEP, W, H = 14, 1600, 1200
# Menus whose rows are names: plugins, presets, scripts, templates, mixer tracks, the user's own files and stage rooms.
NAMED = ("New from template", "Open recent", "New instrument", "Presets", "Swing presets", "Chord progression", "Riff from progression",
         "Project scripts", "Scripts", "New LFO from a preset", "New envelope from a preset", "Open the sample in a new channel", "Workspaces",
         "Route to mixer track", "Audio track", "My keys say")
# Rows that are a name or a file format in every language (""), and those the language writes as English does.
SAME = {"": {"DAWproject (.dawproject)...", "Gridline Suite Mini", "Studio", "Tracker", "Rubber Band", "Sus 4", "Arrangement", "Master", "Kick", "Drums"},
        "de": {"Slot 1  ·  Reverb", "Layout", "Takes", "{ 100 } Velocity", "Arrangements", "Attack", "Audio", "Beats", "Blues", "Browser", "Chaos", "Clips", "Controller", "Decay", "Drive", "Drums", "Filter", "Hold", "Instrument", "Loop", "Maximum", "Minimum", "Mix", "Mixer", "Modulation", "Name", "Normal", "Pads", "Pan", "Panels", "Pattern", "Pause", "Playlist", "Presets", "Resample", "Reverb...", "Routing", "Sampler", "Solo", "Song (4/4)", "Stretch", "Sub", "Swing", "Synth", "Tempo", "Transient", "Utility", "Variation", "Vibrato", "Zoom"},
        "es": {"Audio", "Blues", "Bypass", "Clips", "Drive", "Inspector", "Macro", "Macro 1", "Macro 2", "Macro 3", "Macro 4", "Macro 5", "Macro 6", "Macro 7", "Macro 8", "Macros", "Normal", "Pads", "Pan", "Piano roll", "Pitch bend", "Playlist", "Post-roll", "Pre-roll", "Resample", "Reverb...", "Sampler", "Scripts", "Solo", "Sub", "Swing", "Tempo", "Vibrato", "Visual", "Warp", "Zoom"},
        "fr": {"Articulation", "Articulations...", "Zoom (playlist)", "+12 (octave)", "-12 (octave)", "1 minute", "10 minutes", "2 minutes", "20 minutes", "30 minutes", "5 minutes", "60 minutes", "Arrangements", "Audio", "Blues", "Centre", "Chaos", "Clips", "Collaboration...", "Distance", "Drive", "Focus", "Instrument", "Macro", "Macro 1", "Macro 2", "Macro 3", "Macro 4", "Macro 5", "Macro 6", "Macro 7", "Macro 8", "Macros", "Maximum", "Minimum", "Modulation", "Noise gate...", "Normal", "Notes", "Octave", "Octaves", "Off", "Pads", "Pan", "Pause", "Piano roll", "Pitch bend", "Playlist", "Post-roll", "Resample", "Sampler", "Scripts", "Silence", "Solo", "Spectral", "Strum...", "Sub", "Swing", "Tempo", "Variation", "Versions...", "Vibrato", "Volume", "Warp", "Zoom"},
        "pt_BR": {"Slot 1  ·  Reverb", "Layout", "Takes", "Zoom (playlist)", "Attack", "Blues", "Bypass", "Decay", "Drive", "Envelope", "Fade in...", "Fade out...", "Hold", "Loop", "Macro", "Macro 1", "Macro 2", "Macro 3", "Macro 4", "Macro 5", "Macro 6", "Macro 7", "Macro 8", "Macros", "Mix", "Mixer", "Noise gate...", "Normal", "Off", "Pads", "Pan", "Pattern", "Piano roll", "Pitch bend", "Playlist", "Post-roll", "Pre-roll", "Resample", "Reverb...", "Sampler", "Scripts", "Solo", "Stretch", "Stutter...", "Sub", "Swing", "Synth", "Tempo", "Vibrato", "Visual", "Volume", "Warp", "Zoom"},
        }
failed = 0


def check(ok, what):
    global failed
    print(("ok - " if ok else "FAIL - ") + what, flush=True)
    failed += not ok


def song():
    """The test song with an audio clip, an automation clip and markers; what the user named is in capitals (no English word)."""
    j = json.load(open(SONG))
    wav = os.path.join(OUT, "TAKE.wav")
    shutil.copy(os.path.join(HERE, "..", "assets", "sounds", "classic", "startup.wav"), wav)
    ch = dict(j["channels"][0], id=60, name="TAKE", mixerTrack=0)
    ch["plugin"] = {"type": "gl.sampler", "data": wav}
    j["channels"].append(ch)
    j["playlist"] += [{"id": 70, "kind": "audio", "source": 60, "track": 7, "start": 384, "length": 200, "pattern": 0, "gain": 1.0},
                      {"id": 81, "kind": "automation", "source": 80, "track": 6, "start": 0, "length": 384, "pattern": 0}]
    j["automations"] = [{"id": 80, "name": "CURVE", "color": 16750848, "owner": 27, "index": 5, "points": [[0, 0.2, 0, 0], [384, 0.8, 0, 0]]}]
    j["markers"] = [{"tick": 0, "name": "ONE"}, {"tick": 384, "name": "TWO"}]
    j["nextId"] = 100
    for key in ("channels", "patterns", "mixer"):
        for i, o in enumerate(j.get(key, [])):
            if o.get("name") and not (key == "mixer" and i == 0):
                o["name"] = o["name"].upper()
    p = os.path.join(OUT, "SONG.gridline.json")
    json.dump(j, open(p, "w"))
    return p


def run(lang):
    d = os.path.join(OUT, lang)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, "home"))
    script = os.path.join(d, "input.txt")
    with open(script, "w") as f:
        for i, m in enumerate(MENUS):
            f.write("%d devmenu %s\n" % (10 + i * STEP, m))
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_LANG=lang,
               GRIDLINE_CONFIG_HOME=d, HOME=os.path.join(d, "home"), CI="1")
    r = subprocess.run([APP, song(), "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "%dx%d" % (W, H), "--ui-scale", "1",
                        "--frames", str(20 + len(MENUS) * STEP), "--dev-input", script], env=env, capture_output=True, text=True, timeout=280)
    open(os.path.join(d, "out.txt"), "w").write(r.stdout)
    trees = {m: t.split("\n")[:-1] for m, t in re.findall(r"MENUTREE BEGIN (\S+)\n(.*?)MENUTREE END", r.stdout, re.S)}
    sizes = {m: [float(x) for x in v.split()] for m, v in re.findall(r"^MENUSIZE (\S+) (.*)$", r.stdout, re.M)}
    drawn = {m: lines(t) for m, t in re.findall(r"MENUDUMP BEGIN (\S+)\n(.*?)\nMENUDUMP END", r.stdout, re.S)}
    return trees, sizes, drawn


def lines(text):  # the menu as drawn, quiet captions and headings too, without the shortcut and the arrow
    return [re.sub(r"^-+ | \( .* \)$| >$", "", re.sub(r"^\[.\] ", "", x.strip())).strip() for x in text.split("\n")]


def words(row):  # a row with an English word: letters in a row, three or more, one of them small
    return re.search(r"[A-Za-z][a-z]{2,}", row)


def main():
    langs = sys.argv[3:] or ["de", "es", "fr", "ja", "pt_BR"]
    en, _, en_drawn = run("en")
    check(all(en.get(m) for m in MENUS), "every menu opens (%s)" % (", ".join(m for m in MENUS if not en.get(m)) or "%d menus" % len(MENUS)))
    rows = sum(map(len, en.values()))
    for lang in langs:
        tr, size, drawn = run(lang)
        left = {}
        for m in MENUS:
            a, b = en.get(m, []), tr.get(m, [])
            if len(a) != len(b):
                check(False, "%s: the menu \"%s\" has %d rows, %d in English" % (lang, m, len(b), len(a)))
                continue
            for x, y in zip(a, b):
                parts = x.split(" > ")
                leaf, now = x.rstrip(" >").split(" > ")[-1].split(" › ")[-1], y.rstrip(" >").split(" > ")[-1].split(" › ")[-1]
                if leaf == now and words(leaf) and not re.fullmatch(r"\d+  Insert \d+", leaf) and leaf not in SAME.get(lang, ()) and leaf not in SAME[""] \
                        and not any(p in NAMED for p in parts[:-1]):
                    left.setdefault(leaf, x)
            # (two rows of one name are one row to the menu: "Tool" after "Tools" was gone from the Japanese piano roll menu)
            a, b = en_drawn.get(m, []), drawn.get(m, [])
            if len(a) != len(b):
                check(False, "%s: the menu \"%s\" is drawn with %d lines, %d in English" % (lang, m, len(b), len(a)))
            for x, y in zip(a, b):
                if x == y and words(x) and x not in SAME.get(lang, ()) and x not in SAME[""]:
                    left.setdefault(x, m + ": " + x)
        for leaf, x in left.items():
            print("     %s: %s" % (lang, x))
        check(not left, "%s: no row is left in English (%d of %d rows are)" % (lang, len(left), rows))
        wide = [m for m, s in size.items() if s and s[0] > W - 70]
        check(not wide, "%s: every menu is narrower than the window (%s)" % (lang, ", ".join(wide) or "widest %d px" % max(s[0] for s in size.values())))
    return 1 if failed else 0


sys.exit(main())
