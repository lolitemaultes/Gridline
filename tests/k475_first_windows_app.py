#!/usr/bin/env python3
# Gridline - K-475: the first two windows a new user sees, by keyboard. The app runs hidden (isolated config folder and HOME,
# SDL's dummy audio driver, Studio, 1440x900, real key events through --dev-input, the accessibility tree read after each key):
#   * Setup wizard: opened from Help it takes the focus, on the layout in use and not on Skip; Tab and Ctrl+F6 stay inside and
#     reach every control of all four pages; Next keeps the focus; Esc closes it and gives the focus back to Help; opened
#     without the keyboard, the first Tab goes there too; the tree has its title;
#   * Guided tour: takes the focus on Next and keeps it there from step to step, also where a step brings up a window; Tab walks
#     the card; Ctrl+F6 leaves it for the window the step talks about, and comes back round to it; there the first Esc ends
#     control focus and the next one the tour;
#   * their steps and cards have names, and say which one is done, current or chosen.
#   python3 k475_first_windows_app.py <gridline-app> <song> <out dir>
import os
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
CTRL = "super" if sys.platform == "darwin" else "ctrl"
failures = []


def ok(cond, msg):
    print(("ok - " if cond else "FAIL: ") + msg, flush=True)
    if not cond:
        failures.append(msg)


