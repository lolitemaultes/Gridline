#!/usr/bin/env python3
# Gridline - K-579: the Audio clip window's scope colours read. The "shared by 3 clips" pill, the small words "clip",
# "sample" and "channel" on its cards at 4.5:1 on what is behind them, the captions of the tab groups as well, the
# coloured bars beside them at 3:1, in the Light and the Dark theme; the three scopes' colours stay easy to tell apart,
# also with red-green colour blindness. The colours are read from the picture at 200 %.
#   python3 k579_clip_scope_contrast_app.py <gridline-app> <out dir> <test song>
import json
import math
import os
import shutil
import subprocess
import sys

APP, OUT, DEMO = sys.argv[1:4]
TEXT, BAR = 4.5, 3.0  # WCAG 1.4.3 and 1.4.11
failures = []


def ok(cond, msg):
    print(("ok - " if cond else "FAIL: ") + msg, flush=True)
    if not cond:
        failures.append(msg)


def lum(c):
    v = [q / 255 for q in c]
    v = [q / 12.92 if q <= 0.03928 else ((q + 0.055) / 1.055) ** 2.4 for q in v]
    return 0.2126 * v[0] + 0.7152 * v[1] + 0.0722 * v[2]


def ratio(a, b):
    a, b = lum(a), lum(b)
    return (max(a, b) + 0.05) / (min(a, b) + 0.05)


def shot(tag, theme, layout, tab):
    out = os.path.join(OUT, tag)
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(os.path.join(out, "cfg", "gridline"))
    os.makedirs(os.path.join(out, "home"))
    wav = os.path.join(out, "Take.wav")
    shutil.copy(os.path.join(os.path.dirname(DEMO), "..", "..", "assets", "sounds", "classic", "startup.wav"), wav)
    song = json.load(open(DEMO, encoding="utf-8"))
    root = song.get("song", song)
    root["channels"].insert(0, {"color": 5219296, "gain": 0.8, "id": 60, "mixerTrack": 0, "muted": False, "name": "Take", "pan": 0, "pitch": 0,
                                "plugin": {"type": "gl.sampler", "data": wav, "params": []}})
    for i in range(3):
        root["playlist"].insert(0, {"id": 70 + i, "kind": "audio", "source": 60, "track": 7, "start": 1536 * i, "length": 1536, "pattern": 0, "gain": 1.0})
    root["nextId"] = 100
    path = os.path.join(out, "song.gridline.json")
    json.dump(song, open(path, "w", encoding="utf-8"))
    with open(os.path.join(out, "cfg", "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"theme.mode": theme, "ui.layoutChosen": True, "ui.layoutDev": True, "ui.layout": layout,
                                                             "ui.clipWindowView": "advanced"}}, f)
    with open(os.path.join(out, "in.txt"), "w") as f:
        f.write(f"6 clipeditor dbl 70\n12 clipeditor tab {tab}\n")
        f.writelines(f"{k} move {2 + k % 2} 3\n" for k in range(14, 60))
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_QUIET_WINDOWS="1", GRIDLINE_LANG="en",
               HOME=os.path.join(out, "home"), GRIDLINE_CONFIG_HOME=os.path.join(out, "cfg"), GRIDLINE_CACHE_DIR=os.path.join(out, "cache"))
    ppm, tsv = os.path.join(out, "shot.ppm"), os.path.join(out, "a.tsv")
    r = subprocess.run([APP, path, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "2880x1800", "--ui-scale", "2", "--frames", "60",
                        "--dev-input", os.path.join(out, "in.txt"), "--screenshot", ppm, "--align-audit", tsv], env=env, capture_output=True, text=True, timeout=300)
    ok(r.returncode == 0, f"{tag}: the app ran (rc {r.returncode})")
    data = open(ppm, "rb").read()
    w, h = (int(v) for v in data.split(None, 4)[1:3])
    runs = []
    for ln in open(tsv + ".texts.tsv", encoding="utf-8").read().splitlines()[1:]:
        c = ln.split("\t")
        if len(c) >= 9:
            runs.append((c[8].replace(" ", ""), *(int(2 * float(v)) for v in c[1:5])))
    return w, h, data[-w * h * 3:], runs


