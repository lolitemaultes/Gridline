#!/usr/bin/env python3
# Gridline - K-678: every control of a built-in plugin has a menu, a type-in field and a list of its own, in the real app
# (hidden, a config folder of its own, SDL's dummy audio driver). Two controls whose popup has one id show both contents
# in one popup, and "Type a value..." then types into several parameters.
#   A. "fitall" opens every built-in plugin's window; "popupcheck" watches each popup the code asks for, open or not: no id is
#      asked for by two controls in one frame.
#   B. In some plugins (all: "all" as the last argument) every parameter control the window names is right-clicked: one menu
#      opens, only one control's code fills it, and its "Type a value..." opens one field; a left click never opens a shared list,
#      and nothing is opened that no code shows ("popuplost": the opener and the menu on two id levels).
#   C. Parametric EQ: "Type a value..." under Band 1 order sets the order, under Band 1 type the type, and nothing else changes.
#   python3 k678_param_menus_app.py <gridline-app> <Gridline.gridline.json> <out dir> [all | <type>,<type>]
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1], sys.argv[2], sys.argv[3]
WHICH = sys.argv[4] if len(sys.argv) > 4 else ""
SOME = ["gl.pads", "gl.twinva", "gl.fingerbass", "gl.scribe", "gl.eq", "gl.bitcrush", "gl.splitter", "gl.xyzctl", "gl.scduck", "gl.plasma"]
TYPE = "Type a value..."
STEP = 11  # frames for one control: point, right click, look, choose the row, look, close
failures = 0


def check(ok, what):
    global failures
    failures += 0 if ok else 1
    print(("ok - " if ok else "FAIL: ") + what[:1500])


shutil.rmtree(OUT, ignore_errors=True)
runs = 0


def run(args, lines, frames):
    global runs
    runs += 1
    d = os.path.join(OUT, "r%d" % runs)
    os.makedirs(os.path.join(d, "home"))
    with open(os.path.join(d, "in.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=d, HOME=os.path.join(d, "home"))
    env.pop("GRIDLINE_FIT_ONLY", None)
    with open(os.path.join(d, "run.log"), "w") as log:
        try:
            rc = subprocess.run([APP, SONG, "--hidden", "--no-ui-sounds", "--size", "1920x1080", "--frames", str(frames), "--dev-input", os.path.join(d, "in.txt"),
                                 "--hide", "playlist", "--hide", "browser", "--hide", "piano", "--hide", "mixer", "--hide", "rack"] + args,
                                env=env, stdout=log, stderr=subprocess.STDOUT, timeout=420).returncode
        except subprocess.TimeoutExpired:
            rc = "timeout"
    text = open(os.path.join(d, "run.log"), errors="replace").read()
    if rc != 0:
        check(False, "the app ran (exit %s, %s)" % (rc, d))
    return text


# A
out = run([], ["2 popupcheck on", "4 fitall 12"], 4000)
types, shared, pending = [], [], []
for l in out.split("\n"):
    if l.startswith("popupshare "):
        pending.append(re.sub(r" 0x\w+| window \"[^\"]*\"", "", l[11:]))
    m = re.match(r"edfit plugin (\S+)", l)
    if m:
        types.append(m.group(1))
        shared += [(m.group(1), p) for p in pending]
        pending = []
check(len(types) > 150 and "edfit done" in out, "%d plugin windows were open" % len(types))
check(not shared, "no popup is shared by two controls: %d in %s %s" % (len(shared), sorted({t for t, _ in shared}), shared[:4]))


# B
def controls(kind_args):
    text = run(kind_args, ["30 paths"], 34)
    return [p for p in re.findall(r"(?m)^path (\S+) at \S+ \S+ param", text) if re.match(r"(fxEditor|channel\w*|plugin\w*)\W", p)]


clicked = menus = fields = 0
bad = []
for t in types if WHICH == "all" else WHICH.split(",") if WHICH else SOME:
    here = controls(["--plugin", t])
    if WHICH == "" and len(here) == 0:
        check(False, "%s: no control found" % t)
    if WHICH == "":
        here = here[::max(1, (len(here) + 23) // 24)]  # (some of them, all over the window; A looks at each)
    for i in range(0, len(here), 60):
        lines, f, at = ["2 popupcheck on"], 30, {}
        for p in here[i:i + 60]:
            at[f + 5] = p
            lines += ["%d atpath %s" % (f, p), "%d down 1" % (f + 1), "%d up 1" % (f + 2), "%d popups" % (f + 5), "%d atitem \"%s\"" % (f + 5, TYPE),
                      "%d down 0" % (f + 6), "%d up 0" % (f + 7), "%d popups" % (f + 10), "%d closepopups" % (f + 10)]
            f += STEP
            lines += ["%d atpath %s" % (f, p), "%d down 0" % (f + 1), "%d up 0" % (f + 2), "%d closepopups" % (f + 6)]
            f += 7
        text = run(["--plugin", t], lines, f + 6)
        looks = {}
        for body, fr in re.findall(r"((?:popup 0x.*\n)*)popups frame (\d+) open", text):
            looks[int(fr)] = re.findall(r'popup 0x\w+ "([^"]*)" asked (\d+) shown (\d+)', body)
        for fr, p in at.items():
            clicked += 1
            menu, field = looks.get(fr, []), looks.get(fr + 5, [])
            menus += 1 if menu else 0
            fields += 1 if field and "type" in field[0][0] else 0
            for look in (menu, field):
                if len(look) > 1 or any(n != "1" or shown != "1" for _, n, shown in look):
                    bad.append((t, p, look))
        bad += [(t, l) for l in text.split("\n") if l.startswith(("popupshare", "popuplost"))]
check(not bad, "every menu, field and list is one control's own: %d wrong %s" % (len(bad), bad[:6]))
check(menus > 0.7 * clicked and fields > 0.6 * clicked, "%d controls right-clicked, %d menus, %d type-in fields" % (clicked, menus, fields))

# C
EQ = ["--plugin", "gl.eq"]
named = controls(EQ)
wrote = {}
PARAMS = 200  # more than it has
for what in ("Type", "Order"):
    at = [p for p in named if p.endswith("/band1" + what)]
    check(len(at) == 1, "the %s button of band 1: %s" % (what, at))
    if not at:
        continue
    text = run(EQ, ["28 fxparam %d" % k for k in range(PARAMS)] + ["30 atpath %s" % at[0], "32 down 1", "33 up 1", '40 atitem "%s"' % TYPE, "42 down 0", "43 up 0", '52 text "1"',
                    "56 key enter"] + ["64 fxparam %d" % k for k in range(PARAMS)], 70)
    values = [dict(re.findall(r"(?m)^fxparam frame %d: (\d+) = (\S+) undo" % fr, text)) for fr in (28, 64)]
    wrote[what] = {k: (v, values[1].get(k)) for k, v in values[0].items() if v != values[1].get(k)}
    check(len(values[0]) > 20 and len(wrote[what]) == 1, "a value typed under Band 1 %s changes one parameter: %s" % (what, wrote[what]))
check(len(wrote) == 2 and wrote["Type"].keys() != wrote["Order"].keys(), "and it is not the same one: %s" % wrote)

print("%d failures" % failures)
sys.exit(1 if failures else 0)
