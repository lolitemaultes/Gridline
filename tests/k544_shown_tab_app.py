#!/usr/bin/env python3
"""Gridline - GSF: the shown tab of a row of tabs has a soft tint and no orange bar beside it, and the thumb of the
Playlist's scrollers can be seen on its rail in Light (it was 1.1:1).

Tabs of the Browser, of Settings and of the focused pane, Dark and Light; in high contrast the bar stays (on and off differ
by more than colour). Usage: k544_shown_tab_app.py <gridline-app> <project> <out dir>"""
import json
import os
import shutil
import subprocess
import sys

app, song, out = sys.argv[1:4]
shutil.rmtree(out, ignore_errors=True)
bad = n = 0


def ok(cond, what):
    global bad, n
    n += 1
    bad += not cond
    print("%s %d - %s" % ("ok" if cond else "not ok", n, what))


class Picture:
    def __init__(self, path):
        head, size, _, self.px = open(path, "rb").read().split(b"\n", 3)
        self.w, self.h = map(int, size.split())

    def at(self, x, y):
        i = (int(y) * self.w + int(x)) * 3
        return self.px[i], self.px[i + 1], self.px[i + 2]


def contrast(a, b):
    def lum(c):
        v = [x / 255 / 12.92 if x / 255 <= 0.04045 else ((x / 255 + 0.055) / 1.055) ** 2.4 for x in c]
        return 0.2126 * v[0] + 0.7152 * v[1] + 0.0722 * v[2]
    a, b = sorted((lum(a), lum(b)))
    return (b + 0.05) / (a + 0.05)


def run(tag, theme, extra=()):
    d = os.path.abspath(os.path.join(out, tag))
    os.makedirs(d + "/gridline")
    os.makedirs(d + "/home")
    shutil.copy(song, d + "/song.gridline.json")
    json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": "studio", "theme.mode": theme, "ui.darkTheme": theme.endswith("dark")}},
              open(d + "/gridline/settings.json", "w", encoding="utf-8"))
    open(d + "/in.txt", "w", encoding="utf-8").write("5 toasts clear\n6 a11y tree on\n8 layout open Playlist\n40 a11y tree dump %s/tree.txt\n" % d)
    env = dict(os.environ, CI="1", SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=d, HOME=d + "/home")
    r = subprocess.run([app, d + "/song.gridline.json", *extra, "--hidden", "--no-ui-sounds", "--no-update-check", "--size", "1440x900", "--frames", "50",
                        "--dev-input", d + "/in.txt", "--screenshot", d + "/x.ppm"], env=env, capture_output=True, text=True, timeout=240)
    ok(r.returncode == 0 and os.path.exists(d + "/tree.txt"), tag + ": the app ran")
    tabs = []
    for line in open(d + "/tree.txt", encoding="utf-8").read().splitlines():
        f = line.split("\t")
        if len(f) > 5 and f[2] == "tab" and "selected" in f[5]:
            tabs.append((f[1], [int(float(v)) for v in f[-1].split(",")]))
    return Picture(d + "/x.ppm"), tabs


def bar(p, box):  # the longest run of plain orange in the tab (a letter has a few pixels, the bar the tab's width)
    best = 0
    for y in range(box[1], box[3]):
        here = 0
        for x in range(box[0], box[2]):
            r, g, b = p.at(x, y)
            here = here + 1 if r - b > 110 and r > g + 40 else 0
            best = max(best, here)
    return best


def near(a, b, d=3):
    return all(abs(x - y) <= d for x, y in zip(a, b))


shown = {}
for theme in ("dark", "light", "high-dark"):
    for page, extra in (("browser", ()), ("settings", ("--show", "settings:5"))):
        p, tabs = run(theme + "_" + page, theme, extra)
        tabs = [t for t in tabs if ("rowser" in t[0]) == (page == "browser")]
        ok(bool(tabs), "%s %s: a shown tab" % (theme, page))
        for name, box in tabs[:1]:
            got = bar(p, box)
            if theme.startswith("high"):
                ok(got >= 12, "%s %s: high contrast keeps the bar (%d px)" % (theme, page, got))
            else:
                ok(got <= 8, "%s %s: no orange bar beside the shown tab (longest run %d px)" % (theme, page, got))
                r, g, b = p.at(box[0] + 5, box[1] + 5)
                rest = p.at(box[2] + 4, box[1] + 5)
                ok(r - b > rest[0] - rest[2] + 15, "%s %s: the shown tab is tinted (%s beside %s)" % (theme, page, (r, g, b), rest))
        if page == "settings":
            box = tabs[0][1]
            ok(near(p.at(box[0] + 5, box[1] + 5), shown[theme]), "%s: ... and so has the tab of Settings (%s)" % (theme, p.at(box[0] + 5, box[1] + 5)))
        if page == "browser":  # the focused pane's tab (Playlist) and the Playlist's upright scroller
            got = bar(p, (226, 50, 306, 78))
            ok(got >= 12 if theme.startswith("high") else got <= 8, "%s pane tab: %s (%d px)" % (theme, "bar kept" if theme.startswith("high") else "no orange bar", got))
            ok(near(p.at(232, 60), p.at(8, 122)), "%s: the pane's tab and the Browser's have one tint (%s, %s)" % (theme, p.at(232, 60), p.at(8, 122)))
            shown[theme] = p.at(8, 122)
            ink = max((p.at(x, y) for x in range(236, 280) for y in range(56, 74)), key=lambda c: contrast(c, p.at(232, 60)))
            ok(ink[0] - ink[2] > 60, "%s: the pane tab's name has lit ink (%s)" % (theme, ink))
            ok(contrast(ink, p.at(232, 60)) >= 4.4, "%s: ... and reads on its tint (%.2f:1)" % (theme, contrast(ink, p.at(232, 60))))
            line = [p.at(700, y) for y in range(70, 82)]  # right of the tabs: no tint runs along the pane's upper edge
            ok(max(q[0] - q[2] for q in line) <= 8, "%s pane: no tinted line along the bar (%s)" % (theme, max(line, key=lambda q: q[0] - q[2])))
            if not theme.startswith("high"):
                c = contrast(p.at(350, 160), p.at(350, 860))
                ok(c >= 1.6, "%s: the scroller's thumb is seen on its rail (%.2f:1)" % (theme, c))
print("1..%d" % n)
sys.exit(1 if bad else 0)