# The colour of a text and of what is behind it: the box's most frequent colour, and the one farthest from it.
def inks(img, x, y, tw, th):
    w, h, px, _ = img
    seen = {}
    for yy in range(max(0, y), min(h, y + th)):
        for xx in range(max(0, x), min(w, x + tw)):
            i = (yy * w + xx) * 3
            c = tuple(px[i:i + 3])
            seen[c] = seen.get(c, 0) + 1
    back = max(seen, key=seen.get)
    return max(seen, key=lambda c: ratio(c, back)), back


# The scope bar left of a title: the colour farthest from the face within 24 points, on the title's middle line.
def bar(img, x, y):
    w, _, px, _ = img
    row = [tuple(px[(y * w + xx) * 3:(y * w + xx) * 3 + 3]) for xx in range(max(0, x - 48), x - 4)]
    back = max(set(row), key=row.count)
    return max(row, key=lambda c: ratio(c, back)), back


# How far apart two colours look (CIE76), as seen with normal vision, protanopia and deuteranopia (Machado et al. 2009).
SEEN = {"normal vision": ((1, 0, 0), (0, 1, 0), (0, 0, 1)),
        "protanopia": ((0.152286, 1.052583, -0.204868), (0.114503, 0.786281, 0.099216), (-0.003882, -0.048116, 1.051998)),
        "deuteranopia": ((0.367322, 0.860646, -0.227968), (0.280085, 0.672501, 0.047413), (-0.011820, 0.042940, 0.968881))}
APART = 25.0


def lab(c, eyes):
    v = [q / 255 for q in c]
    v = [q / 12.92 if q <= 0.04045 else ((q + 0.055) / 1.055) ** 2.4 for q in v]
    r, g, b = (min(1.0, max(0.0, sum(m * q for m, q in zip(row, v)))) for row in SEEN[eyes])
    f = [t ** (1 / 3) if t > 0.008856 else 7.787 * t + 16 / 116 for t in ((0.4124 * r + 0.3576 * g + 0.1805 * b) / 0.95047, 0.2126 * r + 0.7152 * g + 0.0722 * b,
                                                                       (0.0193 * r + 0.1192 * g + 0.9505 * b) / 1.08883)]
    return 116 * f[1] - 16, 500 * (f[0] - f[1]), 200 * (f[1] - f[2])


WORDS = {"sharedby3clips", "clip", "sample", "channel", "THISCLIP", "THESAMPLE", "THECHANNEL"}
BARS = {"THISCLIP", "THESAMPLE", "THECHANNEL", "FADES", "OUTPUT", "LEVEL", "FILE"}
for theme in ("light", "dark"):
    seen, cols = set(), {}
    for tab in (0, 2):  # the clip's own tab and the sample's
        img = shot(f"{theme}_{tab}", theme, "studio", tab)
        for name, x, y, tw, th in img[3]:
            if name in BARS:
                col, back = bar(img, x, y + th // 2)
                r = ratio(col, back)
                if name.startswith("TH"):
                    cols[name] = col
                ok(r >= BAR, f"{theme}, tab {tab}: the bar of \"{name}\" shows at {r:.2f}:1 ({col} on {back})")
            if name not in WORDS:
                continue
            text, back = inks(img, x, y, tw, th)
            r = ratio(text, back)
            seen.add(name)
            if name in ("clip", "sample", "channel"):
                cols[name] = text
            ok(r >= TEXT, f"{theme}, tab {tab}: \"{name}\" reads at {r:.2f}:1 ({text} on {back})")
    ok(WORDS <= seen, f"{theme}: the pill, the captions and the cards' words were read ({sorted(seen)})")
    for names in (("THISCLIP", "THESAMPLE", "THECHANNEL"), ("clip", "sample", "channel")):
        for eyes in SEEN:
            d = min(math.dist(lab(cols[a], eyes), lab(cols[b], eyes)) for a in names for b in names if a < b)
            ok(d >= APART, f"{theme}: the {'bars' if names[0] == 'THISCLIP' else 'words'} of the three scopes are {d:.0f} apart with {eyes}")
print("k579_clip_scope_contrast_app: " + ("all passed" if not failures else f"{len(failures)} failed"))
sys.exit(1 if failures else 0)
