#!/usr/bin/env python3
"""K-668: in Plasma, a name stands level with what shares its row (its value, its field, the button beside it).

On the Links, Setup and Library pages names were drawn from a guessed top edge and sat 1 to 3 px low beside the
fields and values, which stand on the row's own line. Checked at 100 % and 200 %:
  - rows: the boxes of two texts of a row, from Plasma's layout report (GL_PLASMA_LAYOUT_DUMP): their middles differ
    by 1 px at most (in the editor's own units, as every number here; at 200 % one is two pixels of the picture);
  - lines: two texts of one bar stand on one baseline, on the screen's pixels;
  - pairs: equal rows have equal distances between their two lines, on the screen's pixels;
  - fields: the words in the text fields, which ImGui draws, measured in the picture: on the baseline of the text
    beside them, and equally high in equal fields;
  - cards: the last line of Patch's side cards is 11 px or more above the card's edge (it was 8);
  - blocks: in every block of Patch the name, what it is and the number of its links stand on one baseline, at
    100, 125 and 200 % and with the canvas zoomed;
  - icons: no button says "..." in letters.
  k668_plasma_lines_app.py <gridline-app> <out dir>"""
import os
import re
import shutil
import subprocess
import sys

VIEWS = ["links", "setup", "browser"]
# view: (name, the text beside it). Rows with a large mono value are left out: its box is taller than its digits.
ROWS = {
    "links": [("Scaled by", "None"), ("Rise and fall", "Rise"), ("2 of 64 used", "New link")],
    "setup": [("Scale", "Equal temperament"), ("Filter drive", "Leveled"), ("Send to other plugins", "Off")],
    "browser": [("53 sounds", "Read again")],
}
LIMIT = 1.0
# two texts on one baseline
LINES = {"browser": [("53 sounds", "Read again")]}
# (first line, second line) of rows that look alike
PAIRS = {
    "links": [("Filter 1 Freq", "Shape, Filter 1"), ("A WT Pos", "Sources, Layer 1")],
    "setup": [("Value bubbles", "show the value while you drag"), ("Live motion", "animate the pictures while it plays"),
              ("Detail", "Simple folds the extra controls"), ("Window size", "use the plugin window's size menu")],
}


# Patch's blocks: name and what it is (shortened with an ellipsis where the block is narrow)
BLOCKS = {"Layer 1": "Digital Growl", "Root": "Sine", "Filter 1": "Warm Low 24", "Amp": "Env 1", "Drive": "Main", "Dynamics": "Main", "LFO 1": "1/4"}
ZOOMS = (100, 125, 137, 90, 83, 76)


def texts(log, tag):
    """name -> [(x0, y0, x1, y1 in the editor's units, screen x, ink top, ink bottom, baseline)] of one layout report."""
    num = r"([-\d.]+)"
    got = {}
    for m in re.findall(r"PLASMA_RECT %s@\|\d+\|(.*) form %s,%s,%s,%s editor-y %s(?: ink %s,%s,%s line %s)?" % ((tag,) + (num,) * 9), log):
        got.setdefault(m[0], []).append([float(x or "nan") for x in m[1:5] + m[6:]])
    return got


def blocks(app, out, scale, size):
    """zoom -> [(block, word, how far its baseline is from the name's)]"""
    got = {}
    log = run(app, out, scale, size, "patch", ";".join("zoom %d" % z for z in ZOOMS), True)
    for z in ZOOMS:
        t = texts(log, "zoom%d" % z)
        got[z] = []
        for name, what in BLOCKS.items():
            for n in t.get(name, []):
                for word, at in t.items():
                    same = word == what or (word.endswith("\u2026") and len(word) > 2 and what.startswith(word[:-1])) or word in ("1", "2")
                    for w in at if same else []:
                        if 0 < w[0] - n[2] < 160 and abs(w[1] - n[1]) < 8:
                            got[z].append((name, word, round(w[7] - n[7], 1)))
    return got


def run(app, out, scale, size, view, select="", log=False):
    """The texts of a view and its picture; `select`: these actions in Patch; `log`: the report itself instead."""
    d = "%s/%s_%s%s" % (out, scale, view, select.replace(" ", "").replace(";", "_"))
    os.makedirs(d + "/home")
    e = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=d, HOME=d + "/home",
             GL_PLASMA_SERUM_ROOTS=out + "/none", GL_PLASMA_VITAL_ROOTS=out + "/none", GL_PLASMA_LAYOUT_CHECK="1", GL_PLASMA_LAYOUT_DUMP="1",
             GL_PLASMA_PRESET="Wobble Bass", GL_PLASMA_VIEW="synth", GL_PLASMA_VIEWS="synth," + ",".join([view] * 4))
    if select:  # (this box chosen: its side column shows)
        e.update(GL_PLASMA_PATCH_DEV=select, GL_PLASMA_VIEW=view)
        for key in () if log else ("CHECK", "DUMP"):
            del e["GL_PLASMA_LAYOUT_" + key]
        del e["GL_PLASMA_VIEWS"]
    r = subprocess.run([app, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--ui-scale", scale, "--size", size, "--plugin", "gl.plasma", "--frames", "150" if select else "36",
                        "--screenshot", d + "/s.ppm"], env=e, capture_output=True, text=True, timeout=280, errors="replace")
    if log:
        return r.stderr
    got = texts(r.stderr, view)
    f = open(d + "/s.ppm", "rb")
    f.readline()
    w = int(f.readline().split()[0])
    f.readline()
    return got, (w, f.read())