# Runs the steps one after another; the tree after each: a list of rows [depth, id, role, name, value, states, hint, place].
def run(tag, steps, song=SONG):
    d = os.path.join(OUT, tag)
    os.makedirs(os.path.join(d, "cfg", "gridline"))
    with open(os.path.join(d, "cfg", "gridline", "settings.json"), "w") as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "studio"}}\n')
    if song:
        shutil.copy(song, os.path.join(d, "song.gridline.json"))
    fr, lines = 10, ["6 a11y tree on"]
    for i, step in enumerate(steps):
        for line in ([step] if isinstance(step, str) else step):
            lines.append("%d %s" % (fr, line))
            fr += 2
        fr += 10
        lines.append("%d a11y tree dump %s" % (fr, os.path.join(d, "%d.tsv" % i)))
        fr += 3
    lines.append("%d quit discard" % fr)
    with open(os.path.join(d, "keys.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_REDUCED_MOTION="1",
               GRIDLINE_NO_SCREEN_READER="1", GRIDLINE_CONFIG_HOME=os.path.join(d, "cfg"), HOME=os.path.join(d, "cfg"))
    r = subprocess.run([APP] + ([os.path.join(d, "song.gridline.json")] if song else []) + ["--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size",
                        "1440x900", "--layout", "studio", "--frames", str(fr + 30), "--dev-input", os.path.join(d, "keys.txt")],
                       env=env, capture_output=True, text=True, timeout=240)
    ok(r.returncode == 0, "%s: the app ran (%s)" % (tag, r.returncode))
    trees = []
    for i in range(len(steps)):
        p = os.path.join(d, "%d.tsv" % i)
        rows = [l.rstrip("\n").split("\t") for l in open(p, encoding="utf-8")] if os.path.exists(p) else []
        trees.append([r + [""] * (8 - len(r)) for r in rows if len(r) > 3])
    return trees


def focus(tree):
    at = [r for r in tree if "focused" in r[5].split() and "/" in r[1]]
    return at[-1][1] if at else ""


def inside(tree, window):
    return [r for r in tree if r[1].startswith(window + "/")]


def fromHelp(item):
    return ["a11y tree focus menuBar/help", "key enter", "a11y tree press menuBar/help/" + item]


BACK = ["mod shift 1", "key tab", "mod shift 0"]
PANE = ["mod %s 1" % CTRL, "key f6", "mod %s 0" % CTRL]
PANE_BACK = ["mod shift 1"] + PANE + ["mod shift 0"]
W, T = "setupWizard", "guidedTour"
shutil.rmtree(OUT, ignore_errors=True)

# ---- the wizard, opened by keyboard
t = run("wizard", [fromHelp("setupWizard"), PANE, BACK, "key escape"])
ok(inside(t[0], W) and focus(t[0]) == W + "/layouts/layout[#layout:0]", "the wizard takes the focus, on the layout in use (%s)" % focus(t[0]))
ok(focus(t[1]).startswith(W + "/"), "Ctrl+F6 stays in the wizard (%s)" % focus(t[1]))
ok(focus(t[2]) == W + "/steps/step[#step:4]", "Shift+Tab goes back to the steps (%s)" % focus(t[2]))
ok(not inside(t[3], W) and focus(t[3]) == "menuBar/help", "Esc closes the wizard and Help has the focus again (%s)" % focus(t[3]))
title = [r[3] for r in t[0] if r[1] == "##setup_wizard"]
ok(title == ["Gridline setup wizard"], "the wizard's window has its title (%s)" % title)

# ---- every page: all controls once round, and Next keeps the focus
for page in range(1, 5):
    t = run("page%d" % page, ["wizard open", "wizard step %d" % page] + ["key tab"] * 16)
    want = {r[1] for r in inside(t[1], W) if "disabled" not in r[5].split()}
    seen = [focus(x) for x in t[2:]]
    ok(want and set(seen) == want, "page %d: Tab reaches its %d controls and stays inside (missed %s, outside %s)" %
       (page, len(want), sorted(want - set(seen)), sorted(set(seen) - want)))
    ok(seen[0] not in ("", W + "/skip"), "page %d: the first Tab goes to a control of the page (%s)" % (page, seen[0]))
t = run("next", ["wizard open", "a11y tree focus setupWizard/next", "key enter", "key enter", "key enter"])
ok([focus(x) for x in t[1:4]] == [W + "/next"] * 3, "Next keeps the focus from page to page (%s)" % [focus(x) for x in t[1:4]])
ok(focus(t[4]).startswith(W + "/") and not focus(t[4]).endswith("/skip"), "on the last page it is on a control there (%s)" % focus(t[4]))

t = run("list", ["wizard open", "wizard step 3", "key tab", "key enter", "key escape", "key escape"])
lists = [any(r[1].startswith("##Combo") for r in x) for x in t]
ok(focus(t[2]) == W + "/wizDev" and lists[3], "Enter opens the list of devices (%s, %s)" % (focus(t[2]), lists))
ok(focus(t[4]) == W + "/wizDev" and not lists[4], "Esc closes the list alone (%s)" % focus(t[4]))
ok(t[4] and not inside(t[5], W), "and the next Esc the wizard")
t = run("start", ["wizard open", "wizard step 4", "key tab", "key enter"])
ok(not inside(t[3], W) and focus(t[3]) == T + "/next", "the last page's first choice goes on in the tour (%s)" % focus(t[3]))

# ---- the tour
steps = 6
t = run("tour", [fromHelp("guidedTour")] + ["key enter"] * (steps - 1) + ["key enter"])
ok([focus(x) for x in t[:steps - 1]] == [T + "/next"] * (steps - 1), "the tour takes the focus on Next and keeps it (%s)" % [focus(x) for x in t[:steps - 1]])
ok(focus(t[steps - 1]) == T + "/done", "on the last step it is on Done (%s)" % focus(t[steps - 1]))
ok(not inside(t[steps], T) and focus(t[steps]) == "menuBar/help", "Done ends the tour, Help has the focus again (%s)" % focus(t[steps]))
title = [r[3] for r in t[0] if r[1] == "##guided_tour_card"]
ok(title == ["Guided tour"], "the card has its title (%s)" % title)
t = run("card", ["tour start"] + ["key tab"] * 12)
want, seen = {r[1] for r in inside(t[0], T)}, [focus(x) for x in t[1:]]
ok(want and set(seen) == want and seen[0] == T + "/next", "Tab starts on Next and walks the card (missed %s, outside %s)" % (sorted(want - set(seen)), sorted(set(seen) - want)))
t = run("click", ["tour start", "tour step 3", "key tab", "key enter"])  # (as with the mouse: no control focus yet)
ok([focus(x) for x in t[2:4]] == [T + "/next"] * 2, "after a step shown without the keyboard Tab starts on Next too (%s)" % [focus(x) for x in t[2:4]])
t = run("out", [fromHelp("guidedTour"), "key enter", "key enter", PANE, PANE_BACK, PANE, "key escape", "key escape"])
ok(focus(t[3]).startswith("Channel rack/"), "Ctrl+F6 goes to the window the step talks about (%s)" % focus(t[3]))
ok(focus(t[4]).startswith(T + "/"), "and Ctrl+Shift+F6 back to the card (%s)" % focus(t[4]))
ok(inside(t[6], T) and focus(t[6]) == "", "there Esc ends control focus only (%s)" % focus(t[6]))
ok(not inside(t[7], T), "and the next Esc the tour")


# ---- its question over an empty song
A = "guidedTourEmptyAsk"
t = run("ask", [fromHelp("guidedTour"), "key tab", PANE, "key tab", "key tab", "key escape"], None)
want, seen = {r[1] for r in inside(t[0], A)}, [focus(x) for x in t[:5]]
ok(len(want) == 3 and set(seen) == want, "the question over an empty song holds the focus (%s, %s)" % (seen, sorted(want)))
ok(not inside(t[5], A) and focus(t[5]) == "menuBar/help", "Esc closes it and Help has the focus again (%s)" % focus(t[5]))

print("%d failure(s)" % len(failures))
sys.exit(1 if failures else 0)
