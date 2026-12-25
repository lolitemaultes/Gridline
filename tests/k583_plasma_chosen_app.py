#!/usr/bin/env python3
"""K-583 (the K-542 rule, user 12-17): a chosen part in Plasma's editor is a soft tint with lit text and no lit border.

Opens Plasma's pages (hidden, own settings, 200 percent, Dark and Light), finds each chosen word in the text list of
--align-audit and measures the drawn frame round it: from the word outwards the face keeps one colour up to its edge, and
the first pixels past that edge are not more orange than the face (an outline would be). The face stands off its track as
the shared segmented bar's does (PAT in the transport; printed), the word reads on it at 4.5:1, and every chosen part of a look has one tone.

    k583_plasma_chosen_app.py <gridline-app> <out dir>
"""
import json
import os
import shutil
import subprocess
import sys

# page: (word as --align-audit writes it, which one from the top, its height at 100 percent, at least)
PAGES = {
    "routing": [("Filters", 0, 9), ("Out", 1, 9)],
    "open:filter1": [("Layer1", 0, 14), ("Out", 0, 14)],
    "arp": [("Arpeggiator", 0, 14), ("Arp1", 0, 9), ("Beats", 0, 9)],
    "open:root": [("Sine", 0, 9), ("Out", 0, 14)],
    "voices": [("Clip1", 0, 9)],
    "library": [("Allfactory", 0, 9)],
}


def lum(c):
    v = [x / 255 for x in c]
    v = [x / 12.92 if x <= 0.03928 else ((x + 0.055) / 1.055) ** 2.4 for x in v]
    return 0.2126 * v[0] + 0.7152 * v[1] + 0.0722 * v[2]


def contrast(a, b):
    a, b = sorted((lum(a), lum(b)), reverse=True)
    return (a + 0.05) / (b + 0.05)


def frame(path):
    d = open(path, "rb").read()
    head = d.split(b"\n", 3)
    w, h = (int(x) for x in head[1].split())
    p = head[3]
    return lambda x, y: tuple(p[(int(y) * w + int(x)) * 3 : (int(y) * w + int(x)) * 3 + 3])


def measure(px, x, y, w, h, up=0, left=6):
    """The face's colour, the ring just past its left, top and bottom edge, what lies beyond, and the word's contrast."""
    cy = y + h / 2 - up  # (a tile's name stands under it: its face is above the word)
    face = px(x - left, cy)
    diff = lambda c: max(abs(i - j) for i, j in zip(c, face))
    ring, beyond = [], []
    for sx, sy, dx, dy in ((x - left, cy, -1, 0), (x - left, cy, 0, -1), (x - left, cy, 0, 1)):
        n = 0
        while diff(px(sx + dx * n, sy + dy * n)) <= 6 and n < 200:
            n += 1
        ring += [px(sx + dx * (n + k), sy + dy * (n + k)) for k in range(5)]
        beyond.append(px(sx + dx * (n + 3), sy + dy * (n + 3)))
    ink = max((px(x + i, y + j) for i in range(int(w)) for j in range(int(h))), key=lambda c: contrast(c, face))
    return face, ring, beyond, contrast(ink, face)


def main():
    app, out = sys.argv[1:3]
    shutil.rmtree(out, ignore_errors=True)
    bad, n = [], 0
    for look in ("dark", "light"):
        tones = set()
        for page, words in PAGES.items():
            d = "%s/%s_%s" % (out, page.replace(":", "_"), look)
            os.makedirs(d + "/cfg/gridline")
            os.makedirs(d + "/home")
            os.makedirs(d + "/none")
            json.dump({"format": "gridline-settings", "values": {"theme.mode": look, "ui.layoutChosen": True, "ui.layout": "studio"}}, open(d + "/cfg/gridline/settings.json", "w"))
            e = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_LANG="en", HOME=d + "/home",
                     GRIDLINE_CONFIG_HOME=d + "/cfg", GRIDLINE_CACHE_DIR=d + "/cache", GL_PLASMA_SERUM_ROOTS=d + "/none", GL_PLASMA_VIEW=page)
            r = subprocess.run([app, "--plugin", "gl.plasma", "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "3200x2200", "--ui-scale", "2",
                                "--frames", "60", "--screenshot", d + "/s.ppm", "--align-audit", d + "/a.tsv"], env=e, capture_output=True, text=True, timeout=300, errors="replace")
            if r.returncode or not os.path.exists(d + "/s.ppm"):
                bad.append("%s %s: the app failed (%d)" % (page, look, r.returncode))
                continue
            px = frame(d + "/s.ppm")
            os.remove(d + "/s.ppm")
            rows = [l.rstrip("\n").split("\t") for l in open(d + "/a.tsv.texts.tsv", encoding="utf-8", errors="replace")]
            rows = [(l[0], [float(v) * 2 for v in l[1:5]], l[-1]) for l in rows if len(l) > 8 and l[1][:1].isdigit()]
            shared = [b for win, b, t in rows if win == "##topbar" and t == "PAT"]
            f0, _, by0, _ = measure(px, *shared[0])
            want = max(contrast(f0, b) for b in by0)
            for word, k, tall in words:
                n += 1
                at = sorted((b for win, b, t in rows if "Plasma" in win and t == word and b[3] >= tall * 2), key=lambda b: (b[1] // 16, b[0]))  # (rows from the top, then from the left)
                name = "%s %s, %s" % (page, look, word)
                if len(at) <= k:
                    bad.append(name + ": not drawn")
                    continue
                face, ring, beyond, read = measure(px, *at[k], up=40 if word == "Sine" else 0, left=46 if word == "Allfactory" else 6)  # (left of the folder)
                warm = lambda c: c[0] - c[2]
                lit = [c for c in ring if warm(c) > warm(face) + 12]
                off = max(contrast(face, b) for b in beyond)
                print("%s: face %s, edge %s, face to track %.2f (shared %.2f), word %.2f" % (name, face, max(ring, key=warm), off, want, read))
                if page != "open:filter1":
                    tones.add(face)
                if warm(face) < 12:
                    bad.append(name + ": the chosen part has no tint")
                if lit:
                    bad.append(name + ": a lit border round the chosen part %s" % (lit[0],))
                if read < 4.5 and page != "open:filter1" and word != "Sine":  # (that filter is off: its page is dimmed; Sine is not on its tile)
                    bad.append(name + ": the word reads at %.2f:1 only" % read)
        if len(tones) != 1:
            bad.append("%s: the chosen parts have %d tones: %s" % (look, len(tones), sorted(tones)))
    print("\n".join(bad))
    print("%d chosen parts, %d findings" % (n, len(bad)))
    return 1 if bad or not n else 0


sys.exit(main())