def letters(pic, x0, x1, y0, y1):
    """Top and bottom row of the first letter in a part of the picture."""
    w, px = pic
    x0, x1, y0, y1 = (int(round(v)) for v in (x0, x1, y0, y1))
    lum = [[sum(px[3 * (y * w + x):3 * (y * w + x) + 3]) for x in range(x0, x1)] for y in range(y0, y1)]
    flat = sorted(v for row in lum for v in row)
    ground = flat[len(flat) // 2]
    ink = [[abs(v - ground) > 150 for v in row] for row in lum]
    cols = [x for x in range(x1 - x0) if any(row[x] for row in ink)]
    if not cols:
        return None
    end = cols[0]
    while end + 1 in cols:
        end += 1
    rows = [y for y, row in enumerate(ink) if any(row[cols[0]:end + 1])]
    return y0 + rows[0], y0 + rows[-1]


def cards(pic, k):
    """Patch's side column (its texts are no part of the layout report): for each card the rows between the first letter
    of its last line and the card's edge."""
    w, px = pic
    at = lambda x, y: px[3 * (y * w + x):3 * (y * w + x) + 3]
    far = lambda a, b: max(abs(i - j) for i, j in zip(a, b))
    x, y, out = 1163 * k, 172 * k, []  # (a column inside the cards, left of their words)
    while y < 700 * k:
        end = y
        while end < 700 * k and far(at(x, end + 1), at(x, y)) <= 2:
            end += 1
        if end - y > 40 * k:
            ink = [r for r in range(y, end) if any(far(at(c, r), at(x, y)) > 60 for c in range(1168 * k, 1176 * k))]
            if ink:
                out.append((end - ink[-1]) / k)
        y = end + 1
    return out


def main():
    app, out = sys.argv[1:3]
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out + "/none")
    n = bad = 0

    def check(what, off, limit):
        nonlocal n, bad
        n += 1
        ok = off is not None and off == off and abs(off) <= limit
        bad += not ok
        print("%s - %s: %s" % ("ok" if ok else "FAIL", what, "not found" if off is None or off != off else "%+.1f px" % off))

    for scale, size in (("1", "1600x1100"), ("2", "3200x2200")):
        k, dots = int(scale), {}
        for view in VIEWS:
            got, pic = run(app, out, scale, size, view)
            dots[view] = got
            mid = lambda t: (t[1] + t[3]) / 2

            def beside(a, b):  # the text b right of a, in the same row
                far = [(abs(mid(t) - mid(l)), l, t) for l in got.get(a, []) for t in got.get(b, []) if t[7] != 0 and t[0] > l[2] and abs(mid(t) - mid(l)) < 12]
                return min(far)[1:] if far else None

            tag = "%s %s: " % (scale, view)
            for a, b in ROWS.get(view, []):
                p = beside(a, b)
                check(tag + "'%s' beside '%s'" % (a, b), mid(p[0]) - mid(p[1]) if p else None, LIMIT)
            for a, b in LINES.get(view, []):
                p = beside(a, b)
                check(tag + "'%s' on the line of '%s'" % (a, b), p[0][7] - p[1][7] if p else None, 0)
            gaps = []
            for a, b in PAIRS.get(view, []):
                g = [u[7] - t[7] for t in got.get(a, []) for u in got.get(b, []) if abs(u[0] - t[0]) < 1 and 0 < u[1] - t[1] < 24]
                gaps.append(g[0] if g else None)
            if gaps:
                check(tag + "the two lines of equal rows as far apart (%s)" % ", ".join(str(g) for g in gaps), max(gaps) - min(gaps) if None not in gaps else None, 0)
            if view == "links":  # the search field between "By slot" and the count
                t = got.get("By slot", [None])[0]
                f = letters(pic, (t[4] + 88) * k, (t[4] + 105) * k, (t[7] - 13) * k, (t[7] + 5) * k) if t else None
                check(tag + "'Find a link' on the line of 'By slot'", (f[1] + 1) / k - t[7] if f else None, 0.5)
            if view == "setup":  # three equal fields, each under its name
                at = []
                for name in ("Name", "Made by", "Notes"):
                    t = got.get(name, [None])[0]
                    f = letters(pic, (t[4] + 5) * k, (t[4] + 13) * k, (t[7] + 9) * k, (t[7] + 30) * k) if t else None
                    at.append(round((f[1] + 1) / k - t[7], 2) if f else None)  # (whole picture rows apart: no sums' last digits)
                check(tag + "the words of the three fields as far under their names (%s)" % ", ".join(str(v) for v in at), max(at) - min(at) if None not in at else None, 0)
        room = cards(run(app, out, scale, size, "patch", "select 3")[1], k)
        ok = len(room) == 2 and room[1] >= 11  # (Goes to, Moved by; the box's own card has no words in that column)
        n += 1
        bad += not ok
        print("%s - %s patch: room under the last line of the side cards Goes to and Moved by: %s" % ("ok" if ok else "FAIL", scale, room))
        dots["table"] = run(app, out, scale, size, "table")[0]
        for view, got in dots.items():
            ok = len(got) > 10 and "..." not in got
            n += 1
            bad += not ok
            print("%s - %s %s: three dots are an icon, not letters (%d texts)" % ("ok" if ok else "FAIL", scale, view, len(got)))
    for scale, size in (("1", "1600x1100"), ("1.25", "2000x1375"), ("2", "3200x2200")):
        for z, found in blocks(app, out, scale, size).items():
            off = [f for f in found if f[2] != 0]
            ok = len(found) >= 4 and not off
            n += 1
            bad += not ok
            print("%s - %s patch, canvas at %d %%: name and grey words of a block on one line (%d words)%s" % (
                "ok" if ok else "FAIL", scale, z, len(found), "".join(", %s '%s' %+.1f" % f for f in off)))
    print("%d of %d level" % (n - bad, n))
    return 1 if bad else 0


sys.exit(main())
