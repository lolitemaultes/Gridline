#!/usr/bin/env python3
"""K-94: three measures in the Export audio window's picture, at 100 and 200 %.
 - the Example box: the letters stand as far from its top as from its bottom, with two lines, a wrapped second line and one line;
 - the narrow window (it scrolls): the cards' outlines are whole at the top and at the right, 8 px stay free before the scroll bar.
 - a name's pieces: the same gap before and after a text between two of them;
   k094_export_box_app.py <gridline-app> <test_song.gridline.json> <out dir>"""
import os, shutil, subprocess, sys

APP, DEMO, OUT = sys.argv[1:4]
bad = 0


def check(good, name, seen=""):
    global bad
    bad += not good
    print(("ok - " if good else "FAIL: ") + name + ("" if good else "  (%s)" % (seen,)), flush=True)


class Picture:
    def __init__(self, path):
        data = open(path, "rb").read()
        head = data.split(b"\n", 3)
        self.w, self.h = map(int, head[1].split())
        self.px = head[3]

    def at(self, x, y):
        i = 3 * (int(y) * self.w + int(x))
        return tuple(self.px[i:i + 3])


def apart(a, b):
    return max(abs(x - y) for x, y in zip(a, b))


def run(tag, scale, size, script, lang="en"):
    out = os.path.join(OUT, "%s_%d" % (tag, scale))
    os.makedirs(os.path.join(out, "gridline"))
    open(os.path.join(out, "gridline", "settings.json"), "w").write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true}}\n')
    open(os.path.join(out, "in.txt"), "w").write("5 toasts clear\n8 exportdlg open\n" + script)
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=out, HOME=out, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1")
    r = subprocess.run([APP, DEMO, "--lang", lang, "--ui-scale", str(scale), "--size", "%dx%d" % (size[0] * scale, size[1] * scale), "--hidden",
                        "--no-ui-sounds", "--no-update-check", "--frames", "40", "--dev-input", os.path.join(out, "in.txt"),
                        "--align-audit", os.path.join(out, "a.tsv"), "--screenshot", os.path.join(out, "s.ppm")],
                       env=env, capture_output=True, text=True, timeout=240)
    pic = Picture(os.path.join(out, "s.ppm"))
    os.remove(os.path.join(out, "s.ppm"))

    def rows(kind, window="###render\t"):
        return [l.split("\t") for l in open(os.path.join(out, "a.tsv.%s.tsv" % kind), encoding="utf-8").read().splitlines() if window in l]
    return pic, rows


def example(tag, scale, script, lines, lang="en"):
    name = "%s, %d %%: " % (tag, 100 * scale)
    pic, rows = run("box_" + tag.replace(" ", "_"), scale, (1440, 900), script, lang)
    texts = rows("texts")
    first = next(i for i, r in enumerate(texts) if r[8].endswith(".wav"))
    x, y = float(texts[first][1]) * scale, float(texts[first][2]) * scale
    # the box around the words: its fill, going up and down beside them (the words start 8 px in)
    side = x - 4 * scale
    fill = pic.at(side, y + 4 * scale)
    top = bottom = int(y + 4 * scale)
    while apart(pic.at(side, top - 1), fill) < 4:
        top -= 1
    while apart(pic.at(side, bottom + 1), fill) < 4:
        bottom += 1
    ink = [r for r in range(top, bottom + 1) if any(apart(pic.at(c, r), fill) > 40 for c in range(int(x), int(x) + 230 * scale))]
    above, below = ink[0] - top, bottom - ink[-1]
    if lines == 2:  # the pieces of "Each part": Project, a dash, Number, a space, Track
        pieces = [[float(v) for v in r[1:5]] for r in rows("items") if abs(float(r[4]) - 18) < 0.6]
        last = [r for r in pieces if r[1] == max(q[1] for q in pieces)]
        gaps = [round(b[0] - a[0] - a[2], 1) for a, b in zip(last, last[1:])]
        check(len(gaps) == 4 and max(gaps) - min(gaps) < 0.6, name + "the pieces of a name stand evenly", gaps)
    runs = 1 + sum(b - a > 1 for a, b in zip(ink, ink[1:]))
    check(runs == lines, name + "%d line%s of words" % (lines, "" if lines == 1 else "s"), runs)
    check(abs(above - below) <= scale and above >= 4 * scale, name + "as much room above the letters as below them", "%d above, %d below" % (above, below))


def cards(scale):
    name = "narrow window, %d %%: " % (100 * scale)
    pic, rows = run("cards", scale, (700, 900), "12 exportdlg normalize loudness\n14 exportdlg split mixer\n16 exportdlg format 5 on\n")
    # (a window too small for 200 % is drawn smaller, about 146 %: the scale it has, from the main window's inner edge, 4 px in)
    scale = pic.w / (max(float(r[5]) for r in rows("items", "##dockhost\t")) + 4)
    items = [[float(v) * scale for v in r[1:5]] for r in rows("items")]
    grid = [r for r in items if abs(r[3] - 44 * scale) < 1 and r[2] > 200 * scale]
    check(len(grid) == 4, name + "four cards", len(grid))
    x, y, w, h = grid[1]  # (at the top, at the right, not the chosen one)

    def line(points):  # how dark the outline is across an edge: what is darker than the card
        card = pic.at(x + w / 2, y + 6 * scale)
        return sum(max(0, sum(card) - sum(pic.at(*p))) for p in points)
    reach = range(-2, round(3 * scale))
    # (not in its middle, where words may stand)
    above, under = line([(x + w * 0.9, y + k) for k in reach]), line([(x + w * 0.9, y + h - 1 - k) for k in reach])
    left, right = line([(x + k, y + h / 2) for k in reach]), line([(x + w - 1 - k, y + h / 2) for k in reach])
    check(above > 0.7 * under, name + "the outline is whole at the top", "%d, at the bottom %d" % (above, under))
    check(right > 0.7 * left, name + "the outline is whole at the right", "%d, at the left %d" % (right, left))
    ground = pic.at(x - 4 * scale, y + h / 2)  # between two cards
    free = 0
    while free < 40 * scale and apart(pic.at(round(x + w) + 2 + free, y + h / 2), ground) < 3:
        free += 1
    check(free + 2 >= 7.5 * scale, name + "8 px stay free before the scroll bar", "%.1f px" % ((free + 2) / scale))


shutil.rmtree(OUT, ignore_errors=True)
for scale in (1, 2):
    example("two lines", scale, "14 exportdlg split mixer\n", 2)
    example("a wrapped second line", scale, "14 exportdlg split mixer\n", 3, "pseudo")
    example("one line", scale, "", 1)
    cards(scale)
print("%d failed" % bad)
sys.exit(1 if bad else 0)
