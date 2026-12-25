#!/usr/bin/env python3
"""Gridline - every kind of button sets its label at the same height (K-596, found by the K-321 track): a plain
button, the main one and the red one in one row, with a word, and the plain and the main one with an icon label.
In the Studio and the Tracker layout, in every control look, at 100, 125, 150 and 200 %. Reads where the app put
the label's last quad (dev menu "buttonrow"). Fail-first in the Tracker layout: the main and the red button left
their word to Dear ImGui, 1 px lower. (An icon is fitted to whole screen pixels, so it may be one screen pixel taller on one
of the two buttons: its middle is compared, to half a screen pixel.)
Below them, a joined switch with a width for each segment (SetNextSegmentedWidths) keeps those widths.

    python3 k596_button_row_app.py <gridline-app> <out dir>
"""
import os, re, shutil, subprocess, sys

app, out = sys.argv[1], os.path.abspath(sys.argv[2])
passed = failed = 0


def ok(cond, msg):
    global passed, failed
    print(("ok - " if cond else "FAIL: ") + msg)
    passed, failed = passed + bool(cond), failed + (not cond)


shutil.rmtree(out, ignore_errors=True)
for layout in ("studio", "tracker"):
    for look in ("slate", "graphite", "lumen", "hairline"):
        for scale in (1, 1.25, 1.5, 2):
            tag = "%s_%s_%d" % (layout, look, round(scale * 100))
            d = os.path.join(out, tag)
            os.makedirs(os.path.join(d, "home"))
            os.makedirs(os.path.join(d, "gridline"))
            with open(os.path.join(d, "gridline", "settings.json"), "w") as f:
                f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "%s"}}' % layout)
            env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all",
                       GRIDLINE_CONFIG_HOME=d, HOME=os.path.join(d, "home"))
            r = subprocess.run([app, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--look", look,
                                "--size", "%dx%d" % (round(900 * scale), round(600 * scale)), "--ui-scale", str(scale),
                                "--frames", "14", "--menu", "buttonrow",
                                "--screenshot", os.path.join(d, "x.ppm"), "--align-audit", os.path.join(d, "a.tsv")], env=env, capture_output=True, text=True, timeout=300)
            rows = {(m[1], m[2]): (float(m[3]), float(m[4]), float(m[5]))
                    for m in re.finditer(r"^buttonrow (\w+) (\w+) (\S+) (\S+) of (\S+)$", r.stdout, re.M)}
            if r.returncode or len(rows) != 5:
                ok(False, "%s: the row was drawn (exit %d, %d of 5 buttons) %s" % (tag, r.returncode, len(rows), r.stderr[-300:]))
                continue
            # the joined switch below them: its segments are 40, 90 and 60 wide, side by side, each word in its middle
            os.remove(os.path.join(d, "x.ppm"))
            read = lambda n: [c.split("\t") for c in open(os.path.join(d, n), encoding="utf-8").read().splitlines()[1:]]
            words = {c[8]: [float(v) for v in c[1:5]] for c in read("a.tsv.texts.tsv") if c[8] in ("Aa", "Middle", "Bb")}
            mids = [words[w][0] + words[w][2] / 2 for w in ("Aa", "Middle", "Bb") if w in words]
            gaps = [b - a for a, b in zip(mids, mids[1:])]
            ok(len(gaps) == 2 and abs(gaps[0] - 65) <= 1 and abs(gaps[1] - 75) <= 1,
               "%s: a joined switch's own segment widths hold (its words %s apart, 65 and 75 expected)" % (tag, ["%.1f" % g for g in gaps]))
            for kind, label in (("main", "word"), ("red", "word"), ("main", "icon")):
                a, b = rows["plain", label], rows[kind, label]
                inside = 0 <= b[0] < b[1] <= b[2]
                level = all(abs(x - y) < 0.01 for x, y in zip(a[:2], b[:2])) if label == "word" else abs(a[0] + a[1] - b[0] - b[1]) / 2 <= 0.55 / scale
                ok(inside and level and a[2] == b[2],
                   "%s: the %s button's %s stands as the plain one's (%.2f..%.2f, plain %.2f..%.2f, height %.2f)" % (tag, kind, label, b[0], b[1], a[0], a[1], b[2]))
print("%d checks passed, %d failed" % (passed, failed))
sys.exit(1 if failed else 0)
