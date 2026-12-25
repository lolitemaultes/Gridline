#!/usr/bin/env python3
"""Gridline - GSF: a window's menu button hangs its menu from itself, wherever in the button the click lands.

The menu opened at the pointer: a click in the middle of the button put it over the toolbar (in the Mixer over
Mix | Stage). Checked for the Playlist, the Mixer and the Channel rack, clicked near two corners, Dark and Light,
100 % and 200 %; then opened by Enter, by Space and by a screen reader's press, with control focus on the menu's
rows (a screen reader reads the row the keys are on) and on nothing behind it, and once
each in the Piano roll, the Automation editor and the Stage. Usage: k544_menu_button_app.py <gridline-app> <project> <out dir>"""
import json
import os
import re
import shutil
import subprocess
import sys

app, song, out = sys.argv[1:4]
shutil.rmtree(out, ignore_errors=True)
bad = n = 0
GAP = 4.0
LAST = [""]  # the last run's "a11y state" line
OUTPUT = [""]  # all it printed


def ok(cond, what):
    global bad, n
    n += 1
    bad += not cond
    print("%s %d - %s" % ("ok" if cond else "not ok", n, what))


def items(path):
    rows = []
    for line in open(path, encoding="utf-8").read().splitlines()[1:]:
        f = line.split("\t")
        rows.append((f[0], *[float(v) for v in f[1:5]]))
    return rows


def run(tag, theme, scale, script, h=900, extra=(), frames=60):
    d = os.path.join(out, tag)
    os.makedirs(d + "/gridline")
    os.makedirs(d + "/home")
    shutil.copy(song, d + "/song.gridline.json")
    json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": "studio", "theme.mode": theme, "ui.darkTheme": theme == "dark"}},
              open(d + "/gridline/settings.json", "w", encoding="utf-8"))
    open(d + "/in.txt", "w", encoding="utf-8").write("5 toasts clear\n8 layout open Playlist\n" + script)
    env = dict(os.environ, CI="1", SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=d, HOME=d + "/home")
    r = subprocess.run([app, d + "/song.gridline.json", *extra, "--hidden", "--no-ui-sounds", "--no-update-check", "--size", "%dx%d" % (1440 * scale, h * scale),
                        "--ui-scale", str(scale), "--frames", str(frames), "--dev-input", d + "/in.txt", "--screenshot", d + "/x.ppm", "--align-audit", d + "/a.tsv"],
                       env=env, capture_output=True, text=True, timeout=240)
    OUTPUT[0] = r.stdout
    LAST[0] = "\n".join(x for x in r.stdout.splitlines() if x.startswith("A11Y"))
    ok(r.returncode == 0, tag + ": the app ran")
    return items(d + "/a.tsv.items.tsv") if r.returncode == 0 else []


# Where the three buttons stand in Studio at 1440 x 900 (their middle).
BUTTONS = {"playlist": (241, 94), "mixer": (1121, 94), "rack": (326, 224)}
for theme, scale in (("dark", 1), ("light", 2)):
    rest = run("rest_%s_%d" % (theme, scale), theme, scale, "")
    for name, (x, y) in BUTTONS.items():
        at = [r for r in rest if r[1] <= x < r[1] + r[3] and r[2] <= y < r[2] + r[4] and 18 <= r[3] <= 32 and abs(r[3] - r[4]) < 1]
        ok(len(at) >= 1, "%s %s: the menu button is there" % (theme, name))
        if not at:
            continue
        _, bx, by, bw, bh = at[-1]
        for corner, px, py in (("left", bx + 4, by + 4), ("right", bx + bw - 4, by + bh - 4)):
            tag = "%s_%d_%s_%s" % (theme, scale, name, corner)
            rows = [r for r in run(tag, theme, scale, "30 move %d %d\n32 down 0\n34 up 0\n" % (px, py)) if r[0].startswith("##Popup")]
            ok(bool(rows), tag + ": the menu is open")
            if not rows:
                continue
            # The rows start inside the menu's padding (6 to 8 px left, 4 to 8 px above).
            left, top = min(r[1] for r in rows) - bx, min(r[2] for r in rows) - (by + bh)
            right = max(r[1] + r[3] for r in rows)
            ok(4.0 <= left <= 10.0, "%s: the menu's left edge on the button's (its rows %.1f px in)" % (tag, left))
            ok(GAP + 2.0 <= top <= GAP + 10.0, "%s: the menu just below the button (its rows %.1f px under it)" % (tag, top))
            ok(right <= 1440, "%s: the menu stays in the window" % tag)


def button(path, label):  # the button's id and place in the accessibility tree (while its menu is open it goes by the menu's id)
    for line in open(path, encoding="utf-8").read().splitlines() if os.path.exists(path) else []:
        f = line.split("\t")
        if len(f) > 3 and f[2] == "button" and f[3].startswith(label):
            return f[1], [float(v) for v in f[-1].split(",")]
    return None, None


def look(d, n, button):  # the n-th tree dump: (what is in focus: in the menu?, its id; every control behind the menu with its value and state)
    path, on, behind, menu = os.path.join(out, d, "%d.tsv" % n), [], {}, False
    for line in open(path, encoding="utf-8").read().splitlines() if os.path.exists(path) else []:
        f = (line.split("\t") + [""] * 8)[:8]
        states = [x for x in re.split(r"[ ,]", f[5]) if x]
        if f[0] == "1":  # a window: what follows is in it
            menu = f[1].startswith(("##Popup", "##Menu", "Menu_"))
        if f[2] in ("window", "pane"):
            continue
        if "focused" in states:
            on.append((menu, f[1]))
        if f[2] in CONTROLS and not menu and f[1] != button:  # (the button itself shows that its menu is open)
            behind[f[1]] = (f[4], sorted(x for x in states if x != "focused"))
    return on, behind


