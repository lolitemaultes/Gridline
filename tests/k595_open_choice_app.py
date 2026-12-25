#!/usr/bin/env python3
# Gridline - K-595: the open one looks open. The Performance window's tabs: the open page's tab stands out from the strip,
# the closed one does not, on either page. The AI assistant activity window: Read only, Propose and Allow changes are one
# joined control (no edge between two that are off). Dark and Light; read from the picture. In the Tracker's narrow
# Performance panel the plugin list shows every name and place whole (wrapped).
#   python3 k595_open_choice_app.py <gridline-app> <out dir> <test song>
import json
import os
import shutil
import subprocess
import sys

APP, OUT, SONG = (os.path.abspath(p) for p in sys.argv[1:4])
failures = 0


def ok(cond, msg):
    global failures
    print(("ok - " if cond else "FAIL: ") + msg, flush=True)
    failures += 0 if cond else 1


def shot(tag, theme, window, script, layout="studio", rename=None, scale=1, chords=False):
    out = os.path.join(OUT, tag)
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(os.path.join(out, "cfg", "gridline"))
    os.makedirs(os.path.join(out, "home"))
    with open(os.path.join(out, "cfg", "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"theme.mode": theme, "ui.layoutChosen": True, "ui.layout": layout}}, f)
    song = json.load(open(SONG, encoding="utf-8"))
    if rename:
        root = song.get("song", song)
        root["channels"][0]["name"] = rename
        for track in root["mixer"]:  # the channels alone: every row fits on the page, whatever the load sorts first
            track["slots"] = []
    if chords:  # every channel the same name, the effects kept: the table is longer than the panel and has a scroll bar
        for channel in song.get("song", song)["channels"]:
            channel["name"] = "Chords"
    with open(os.path.join(out, "song.gridline.json"), "w", encoding="utf-8") as f:
        json.dump(song, f)
    with open(os.path.join(out, "in.txt"), "w") as f:
        f.write(script)
        f.writelines(f"{k} move {2 + k % 2} 3\n" for k in range(40, 60))
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_QUIET_WINDOWS="1", GRIDLINE_LANG="en",
               HOME=os.path.join(out, "home"), GRIDLINE_CONFIG_HOME=os.path.join(out, "cfg"), GRIDLINE_CACHE_DIR=os.path.join(out, "cache"))
    ppm, tsv = os.path.join(out, "shot.ppm"), os.path.join(out, "a.tsv")
    r = subprocess.run([APP, os.path.join(out, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", f"{1440 * scale}x{900 * scale}", "--ui-scale", str(scale), *(["--show", window] if window else []), "--frames", "60",
                        "--dev-input", os.path.join(out, "in.txt"), "--screenshot", ppm, "--align-audit", tsv], env=env, capture_output=True, text=True, timeout=300)
    ok(r.returncode == 0, f"{tag}: the app ran (rc {r.returncode})")
    data = open(ppm, "rb").read()
    w, h = (int(v) for v in data.split(None, 4)[1:3])
    px = data[-w * h * 3:]
    texts, every = {}, []
    for ln in open(tsv + ".texts.tsv", encoding="utf-8").read().splitlines()[1:]:
        c = ln.split("\t")
        if len(c) >= 9:
            every.append((c[0].split("###")[0], c[8].replace(" ", "")))
            texts.setdefault((c[0].split("###")[0], c[8].replace(" ", "")), [float(v) for v in c[1:5]])
    texts["all"] = every
    return texts, lambda x, y: tuple(px[(int(y) * w + int(x)) * 3:(int(y) * w + int(x)) * 3 + 3])


def apart(a, b):
    return max(abs(p - q) for p, q in zip(a, b))


for theme in ("dark", "light"):
    script = ""
    for page in ("Engine", "Plugins"):
        tag = f"tabs_{theme}_{page}"
        texts, at = shot(tag, theme, "performance", script)
        e, p = (texts.get(("Performance", n)) for n in ("Engine", "Plugins"))
        ok(bool(e and p), f"{tag}: both tab names are there")
        if not (e and p):
            continue
        y = e[1] + e[3] / 2
        script = f"20 sdlmove {int(p[0] + p[2] / 2)} {int(y)}\n24 sdldown 0\n26 sdlup 0\n"  # the second run clicks Plugins
        ok((("Performance", "ENGINE") in texts) == (page == "Engine"), f"{tag}: the {page} page is open")
        strip = at(p[0] + p[2] + 60, y)
        face = {n: apart(at(t[0] - 4, y), strip) for n, t in (("Engine", e), ("Plugins", p))}
        other = "Plugins" if page == "Engine" else "Engine"
        ok(face[page] >= 4, f"{tag}: the open tab has a face of its own ({face[page]} from the strip)")
        ok(face[other] == 0, f"{tag}: the closed tab has none ({face[other]})")
    tag = f"assistants_{theme}"
    texts, at = shot(tag, theme, "mcplog", "")
    row = [texts.get(("AI assistant activity", n)) for n in ("Assistantsmay", "Readonly", "Propose", "Allowchanges")]
    ok(all(row), f"{tag}: the three choices are there")
    if all(row):
        # Propose and Allow changes are both off: one face from the end of the one name to the start of the other.
        y = row[2][1] + row[2][3] / 2
        between = [at(x, y) for x in range(int(row[2][0] + row[2][2]) + 2, int(row[3][0]) - 2)]
        step = max(apart(c, between[0]) for c in between)
        ok(step <= 2, f"{tag}: Propose and Allow changes share one face, no edge between them (step {step})")

# The Tracker's panel: the Plugins page's first column. (The found text places are in points, clicks in pixels.)
OPEN = "8 layout open Performance\n"
for scale in (1, 2):
    tag = f"tracker_{scale}00"
    texts, _ = shot(f"{tag}_find", "dark", "", OPEN, "tracker", None, scale)
    tab = texts.get(("Performance", "Plugins"))
    ok(bool(tab), f"{tag}: the Plugins tab is there")
    if not tab:
        continue
    click = OPEN + f"24 sdlmove {int((tab[0] + tab[2] / 2) * scale)} {int((tab[1] + tab[3] / 2) * scale)}\n28 sdldown 0\n32 sdlup 0\n"
    texts, _ = shot(f"{tag}_plugins", "dark", "", click, "tracker", "Kick with a long name", scale)
    column = "".join(t for w, t in texts["all"] if w == "Performance")
    for want in ("Channel:Openhat", "Channel:Kickwithalongname"):
        ok(want in column, f"{tag}: {want} is shown whole")
    ok(("Performance", "Channel:Openhat") not in texts["all"], f"{tag}: a place wider than the column wraps")
    texts, _ = shot(f"{tag}_fits", "dark", "", click, "tracker", None, scale, True)
    ok(("Performance", "Channel:Chords") in texts["all"] and ("Performance", "Channel:") not in texts["all"],
       f"{tag}: a place that fits up to the column's edge stays on one line")
print(f"k595_open_choice_app: {failures} failed")
sys.exit(1 if failures else 0)
