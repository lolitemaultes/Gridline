#!/usr/bin/env python3
# Gridline - K-545: the Sample editor (the audio clip window) fits its text in one interface language. On its Main
# view, on every tab of the Advanced view, and on the Main view of a sampler channel no clip plays, in Dark and Light
# at 100 % and in Dark at 200 %, the alignment audit (with its "covered" rule) finds nothing in the window, and no text
# there is cut by its clip rectangle, shortened with an ellipsis, half in capitals
# or still in English though the catalogue translates it.
#   python3 k545_sample_editor_fit_app.py <gridline-app> <test_song.gridline.json> <language> <out dir>
import json
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

app, song, lang, out = sys.argv[1:5]
shutil.rmtree(out, ignore_errors=True)
os.makedirs(out)
sound = os.path.join(os.path.dirname(os.path.abspath(song)), "..", "..", "assets", "sounds", "classic", "startup.wav")
for n in ("Take.wav", "Kick.wav"):
    shutil.copy(sound, os.path.join(out, n))
with open(song, encoding="utf-8") as f:
    d = json.load(f)


def channel(i, name):
    return {"id": i, "name": name, "gain": 0.8, "pan": 0, "pitch": 0, "muted": False, "mixerTrack": 0, "color": 5219296,
            "plugin": {"type": "gl.sampler", "data": os.path.join(out, name + ".wav"), "params": []}}


d["channels"] = [channel(60, "Take"), channel(61, "Kick")] + d["channels"]
d["playlist"].insert(0, {"id": 70, "kind": "audio", "source": 60, "track": 7, "start": 0, "length": 1536, "pattern": 0, "gain": 1.0})
d["nextId"] = max(100, int(d.get("nextId", 100)))
SYNTH = next(i for i, c in enumerate(d["channels"]) if c["plugin"]["type"] != "gl.sampler")  # (a sampler opens the Sample editor)
fixture = os.path.join(out, "song.gridline.json")
with open(fixture, "w", encoding="utf-8") as f:
    json.dump(d, f)

TABS = ["clip", "warp", "sample", "playback", "envelope", "filter", "samplefx", "channel", "notefx", "midi", "editaudio", "analysis"]
VIEWS = [("main", "6 clipeditor dbl 70\n8 clipeditor view main\n")]
VIEWS += [(t, "6 clipeditor dbl 70\n10 clipeditor tab %d\n" % k) for k, t in enumerate(TABS)]
VIEWS += [("noclip", "6 clipeditor channel 61\n8 clipeditor view main\n")]
LOOKS = [("dark", "1440x900", "1"), ("light", "1440x900", "1"), ("dark", "2880x1800", "2")]


# English words left in a translated window: a text drawn whole that is a catalogue English with another translation
# (runs are read without their spaces). A word that is also some translation's text says nothing; "Default" is the preset's name, Take and Kick
# the channels.
# Under "pseudo" (every translated text is bracketed) only this is read, over every text of the interface, and on the
# channel window's Misc page too: a name drawn without a lookup shows, whichever catalogue has it.
PSEUDO = lang == "pseudo"
VIEWS += [("misc", "")]
left = {}
none = {}  # in the template with no entry in this language
if PSEUDO:
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "i18n", "gridline.pot"), encoding="utf-8") as f:
        left = {m.replace(" ", ""): m for m in re.findall(r'^msgid "(.+)"$', f.read(), re.M) if re.search("[A-Za-z]{2}", m) and m not in ("Default", "Take", "Kick")}
    LOOKS = LOOKS[:1]
elif lang != "en":
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "i18n", lang + ".po"), encoding="utf-8") as f:
        pairs = re.findall(r'^msgid "(.+)"\nmsgstr "(.+)"$', f.read(), re.M)
    shown = {t.replace(" ", "") for _, t in pairs}
    left = {m.replace(" ", ""): m for m, t in pairs if m != t and m.replace(" ", "") not in shown and re.search("[A-Za-z]{2}", m) and m not in ("Default", "Take", "Kick")}
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "i18n", "gridline.pot"), encoding="utf-8") as f:
        have = {m for m, _ in pairs}
        none = {m.replace(" ", ""): m for m in re.findall(r'^msgid "(.+)"$', f.read(), re.M) if m not in have and m.replace(" ", "") not in shown and re.search("[A-Za-z]{2}", m) and m not in ("Default", "Take", "Kick")}