CONTROLS = ("button", "toggle", "checkbox", "radio", "comboBox", "slider", "textField", "tab", "listItem", "treeItem", "grid", "gridCell")


def nav(text):  # "a11y state" lines: (the focused control, what the keys are on)
    return [(m.group(1), m.group(2)) for m in re.finditer(r"A11Y_STATE .*item=(\d+) nav=(\d+)", text)]


# Opened without the mouse (the pointer waits elsewhere): the same place, the keys walk the menu and Esc goes back to the
# button (the arrows walked the controls behind the menu).
WINDOWS = (("playlist", "Playlist options:", ()), ("pianoroll", "Piano roll menu:", ("--show", "piano")),
           ("automation", "Automation editor menu:", ("--show", "autoedit")), ("stage", "Mixer menu: the stage", ("--show", "stage")))
for name, label, extra in WINDOWS:
    tree = os.path.abspath(os.path.join(out, name + "_tree.txt"))
    begin = "6 a11y tree on\n20 move 720 880\n"
    run(name + "_rest", "dark", 1, begin + "50 a11y tree dump %s\n" % tree, extra=extra)
    bid, at = button(tree, label)
    ok(bid is not None, name + ": the menu button is there")
    if not bid:
        continue
    for how in ("press", "key enter", "key space") if name == "playlist" else ("press",):
        tag = name + "_" + how.replace(" ", "_")
        go = "30 a11y tree press %s\n" % bid if how == "press" else "30 a11y tree focus %s\n34 %s\n" % (bid, how)
        steps = ("", "key down", "key down", "key up", "key left")  # (Left has nowhere to go in the menu: it went to a control behind it)
        script = "28 docstate\n29 a11y tree dump %s\n" % os.path.join(out, tag, "0.tsv")
        for i, step in enumerate(steps):
            script += ("%d %s\n" % (41 + 5 * i, step) if step else "") + "%d a11y state\n%d a11y tree dump %s\n" % (44 + 5 * i, 44 + 5 * i, os.path.join(out, tag, "%d.tsv" % (i + 1)))
        rows = [r for r in run(tag, "dark", 1, begin + "\n".join(sorted((script + go).splitlines(), key=lambda x: int(x.split()[0]))) + "\n75 docstate\n", extra=extra, frames=78)
                if r[0].startswith("##Popup")]
        ok(bool(rows), tag + ": the menu is open")
        if not rows:
            continue
        left, top = min(r[1] for r in rows) - at[0], min(r[2] for r in rows) - at[3]  # (the Automation editor's menu begins with a title)
        ok(4.0 <= left <= 10.0 and GAP + 2.0 <= top - (18.0 if name == "automation" else 0.0) <= GAP + 10.0, "%s: the menu below the button (its rows %.1f px in, %.1f px under it)" % (tag, left, top))
        st, seen = nav(LAST[0]), [look(tag, k, bid) for k in range(len(steps) + 1)]
        ok(len(st) == len(steps) and all(x == y != "0" for x, y in st) and st[0] != st[1] != st[2] and st[3] == st[1],
           "%s: the focus goes with the keys: on a row of the menu, Down to the next, Up back (%s)" % (tag, st))
        on = [x[0] for x in seen[1:]]
        ok(all(len(x) == 1 and x[0][0] for x in on), "%s: no control behind the menu gets the focus at any step (%s)" % (tag, on))
        moved = sorted({k for x in seen[1:] for k, v in x[1].items() if k in seen[0][1] and seen[0][1][k] != v})
        doc = re.findall(r"docstate modified (\d)", OUTPUT[0])  # (the Automation editor makes its first curve as it opens)
        ok(len(seen[0][1]) > 100 and not moved and len(doc) == 2 and doc[0] == doc[1], "%s: no control behind it takes a key (%d looked at; %s)" % (tag, len(seen[0][1]), moved[:4]))
    rows = [r for r in run(name + "_esc", "dark", 1, begin + "30 a11y tree press %s\n42 key escape\n48 a11y state\n" % bid, extra=extra) if r[0].startswith("##Popup")]
    st = nav(LAST[0])
    ok(not rows and len(st) == 1 and st[0][0] == st[0][1] != "0", "%s: Esc closes the menu, back on its button (%s)" % (name, st))

# With no room below or to the right (the track's latency menu in the Mixer's panel): above the button, right edges in line.
x, y = 1412, 914
rows = run("latency_rest", "dark", 1, "14 move 700 1024\n", 1032, ("--show", "mixer"))
at = [r for r in rows if r[1] <= x < r[1] + r[3] and r[2] <= y < r[2] + r[4] and 18 <= r[3] <= 32 and abs(r[3] - r[4]) < 1]
ok(len(at) >= 1, "latency: the menu button is there")
rows = [r for r in run("latency", "dark", 1, "14 move 700 1024\n40 move %d %d\n42 down 0\n44 up 0\n" % (x, y), 1032, ("--show", "mixer")) if r[0].startswith("##Popup")]
ok(bool(rows), "latency: the menu is open")
if at and rows:
    _, bx, by, bw, bh = at[-1]
    under, right = by - max(r[2] + r[4] for r in rows), bx + bw - max(r[1] + r[3] for r in rows)
    ok(GAP + 2.0 <= under <= GAP + 8.0, "latency: the menu just above the button (its rows end %.1f px over it), with a menu's usual margin" % under)
    ok(4.0 <= right <= 8.0, "latency: the menu's right edge on the button's (its rows %.1f px in)" % right)
print("1..%d" % n)
sys.exit(1 if bad else 0)
