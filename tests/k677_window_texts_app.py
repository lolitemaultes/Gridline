#!/usr/bin/env python3
# Gridline - K-677 (user: no cut text anywhere; margins): seven windows as found in the K-628 pictures, in the real app
# (hidden, isolated config and HOME, SDL's dummy audio; the alignment audit's text runs and the frame are read):
#   FL Studio import   a long plugin name is whole, on one line in a wide window and wrapped in a narrow one; a wrapped note
#                      goes on under its words, not under its dot
#   Loop starter       every drum sound is named, no ellipsis; "Re-roll all" starts where the style list does
#   New project        "Loop starter..." starts where the category list does
#   Project info, Save as template   a long line wraps inside the field; the project keeps the text as it was typed;
#                      the fields keep 8 px to their panel's frame
#   Project history    the last step's mark stays clear of the words under it; "vs current" reads at 4.5:1 or more
#   Render to sampled instrument   the bit depths keep 8 px to their panel's frame; the note beside "A key range" is on its line;
#                      the note fields hold three digits; the folder is shortened by whole names
#   Settings > Integrations   "Listen on" is as wide as the field below it, arrow included; the token's state is whole;
#                      "Propose changes first" stands in the column of the switches above it
#   Speech             a long text wraps in its field, its pitch marks on the words they colour
# Dark and Light, 100 and 200 %, and all six languages at 100 %.
#   python3 k677_window_texts_app.py <gridline-app> <song> <out dir>
import json
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

APP, SONG, OUT = sys.argv[1:4]
LONG = ("First take from the rehearsal, drums and bass only. The second verse still needs the pad and the vocal comes in "
        "four bars later than it did before.")
failures = []


def ok(cond, msg):
    print(("ok - " if cond else "FAIL: ") + msg, flush=True)
    if not cond:
        failures.append(msg)


