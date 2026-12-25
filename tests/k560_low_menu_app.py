#!/usr/bin/env python3
"""Gridline - K-560: a menu button's menu in a window with too little room for it: it is as high as the larger side and scrolls.

The menu lay over its button and the controls beside it. Checked for the Score's menu in the lowest window Gridline has
(600 px), where it opens below, and in the lower half of one 720 px high, where it opens above: inside the window, clear of the button, the rows as wide
as ever beside the scroll bar, every row reached by the arrow keys, Home, End and the wheel, a submenu at its row. Then the
longest menus where they fit: their place and size are as before.
Usage: k560_low_menu_app.py <gridline-app> <project> <out dir>"""
import json
import os
import shutil
import subprocess
import sys

app, song, out = sys.argv[1:4]
shutil.rmtree(out, ignore_errors=True)
bad = n = 0


def ok(cond, what, more=""):
    global bad, n
    n += 1
    bad += not cond
    print("%s %d - %s" % ("ok" if cond else "not ok", n, what) + ("" if cond else "   %s" % (more,)))


def run(tag, script, h, extra=()):
    d = os.path.abspath(os.path.join(out, tag))
    os.makedirs(d + "/gridline")
    os.makedirs(d + "/home")
    json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": "studio", "theme.mode": "dark", "ui.darkTheme": True}}, open(d + "/gridline/settings.json", "w"))
    open(d + "/in.txt", "w").write("3 toasts clear\n4 typing off\n6 a11y tree on\n" + script.replace("OUT", d))
    env = dict(os.environ, CI="1", SDL_AUDIODRIVER="dummy", GRIDLINE_DEV_SCORE="1", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_QUIET_WINDOWS="1", GRIDLINE_CONFIG_HOME=d, HOME=d + "/home")
    r = subprocess.run([app, song, *extra, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x%d" % h, "--dev-input", d + "/in.txt"], env=env, capture_output=True, text=True, timeout=240)
    ok(r.returncode == 0, tag + ": the app ran", r.stderr[-300:])
    return d


class Tree:  # one dump: the button, the menu's window, its rows, the windows of its submenus, the row in focus
    def __init__(self, path, button):
        self.menu, self.button, self.rows, self.focus, self.subs = None, None, {}, None, []
        inside = False
        for line in open(path, encoding="utf-8").read().splitlines() if os.path.exists(path) else []:
            f = line.split("\t")
            if len(f) < 4:
                continue
            box = tuple(float(v) for v in f[-1].split(",")) if f[-1].count(",") == 3 else None
            if f[0] == "1":
                inside = f[1].startswith("##Popup") and self.menu is None
                if inside:
                    self.menu = box
                elif f[1].startswith(("##Menu", "Menu_", "##Popup")):
                    self.subs.append(box)
            elif f[1] == button:
                self.button = box
            elif inside and box:
                self.rows[f[3]] = box
                if "focused" in f[5].split():
                    self.focus = f[3]

    def shows(self, row):
        r = self.rows.get(row)
        return bool(r and self.menu and r[1] >= self.menu[1] and r[3] <= self.menu[3] - 2)  # (and not in its lower margin)


SCORE = "8 layout open Score\n11 windowat Score 20 %d\n20 a11y tree press score/menubtn\n"
STEPS = "%d a11y tree dump OUT/%s.txt\n"
tall = Tree(run("tall", SCORE % 60 + STEPS % (30, "a") + "34 quit discard\n", 900) + "/a.txt", "score/menubtn")
ok(tall.menu and tall.button and len(tall.rows) > 15, "tall: the menu is open", tall.rows)
wide = tall.menu[2] - tall.menu[0] if tall.menu else 0
rowWide = {k: v[2] - v[0] for k, v in tall.rows.items()}
last, first = "Select all", "Select notes"
for tag, top, h, over in (("low", 230, 600, 400), ("half", 330, 720, 200), ("low2", 215, 607, 400), ("low3", 238, 612, 400), ("half2", 345, 733, 200), ("half3", 352, 741, 200)):  # (`over`: a place on the menu)
    script = SCORE % top + STEPS % (30, "open") + "32 key end\n" + STEPS % (38, "end") + "40 key home\n" + STEPS % (46, "home")
    f = 48
    for i in range(14):  # (the rows that can be chosen, one after the other)
        script += "%d key down\n" % f + STEPS % (f + 4, "d%d" % i)
        f += 6
    script += "%d move 100 %d\n%d wheel -30\n" % (f, over, f + 2) + STEPS % (f + 10, "wheel")
    d = run(tag, script + "%d quit discard\n" % (f + 14), h)
    t = {k: Tree("%s/%s.txt" % (d, k), "score/menubtn") for k in ["open", "end", "home", "wheel"] + ["d%d" % i for i in range(14)]}
    a = t["open"]
    ok(bool(a.menu and a.button), tag + ": the menu is open")
    if not (a.menu and a.button):
        continue
    m, b = a.menu, a.button
    ok(m[1] >= 0 and m[3] <= h, tag + ": it ends inside the window", m)
    ok(m[1] >= b[3] + 4 or m[3] <= b[1] - 4, tag + ": it is clear of the button", (m, b))
    lowest = max((v[3] for v in a.rows.values()), default=0)
    margin = min(v[1] for v in a.rows.values()) - m[1]
    ok(margin >= 4 and abs(m[3] - lowest - margin) <= 1.5, tag + ": as much room under the last row as over the first", (margin, m[3] - lowest))
    more = margin + min(v[3] for v in tall.rows.values() if v[3] - tall.menu[1] > lowest - m[1] + 1) - tall.menu[1]  # (with the next row)
    ok(more >= max(h - b[3], b[1]) - 12, tag + ": it takes the room that is there, one more row does not fit", (m, b, more))
    ok(8 <= m[2] - m[0] - wide <= 20 and all(v[2] - v[0] == rowWide.get(k) for k, v in a.rows.items()), tag + ": the scroll bar stands beside the rows, which are as wide as ever", (m, wide))
    cut = [k for k, v in a.rows.items() if v[1] < m[3] < v[3] or v[1] < m[1] < v[3]]
    ok(not cut, tag + ": it ends between two rows, none is cut", (cut, m))
    ok(t["home"].menu == m and not [k for k, v in t["home"].rows.items() if v[1] < m[3] < v[3]], tag + ": and so it is back at the top", m)
    ok(a.shows(first) and not a.shows(last), tag + ": it opens at its first row", a.rows)
    ok(t["end"].focus == last and t["end"].shows(last), tag + ": End goes to the last row and shows it", (t["end"].focus, t["end"].rows.get(last), t["end"].menu))
    ok(t["home"].focus == first and t["home"].shows(first), tag + ": Home back to the first", t["home"].focus)
    went = [t["d%d" % i] for i in range(14)]
    ok(len({x.focus for x in went}) == 14 or last in [x.focus for x in went], tag + ": the arrow goes through the rows", [x.focus for x in went])
    ok(all(x.focus and x.shows(x.focus) for x in went), tag + ": each comes into view", [(x.focus, x.shows(x.focus)) for x in went])
    ok(t["wheel"].shows("Delete") and t["wheel"].menu == m, tag + ": the wheel goes to the end", (t["wheel"].rows.get("Delete"), t["wheel"].menu))
    row = t["wheel"].rows.get("Finest value")
    if row and t["wheel"].shows("Finest value"):
        s = Tree(run(tag + "_sub", SCORE % top + "30 move 100 %d\n32 wheel -30\n42 move 104 %d\n" % (over, (row[1] + row[3]) / 2) + STEPS % (60, "s") + "64 quit discard\n", h) + "/s.txt", "score/menubtn")
        row = s.rows.get("Finest value", row)
        ok(len(s.subs) == 1 and s.subs[0][1] <= row[3] and s.subs[0][3] >= row[1] and s.subs[0][0] >= row[2] - 8 and s.subs[0][3] <= h, tag + ": a submenu stands at its row", (s.subs, row))
    else:
        ok(False, tag + ": a submenu's row is in view", row)

# Where the whole menu fits: 4 px under the button, left edges in line, no wider than its rows.
for tag, label, extra in (("playlist", "Playlist options:", ()), ("pianoroll", "Piano roll menu:", ("--show", "piano"))):
    d = run(tag + "_rest", ("" if extra else "8 layout open Playlist\n") + STEPS % (30, "r") + "34 quit discard\n", 900, extra)
    bid = next((f[1] for f in (x.split("\t") for x in open(d + "/r.txt", encoding="utf-8").read().splitlines()) if len(f) > 3 and f[2] == "button" and f[3].startswith(label)), None)
    ok(bid is not None, tag + ": the menu button is there")
    if bid:
        t = Tree(run(tag, ("" if extra else "8 layout open Playlist\n") + "20 a11y tree press %s\n" % bid + STEPS % (30, "a") + "34 quit discard\n", 900, extra) + "/a.txt", bid)
        r = max((v[2] for v in t.rows.values()), default=0)
        ok(bool(t.menu and t.button and t.menu[0] == t.button[0] and t.menu[1] == t.button[3] + 4 and t.menu[2] - r <= 6 and len(t.rows) > 8), tag + ": the menu as it was", (t.menu, t.button, r))
print("1..%d" % n)
sys.exit(1 if bad else 0)