def rows(path):
    if not os.path.exists(path):
        return None
    with open(path, encoding="utf-8") as f:
        return [x.rstrip("\n").split("\t") for x in f][1:]


def run(job):
    (view, script), (theme, size, scale) = job
    if view == "misc":  # tall enough for the whole page: a window that scrolls cuts the row at its bottom edge
        size = {"1440x900": "1440x1300", "2880x1800": "2880x2600"}[size]
    tag = "%s_%s_%sx" % (view, theme, scale)
    cfg = os.path.join(out, "cfg_" + tag)
    os.makedirs(os.path.join(cfg, "home"))
    keys = os.path.join(out, tag + ".txt")
    with open(keys, "w") as f:
        f.write("3 move 2 2\n" + script)
    tsv = os.path.join(out, tag + ".tsv")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GL_AUDIT_COVERED="1",
               GRIDLINE_CONFIG_HOME=cfg, HOME=os.path.join(cfg, "home"), GRIDLINE_LANG=lang,
               GRIDLINE_DEV_I18N_TRACE=os.path.join(out, tag + ".trace"))
    r = subprocess.run([app, fixture, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--frames", "40", "--size", size,
                        "--ui-scale", scale, "--dev-input", keys, "--align-audit", tsv, "--screenshot", os.path.join(out, tag + ".ppm")]
                       + (["--light"] if theme == "light" else []) + (["--chan", "%d:misc" % SYNTH] if view == "misc" else []), env=env, capture_output=True, text=True, timeout=300)
    if not os.environ.get("K545_KEEP_SHOTS") and os.path.exists(os.path.join(out, tag + ".ppm")):
        os.remove(os.path.join(out, tag + ".ppm"))
    audit, texts = rows(tsv), rows(tsv + ".texts.tsv")
    if r.returncode != 0 or audit is None or texts is None:
        return tag, ["the app gave no audit (exit %d): %s" % (r.returncode, r.stderr[-300:])]
    ours = {x[0] for x in texts if ("###chan" in x[0] if view == "misc" else x[0].endswith("###Audio clip"))}
    if not ours:
        return tag, ["its window did not draw (windows: %s)" % ", ".join(sorted({x[0] for x in texts}))]
    if PSEUDO:
        return tag, ["still in English '%s'" % left[x[8]] for x in texts if x[0] in ours and x[8] in left]
    bad = ["%s %s" % (x[1], x[4]) for x in audit if x[0] in ours]
    for x in texts:
        if x[0] in ours and "…" in x[8]:
            bad.append("shortened '%s'" % x[8])
        elif x[0] in ours and x[6] != "0":
            bad.append("cut by its clip rectangle '%s'" % x[8])
        if x[0] in ours and x[8] in left:
            bad.append("still in English '%s'" % left[x[8]])
        if x[0] in ours and x[8] in none:
            bad.append("no translation of '%s'" % none[x[8]])
        if x[0] in ours and re.search("[à-þ][A-Z]{2}", x[8]):  # a heading raised byte by byte: "CRêTE"
            bad.append("capitals with a small letter in them '%s'" % x[8])
    return tag, bad


fails = 0
with ThreadPoolExecutor(max_workers=int(os.environ.get("K545_JOBS", "3"))) as pool:
    for tag, bad in pool.map(run, [(v, l) for v in VIEWS for l in LOOKS]):
        fails += len(bad)
        print(("not ok - " if bad else "ok - ") + "%s %s: the Sample editor's text fits%s" % (lang, tag, "".join("\n    " + b for b in bad)))
print("%d findings" % fails)
sys.exit(1 if fails else 0)