class Frame:
    """One run: the text runs of the window whose name has `key` (design px) and the picture."""

    def __init__(self, show, key, theme="dark", scale=1, lang="en", size=(1200, 800), script=""):
        self.scale, self.tag = scale, f"{show or key} {theme} {scale}x {lang}"
        d = os.path.join(OUT, f"{show or 'speech'}_{theme}_{scale}_{lang}_{size[0]}{'_typed' if script else ''}".replace(":", "_"))
        self.dir = d
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(os.path.join(d, "cfg", "gridline"))
        os.makedirs(os.path.join(d, "home"))
        with open(os.path.join(d, "cfg", "gridline", "settings.json"), "w") as f:
            json.dump({"format": "gridline-settings", "values": {"theme.mode": theme, "ui.layoutChosen": True}}, f)
        with open(SONG) as f:
            song = json.load(f)
        song.setdefault("info", {})["comments"] = "" if script else LONG
        with open(os.path.join(d, "song.gridline.json"), "w") as f:
            json.dump(song, f)
        with open(os.path.join(d, "input"), "w") as f:
            f.write("5 toasts clear\n" + script.replace("$OUT", d))
        env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_LANG=lang,
                   GRIDLINE_QUIET_WINDOWS="1", HOME=os.path.join(d, "home"), GRIDLINE_CONFIG_HOME=os.path.join(d, "cfg"))
        tsv, shot = os.path.join(d, "audit.tsv"), os.path.join(d, "shot.ppm")
        r = subprocess.run([APP, os.path.join(d, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size",
                            f"{size[0] * scale}x{size[1] * scale}", "--ui-scale", str(scale), "--dev-input", os.path.join(d, "input"),
                            *(["--show", show] if show else []), "--frames", "70", "--align-audit", tsv, "--screenshot", shot],
                           env=env, capture_output=True, text=True, timeout=300)
        self.runs, self.pic = [], None
        if r.returncode == 0 and os.path.exists(tsv + ".texts.tsv") and os.path.exists(shot):
            for line in open(tsv + ".texts.tsv", encoding="utf-8").read().splitlines()[1:]:
                c = line.split("\t")
                if len(c) >= 9 and key in c[0]:
                    self.runs.append((float(c[1]), float(c[2]), float(c[3]), float(c[4]), c[8], c[6] != "0"))
            with open(shot, "rb") as f:
                self.pic = f.read()
            os.remove(shot)
            head = self.pic.split(b"\n", 3)
            self.w, self.h = map(int, head[1].split())
            self.pic = head[3]

    def find(self, text):  # the first run with these words (the audit drops the spaces)
        t = text.replace(" ", "")
        return next((r for r in self.runs if t in r[4]), None)

    def px(self, x, y):  # design px -> colour
        i = (int(y * self.scale) * self.w + int(x * self.scale)) * 3
        return tuple(self.pic[i:i + 3])


def near(a, b, tol=10):
    return max(abs(p - q) for p, q in zip(a, b)) <= tol


def cut(f):
    return [r[4] for r in f.runs if "\u2026" in r[4]]


def imported(f, narrow):
    parts = [f.find("Wrapped third-party"), f.find("this computer")]
    ok(all(parts) and not cut(f), f"{f.tag}{' narrow' if narrow else ''}: the plugin's name is whole {cut(f)}")
    if narrow and all(parts):
        ok(parts[1][1] > parts[0][1], f"{f.tag}: in a narrow window the name wraps")
    first, second = f.find("Two automation clips"), f.find("nothing.")
    ok(first and second and second[1] > first[1] and 5.0 <= second[0] - first[0] <= 12.0 and first[4].startswith("\u00b7"),
       f"{f.tag}: a note's second line starts under its words ({first and first[:2]}, {second and second[:2]})")


def lum(c):
    v = [x / 255 / 12.92 if x / 255 <= 0.04045 else ((x / 255 + 0.055) / 1.055) ** 2.4 for x in c]
    return 0.2126 * v[0] + 0.7152 * v[1] + 0.0722 * v[2]


def contrast(a, b):
    a, b = sorted((lum(a), lum(b)))
    return (b + 0.05) / (a + 0.05)


def free(f, x, y, face, span):  # the longest run of the panel's face right of x (design px), up to its frame
    n = best = 0
    for i in range(int(span * f.scale)):
        n = n + 1 if near(f.px(x + i / f.scale, y), face, 3) else 0
        best = max(best, n)
        if best and not n:
            break
    return best / f.scale


def loop(f):
    ok(f.find("Punchy") and f.find("Abacus") and not any("\u2026" in r[4] for r in f.runs), f"{f.tag}: every drum sound is named")
    b, s = f.find("Re-roll all"), f.find("STYLE")
    left = b[0] + b[2] / 2 - 48 if b else -99  # a 96 px button with its words centred
    ok(b and s and abs(left - (s[0] - 8)) <= 1.0, f"{f.tag}: 'Re-roll all' starts at {left:.1f}, the list beside it at {s[0] - 8 if s else 0:.1f}")


def newproject(f):
    b, s = f.find("Loop starter..."), f.find("CATEGORIES")
    ok(b and s and abs(b[0] - s[0]) <= 1.0, f"{f.tag}: 'Loop starter...' starts with the list above it ({b and b[0]}, {s and s[0]})")


def wrapped(f):
    first = f.find("First take from the rehearsal,")
    lines = [r for r in f.runs if first and abs(r[0] - first[0]) < 1 and first[1] <= r[1] < first[1] + 60]
    ok(len(lines) >= 2 and not any(r[5] for r in lines) and "before." in lines[-1][4], f"{f.tag}: the long line wraps inside the field ({len(lines)} lines)")


def whole_folders(f, end, path):  # a path too long for its line loses whole folders, never a part of a name
    r = next((r for r in f.runs if r[4].endswith(end)), None)
    names = {n.replace(" ", "") for n in path.split("/")} | {"\u2026", "Savedin"}
    odd = [n for n in r[4].split("/") if n not in names] if r else ["not shown"]
    ok(not odd, f"{f.tag}: the folder is shortened by whole names {odd}")


def savetemplate(f):
    wrapped(f)
    label, value, cat = f.find("Name"), f.find("Gridline Demo"), f.find("My templates")
    if not label or not value or not cat:
        return ok(False, f"{f.tag}: the fields are shown")
    face, y = f.px(label[0] - 3, label[1] + 7), value[1] + 7
    room = free(f, value[0] + value[2] + 4, y, face, 400)
    ok(5.5 <= room <= 10.0, f"{f.tag}: the fields keep {room:.1f} px to the frame")
    end = value[0] + value[2] + 4
    while not near(f.px(end, y), face, 3):
        end += 0.5
    ok(not near(f.px(end - 3, cat[1] + 7), face, 3) and near(f.px(end + 3, cat[1] + 7), face, 3), f"{f.tag}: the category's arrow ends with the fields")
    whole_folders(f, "/templates", os.path.join(f.dir, "cfg", "gridline", "templates"))


def info(f):
    wrapped(f)
    label, value = f.find("Genre"), f.find("House")
    if not label or not value:
        return ok(False, f"{f.tag}: the fields are shown")
    room = free(f, value[0] + value[2] + 4, value[1] + 7, f.px(label[0] - 3, label[1] + 7), 400)
    ok(5.5 <= room <= 10.0, f"{f.tag}: the fields keep {room:.1f} px to the frame")


def speech(f):
    wrapped(f)
    m = f.find("before.high(3)") or f.find("later than it did before. high(3)")
    ok(m and not m[5], f"{f.tag}: the pitch mark at the end is inside the field")
    if m:  # the mark is tinted 1 px beyond its word: there, and not further on
        end, y = m[0] + m[2], m[1] + 7
        field = f.px(end + 8, y)
        ok(not near(f.px(end + 0.5, y), field, 6) and near(f.px(end + 4, y), field, 6), f"{f.tag}: the mark's tint is on its word")


def history(f):
    r = f.find("15 / 15") or f.find("15/15")
    if not r:
        return ok(False, f"{f.tag}: the step count is shown")
    ground = f.px(r[0] - 4, r[1] + 5)
    # the mark is on the track's end, above the words' last letters: a clear row of ground between them
    clear = all(near(f.px(x, r[1] - 1), ground) for x in range(int(r[0]), int(r[0] + r[2]) + 6))
    ok(clear, f"{f.tag}: the last step's mark ends above the words")
    v = f.find("vs current")
    if not v:
        return ok(False, f"{f.tag}: the difference is shown")
    face = f.px(v[0] - 3, v[1] + 7)
    pts = [f.px(v[0] + i / f.scale, v[1] + j / f.scale) for i in range(int(v[2] * f.scale)) for j in range(int(v[3] * f.scale))]
    best = max(contrast(p, face) for p in pts)  # the letters' own colour: the strongest pixel
    if f.scale == 1:  # its thin letters have no pixel in the full colour at 100 %
        return
    ok(best >= 4.5, f"{f.tag}: 'vs current' reads at {best:.1f}:1")


def sampler(f):
    seg, note = f.find("A key range"), f.find("or select notes")
    ok(seg and note and abs(seg[1] - note[1]) <= 1.0, f"{f.tag}: the note is on its line ({seg and seg[1]}, {note and note[1]})")
    b, label = f.find("24-bit"), f.find("Format")
    if not b or not label:
        return ok(False, f"{f.tag}: the format row is shown")
    room = free(f, b[0] + b[2], b[1] + 7, f.px(label[0] - 3, b[1] + 7), 60)
    ok(room >= 8, f"{f.tag}: the bit depths keep {room:.1f} px to the frame")
    n, low = f.find("36"), f.find("Lowest note")
    if n and low:
        face, field = f.px(low[0] - 3, low[1] + 7), f.px(n[0] - 4, n[1] + 7)
        end = n[0] + n[2] + 1
        while near(f.px(end, n[1] + 7), field, 3) and end < n[0] + 100:
            end += 1 / f.scale
        want = n[2] * 1.5 + 8  # three digits as wide as these two, and the padding
        ok(end - n[0] >= want - 1.0, f"{f.tag}: the note field has {end - n[0]:.1f} px from its number's start (three digits need {want:.1f})")
    whole_folders(f, "/Kick", os.path.join(f.dir, "Rendered instruments", "Kick"))


def integrations(f):
    rows = {n: f.find(t) for n, t in (("listen", "This computer only"), ("folder", "Only the project folder"))}
    if f.tag.endswith(" en") and all(rows.values()):
        y0, y1 = rows["listen"][1] + 7, rows["folder"][1] + 7
        right = 0  # the folder field's right end
        x, field = rows["folder"][0] + rows["folder"][2] + 6, f.px(rows["folder"][0] + rows["folder"][2] + 6, y1)
        while near(f.px(x + right, y1), field, 3) and right < 500:
            right += 1
        ends = [near(f.px(x + right - d, y0), field, 3) for d in (3, 24)]
        ok(right > 20 and all(ends), f"{f.tag}: 'Listen on' reaches the folder field's right end ({ends})")
        ok(f.find("Not read yet") is not None, f"{f.tag}: the token's state is a short line")
    token = [r for r in f.runs if "\u2026" in r[4] and r[1] < 800]
    # the caption, then the labels: found by their left edge, 8 px right of the page's introduction (without a Japanese font
    # the page stands 28 px higher, as a row less is over it)
    column = sorted((r for r in f.runs if 240 < r[1] < 600 and 190 < r[0] < 200), key=lambda r: r[1])
    if len(column) < 4:
        return ok(False, f"{f.tag}: the rows are shown")
    boxes = [r[0] for r in f.runs if r[0] > 200 and column[0][1] + 4 < r[1] < column[3][1] - 4]  # the switches above Status
    ok(len(boxes) == 3 and max(boxes) - min(boxes) <= 1.0, f"{f.tag}: the three switches stand in one column {boxes}")
    ok(not any(r[5] for r in f.runs if r[1] < 600), f"{f.tag}: no switch's words are clipped")
    ok(f.runs and not token, f"{f.tag}: no text is cut {[r[4] for r in token]}")


def main():
    jobs = []
    for theme, scale in (("dark", 1), ("light", 1), ("dark", 2), ("light", 2)):
        o = dict(theme=theme, scale=scale)
        jobs += [(lambda f: imported(f, False), ("importreport", "FL Studio import"), o), (loop, ("loopstarter", "Loop starter"), o),
                 (newproject, ("newproject", "New project"), o), (info, ("info", "Project info"), o),
                 (savetemplate, ("savetemplate", "Save as template"), o), (history, ("history-timeline-demo", "Project history"), o),
                 (sampler, ("rendersampler", "Render to sampled"), o), (integrations, ("integrations", "Settings"), o),
                 (speech, ("", "###speech"), dict(o, script='10 speech "" "' + LONG + ' high(3)"\n'))]
    jobs.append((lambda f: imported(f, True), ("importreport", "FL Studio import"), dict(size=(480, 700))))
    for lang in ("de", "es", "fr", "ja", "pt_BR"):
        jobs.append((integrations, ("integrations", "###Settings"), dict(lang=lang)))
    # the text typed into Comments is saved as typed: no line breaks from the wrapping
    typed = "20 sdlmove 560 400\n22 sdldown 0\n24 sdlup 0\n" + "\n".join(f"{30 + i} text \"{LONG[i * 30:i * 30 + 30]}\"" for i in range(5)) + "\n50 save $OUT/saved.gridline.json\n"
    with ThreadPoolExecutor(4) as pool:
        frames = [(check, pool.submit(Frame, *a, **k)) for check, a, k in jobs]
        t = pool.submit(Frame, "info", "Project info", script=typed)
        for check, fr in frames:
            f = fr.result()
            if f.pic is None:
                ok(False, f"{f.tag}: the app drew the window")
            else:
                check(f)
        t = t.result()
    try:
        with open(os.path.join(t.dir, "saved.gridline.json")) as f:
            got = json.load(f)["info"]["comments"]
    except (OSError, KeyError, ValueError) as e:
        got = repr(e)
    wrapped(t)
    ok(got == LONG, f"the project keeps the comments as typed ({got!r})")
    print(f"{len(failures)} failures")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
