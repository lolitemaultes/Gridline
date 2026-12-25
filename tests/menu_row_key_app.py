#!/usr/bin/env python3
"""Gridline: a menu row does what the key it shows does. Each part runs the row in the real app (its menu opened, the row clicked) and the key's
command, and compares what they did.
  quantize  Piano roll, Quick quantize: with the automation lane in use the row takes the lane's points, not the notes
  mute      Playlist, Mute / unmute selected clips: one name in the undo list
  tracker   the Tracker's View menu: Mix leaves the Stage, Audio editor shows its page and goes back, Channel settings (a window) shows no key

  python3 menu_row_key_app.py <gridline-app> <song> <out dir> <part>     (hidden window: run it under xvfb)
"""
import json
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT, PART = sys.argv[1:5]
OUT = os.path.abspath(OUT)
shutil.rmtree(OUT, ignore_errors=True)
bad = 0
MOD = "super" if sys.platform == "darwin" else "ctrl"


def ok(cond, text):
    global bad
    print(("ok - " if cond else "FAIL: ") + text)
    bad += not cond


def run(tag, lines, *args):
    home = os.path.join(OUT, tag)
    shutil.rmtree(home, ignore_errors=True)
    os.makedirs(home)
    song = os.path.join(home, "song.gridline.json")
    shutil.copyfile(SONG, song)
    script = os.path.join(home, "in.txt")
    with open(script, "w", encoding="utf-8") as f:
        f.write("".join("%d %s\n" % l for l in lines))
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=home, HOME=home)
    r = subprocess.run([APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x900", *args, "--dev-input", script],
                       env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=300)
    out = r.stdout.decode("utf-8", "replace")
    with open(os.path.join(home, "run.log"), "w", encoding="utf-8") as f:
        f.write(out)
    if r.returncode:
        ok(False, "%s: the app ended with %d" % (tag, r.returncode))
    return out


def by_menu(tag, before, opens, rows, after, *args):
    """`before`, then the menu opened by `opens`, its rows (a submenu's, then the row itself) clicked one after the other, then `after`; frames count on
    from the row's click. Where a row is drawn is asked first, in a run of its own."""
    start = max(f for f, _ in before) + 4
    lines = before + [(start + f, c) for f, c in opens]
    at = start + 14
    for i, row in enumerate(rows):
        out = run("%s_find%d" % (tag, i), lines + [(at, "pathcoverage on"), (at + 2, "pathcoverage all"), (at + 4, "paths none"), (at + 6, "quit discard")], *args)
        m = re.findall(r'^pathcov \w+ .*"%s[^"]*" at (-?\d+),(-?\d+) (\d+)x(\d+)' % re.escape(row), out, re.M)
        if not m:
            ok(False, "%s: the row %s is in the menu" % (tag, row))
            return ""
        x, y, w, h = map(int, m[-1])
        lines = lines + [(at, "move %d %d" % (x + min(w // 2, 40), y + h // 2)), (at + 2, "down"), (at + 3, "up")]
        at += 14
    return run(tag, lines + [(at + f, c) for f, c in after], *args)


def quantize():
    def points(out):
        return [(l.split(" pts", 1)[1].strip(), int(re.search(r" undo (\d+)", l)[1])) for l in re.findall(r"^alane frame .*$", out, re.M)]
    geo = run("geo", [(10, "alane"), (12, "quit discard")], "--show", "autolane")
    x0, y0, x1, y1 = map(float, re.search(r" lane ([\d.]+) ([\d.]+) ([\d.]+) ([\d.]+)", geo).groups())
    # The box round every point: the lane has the keyboard. Then a wider grid, so there is something to move.
    lane = [(6, "mknotes 4 50 20"), (8, "pianosnap Beat"), (10, "pianotool select"), (12, "move %d %d" % (x0 + 1, y0 + 2)), (14, "down 0"), (16, "move %d %d" % (x1 - 4, y1 - 2)), (18, "up 0"),
            (20, "alane"), (21, "notes")]
    after = [(4, "alane"), (5, "notes"), (8, "quit discard")]
    key = run("key", lane + [(24, "mod %s 1" % MOD), (25, "key q"), (26, "mod %s 0" % MOD)] + [(28 + f, c) for f, c in after], "--show", "autolane")
    row = by_menu("row", lane, [(0, "devmenu pianotools")], ["Quick quantize"], after, "--show", "autolane")
    k, r = points(key), points(row)
    ok(len(k) == 2 and k[0][0] != k[1][0], "the key moves the lane's points to the grid")
    ok(len(r) == 2 and r[1] == k[1], "the row does the same, in one undo step")

    def notes(out):
        return [re.sub(r"frame \d+", "", l) for l in re.findall(r"^notes .*$", out, re.M)]
    ok(len(notes(row)) >= 2 and notes(row)[0] == notes(row)[-1], "and leaves the notes alone")

    # Notes of two channels selected (the second one edited beside the first): both move. (Note 2 of the first is the one at 50: its rack steps count.)
    def pattern(path):
        with open(path, encoding="utf-8") as f:
            return next(p["notes"] for p in json.load(f)["patterns"] if p["name"] == "Beat")
    files = [os.path.join(OUT, n + ".json") for n in ("before", "key", "row")]
    two = [(6, "mknotes 4 50 20"), (8, "pianosnap Beat"), (14, "selnotes 2"), (15, "beside 7 1"), (18, 'save "%s"' % files[0])]
    show = ("--show", "piano", "--pattern", "0")
    run("key2", two + [(20, "move 700 300"), (24, "mod %s 1" % MOD), (25, "key q"), (26, "mod %s 0" % MOD), (32, 'save "%s"' % files[1]), (36, "quit discard")], *show)
    by_menu("row2", two, [(0, "devmenu pianotools")], ["Quick quantize"], [(4, 'save "%s"' % files[2]), (8, "quit discard")], *show)
    was, k, r = map(pattern, files)
    ok(all(was[c] != k[c] for c in was) and len(was) == 2 and k == r, "notes of two channels: the key moves both, and so does the row")


def mute():
    pick = [(8, "palette run cmd:playlist.selectAll")]
    after = [(4, "patterns"), (8, "quit discard")]
    names = []
    for out in (run("key", pick + [(20, "palette run cmd:playlist.mute"), (34, "patterns"), (38, "quit discard")], "--show", "playlist"),
                by_menu("row", pick, [(0, "devmenu playlist")], ["Edit", "Mute / unmute selected clips"], after, "--show", "playlist")):
        m = re.search(r'^patterns frame \d+: cur \d+ undo (\d+) "([^"]*)"', out, re.M)
        names.append(m.groups() if m else None)
    ok(names[0] is not None and names[0] == names[1], "the key's undo step and the row's: %s, %s" % tuple(names))


def tracker():
    def lit(out):
        return [re.findall(r'"(\w+)" \d+ \d+ \d+ \d+ 1', l) for l in re.findall(r"^tracker pagestrip .*$", out, re.M)]
    look = [(8, "tracker pagestrip"), (12, "quit discard")]
    view = [(0, "move 110 11"), (1, "down"), (2, "up")]
    tree = run("tree", [(10, "menutree dump tracker"), (11, "tracker pagestrip"), (14, "quit discard")], "--layout", "tracker")

    def tab(name):  # a click on a page's tab, where the strip shows it
        x0, x1, y0, y1 = map(int, re.search(r'^tracker pagestrip .*"%s" (\d+) (\d+) (\d+) (\d+) \d' % name, tree, re.M).groups())
        return [(8, "move %d %d" % ((x0 + x1) // 2, (y0 + y1) // 2)), (9, "down"), (10, "up"), (24, "tracker pagestrip")]
    ok(re.search(r"^View > Channel settings\t\t\t", tree, re.M) is not None, "Channel settings opens its window and shows no key (the key opens the instrument's editor)")
    ok(re.search(r"^View > Audio editor\t[^\t]+\tview\.audioEditor", tree, re.M) is not None, "Audio editor shows its key")
    stage = tab("Stage")
    got = lit(by_menu("mix", stage, view, ["Mix"], look, "--layout", "tracker"))
    ok(got == [["Stage"], ["Mix"]], "Mix goes from the Stage to the strips: %s" % got)
    first = [(20, "tracker pagestrip")]
    got = lit(by_menu("audio", first, view, ["Audio editor"], look, "--layout", "tracker"))
    ok(got == [["Pattern"], ["Audio"]], "Audio editor shows the audio page: %s" % got)
    shown = tab("Audio")
    got = lit(by_menu("back", shown, view, ["Audio editor"], look, "--layout", "tracker"))
    ok(got == [["Audio"], ["Pattern"]], "and a second time the pattern again: %s" % got)


{"quantize": quantize, "mute": mute, "tracker": tracker}[PART]()
print("%d failures" % bad)
sys.exit(1 if bad else 0)
