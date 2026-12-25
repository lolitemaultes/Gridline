#!/usr/bin/env python3
# Gridline - K-547: every dropdown shows its value whole. The app runs hidden on the test song at 100% and
# 200% and opens the windows that hold dropdowns (the render sheet, Export, every Settings page, Master,
# the plugin manager, Groove, Live pads; then the audio clip editor, the Tracker layout, the piano roll and the
# setup wizard); "combofit" then lists every dropdown whose value (every item of
# a list dropdown, the shown value of the others) plus the frame padding on both sides and the arrow box
# did not fit the width it was drawn at, or that the shared dropdown cut with an ellipsis.
#   C-1 at 100% and 200%, in English, German and French: none.
#   C-2 in German and French, values the catalogues translate are shown translated (Settings, Channel rack).
#   K547_COMBOFIT_TABLE=<file>: also writes every dropdown seen (fitting or not) with its width and need.
#   python3 k547_combofit_app.py <gridline-app> <test_song.gridline.json> <out dir>
import json
import os
import re
import struct
import wave
import shutil
import subprocess
import sys

app, song, out = sys.argv[1:4]
fails = checks = 0


def check(ok, what):
    global fails, checks
    checks += 1
    print(("ok - " if ok else "not ok - ") + what)
    if not ok:
        fails += 1


shutil.rmtree(out, ignore_errors=True)
os.makedirs(os.path.join(out, "home"))
fixture = os.path.join(out, "song.gridline.json")
shutil.copy(song, fixture)
# a sampler channel playing a short stereo file, for the audio clip editor
wav = os.path.join(out, "tone.wav")
with wave.open(wav, "wb") as w:
    w.setnchannels(2), w.setsampwidth(2), w.setframerate(44100)
    w.writeframes(b"".join(struct.pack("<hh", int(8000 * ((k // 50) % 2 * 2 - 1)), 0) for k in range(44100)))
with open(song, encoding="utf-8") as f:
    d = json.load(f)
cid = int(d.get("nextId", 1000))
d["nextId"] = cid + 1
d["channels"].append({"id": cid, "name": "Tone", "gain": 0.8, "pan": 0, "pitch": 0, "muted": False, "mixerTrack": 0, "color": 5219296,
                      "plugin": {"type": "gl.sampler", "data": wav, "params": []}})
clipsong = os.path.join(out, "clip.gridline.json")
with open(clipsong, "w", encoding="utf-8") as f:
    json.dump(d, f)
WINDOWS = ["export"] + ["settings:%d" % k for k in range(14)] + ["master", "plugins", "groove", "livepads"]
RUNS = {
    "sheet": ["8 render sheet rows 0", "10 render dest audioclip", "30 render dest file", "50 combofit"],
    "clip": ["10 clipeditor channel %d" % cid, "40 combofit"],
    "tracker": ["40 combofit"],
    "piano": ["40 combofit"],
    "wizard": ["10 wizard step 2", "25 wizard step 3", "40 wizard step 4", "60 combofit"],
    "windows": ["%d show %s" % (10 + 12 * k, w) for k, w in enumerate(WINDOWS)] + ["%d combofit" % (14 + 12 * len(WINDOWS))],
}
# values shown in English although de.po / fr.po translate them (K-547 combo audit, 12-18)
WANT = {
    "de": {("Settings", "##dev"): "Systemstandard", ("Settings", "##indev"): "Keine", ("Settings", "##midiout"): "Keine",
           ("Settings", "##omni"): "Aus", ("Settings", "##sync"): "Aus", ("Channel rack", "##group"): "Alle",
           ("Settings", "##syncsrc"): "Intern", ("Settings", "##mcplisten"): "Nur dieser Computer"},
    "fr": {("Settings", "##dev"): "Par défaut du système", ("Settings", "##indev"): "Aucun", ("Settings", "##midiout"): "Aucun",
           ("Channel rack", "##group"): "Tout",
           ("Settings", "##syncsrc"): "Interne", ("Settings", "##mcplisten"): "Cet ordinateur seulement"},
}
table = []
LANGS = sys.argv[4].split(",") if len(sys.argv) > 4 else ["en", "de", "fr"]  # (K-545: es, ja and pt_BR are cases of their own)
for lang in LANGS:
  for scale in ("1", "2"):
    for tag, lines in RUNS.items():
        lines = lines[:-1] + [lines[-1] + " all"]
        name = "%s-%s-%s" % (tag, lang, scale)
        sc = os.path.join(out, name + ".txt")
        with open(sc, "w") as f:
            f.write("\n".join(lines) + "\n")
        last = int(lines[-1].split()[0])
        env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_CONFIG_HOME=os.path.join(out, "cfg-" + name),
                   HOME=os.path.join(out, "home"))
        extra = {"tracker": ["--layout", "tracker"], "piano": ["--show", "piano"], "wizard": ["--show", "wizard"]}.get(tag, [])
        r = subprocess.run([app, clipsong if tag == "clip" else fixture] + extra + ["--hidden", "--no-ui-sounds", "--no-update-check", "--size", "1440x1200", "--ui-scale", scale, "--lang", lang,
                            "--frames", str(last + 5), "--dev-input", sc], env=env, capture_output=True, text=True, timeout=600)
        with open(os.path.join(out, name + ".log"), "w") as f:
            f.write(r.stdout + "\n" + r.stderr)
        m = re.search(r"COMBOFIT (\d+)\n((?:.*\|.*\n)*)", r.stdout)
        if r.returncode != 0 or not m:
            check(False, "C-1 %s %s at %s00%%: the app ran its script (exit %d; see %s.log)" % (tag, lang, scale, r.returncode, name))
            continue
        rows = [x for x in m.group(2).strip().split("\n") if x]
        for x in rows:
            table.append("%s\t%s00%%\t%s" % (lang, scale, x))
        # C-2: a value the catalogue translates is shown translated (the catalogue's own text, existing msgids only)
        want = WANT.get(lang, {})
        for x in rows:
            parts = [p.strip() for p in x.split("|")]
            key = (parts[0], parts[1])
            if key in want:
                check(parts[3] == want[key], "C-2 %s %s at %s00%%: %s %s shows %r (the catalogue: %r)" % (tag, lang, scale, key[0], key[1], parts[3], want[key]))
        bad = [x for x in rows if x.endswith(" MISS") or " MISS |" in x]
        check(not bad, "C-1 %s %s at %s00%%: every dropdown shows its value whole (%d seen, %d do not%s)" %
              (tag, lang, scale, len(rows), len(bad), (":\n    " + "\n    ".join(bad)) if bad else ""))
if os.environ.get("K547_COMBOFIT_TABLE"):
    with open(os.environ["K547_COMBOFIT_TABLE"], "w") as f:
        f.write("\n".join(table) + "\n")

print("1..%d" % checks)
sys.exit(1 if fails else 0)
