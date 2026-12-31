#!/usr/bin/env python3
# Gridline - K-560: the ways into the Score window, held back (GRIDLINE_DEV_SCORE=0), offered (=1) and as
# shipped (core/HeldFeatures.h, kScoreReleased), in Studio and in the Tracker.
#   shipped   the menus, palette, shortcuts and page tabs are those of the state the switch names
#   held      no menu row, palette row, shortcut row or page tab names it, and the key does nothing
#   offered   Studio: View > Score stands right under Piano roll; the Tracker: a page after Roll; the palette finds and
#             opens it; its shortcut row has no key; one of the person's own opens it; the piano roll and the Score lead
#             to each other; everything else in the menus is as it was
#   python3 k560_ways_app.py <gridline-app> <song> <out dir>
import json, os, re, shutil, subprocess, sys

APP, DEMO, OUT = sys.argv[1:4]
fails = 0


def check(ok, what, more=""):
    global fails
    print(("ok - " if ok else "FAIL: ") + what + ("" if ok else "\n   " + str(more)), flush=True)
    fails += 0 if ok else 1


def run(tag, script, offered, layout="studio", values=None):
    out = os.path.join(OUT, tag)
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(os.path.join(out, "gridline"))
    os.makedirs(os.path.join(out, "home"))
    song = os.path.join(out, "song.gridline.json")
    shutil.copy(DEMO, song)
    v = {"ui.layoutChosen": True, "ui.layout": layout, "keys.profile": layout, "ui.menuStyle": layout}
    v.update(values or {})
    json.dump({"format": "gridline-settings", "values": v}, open(os.path.join(out, "gridline", "settings.json"), "w"))
    open(os.path.join(out, "in.txt"), "w").write("3 toasts clear\n4 typing off\n" + script)
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=out, HOME=os.path.join(out, "home"), SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1",
               GRIDLINE_QUIET_WINDOWS="1")
    env.pop("GRIDLINE_DEV_SCORE", None)
    if offered is not None:
        env["GRIDLINE_DEV_SCORE"] = "1" if offered else "0"
    r = subprocess.run([APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x900", "--dev-input", os.path.join(out, "in.txt")],
                       env=env, capture_output=True, text=True, timeout=180)
    open(os.path.join(out, "run.log"), "w").write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    if r.returncode:
        print("FAIL: %s: gridline-app ended with %d" % (tag, r.returncode))
        sys.exit(1)
    return r.stdout


def tree(o):
    m = re.search(r"MENUTREE BEGIN [^\n]*\n(.*)MENUTREE END", o, re.S)
    return m.group(1).splitlines() if m else []


def front(o):  # the window in front after each "focusinfo"
    return [re.search(r'focus "([^"]*)"', l).group(1).split("###")[-1].split("##")[0] for l in o.splitlines() if l.startswith("focusinfo")]


RELEASED = re.search(r"kScoreReleased = (true|false);", open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src", "core", "HeldFeatures.h")).read()).group(1) == "true"


def look(o):  # what a run says about menus, palette, shortcuts and page tabs
    return [l for l in o.splitlines() if re.match(r"(ROW\t|keys label|tracker pagestrip)", l)] + tree(o)


os.makedirs(OUT, exist_ok=True)
LOOK = "8 menutree dump\n10 palette dump\n12 keys label view.score\n14 tracker pagestrip\n"
for layout in ("studio", "tracker"):
    held = run("held_" + layout, LOOK + "16 palette run win:Score\n24 focusinfo\n28 quit discard\n", False, layout)
    shown = run("shown_" + layout, LOOK + "16 palette run win:Score\n24 focusinfo\n28 quit discard\n", True, layout)
    shipped = look(run("shipped_" + layout, LOOK + "28 quit discard\n", None, layout))
    check(shipped and shipped == look(shown if RELEASED else held) and shipped != look(held if RELEASED else shown), layout + ", as shipped: " + ("offered" if RELEASED else "held back"))
    a, b = tree(held), tree(shown)
    rows = [l for l in b if l not in a]
    check(a and not [l for l in a if re.search(r"(^|> )Score\t", l)], layout + ", held: no menu row")
    check(not re.search(r"^(?!palette frame).*win:Score", held, re.M) and "view.score" not in "\n".join(a), layout + ", held: no palette row")
    check("keys label view.score: - []" in held, layout + ", held: no shortcut")
    check("Score" not in front(held), layout + ", held: the palette opens nothing", front(held))
    check([l for l in b if l not in rows] == a and len(rows) == 2, layout + ", offered: two new menu rows, the rest as before", rows)
    sheet = [l for l in rows if l.startswith("File > Export > Sheet music...\t")]
    check(len(sheet) == 1, layout + ", offered: one is the sheet music, under File > Export", rows)
    rows = [l for l in rows if l not in sheet]
    where = [l.split("\t")[0] for l in b if l not in sheet]
    new = rows[0].split("\t")[0] if rows else ""
    check(new.split(" > ")[-1] == "Score" and where[where.index(new) - 1].split(" > ")[-1] == ("Piano roll" if layout == "studio" else "Roll"),
          layout + ", offered: it stands right under the piano roll", where[max(0, where.index(new) - 2):where.index(new) + 2] if new else "")
    check("win:Score" in shown, layout + ", offered: the palette finds it")
    check("keys label view.score: - []" in shown, layout + ", offered: no key of its own")
    check(front(shown) == ["Score"], layout + ", offered: the palette opens it, in front", front(shown))
    strips = [re.findall(r'"([^"]+)"', l) for o in (held, shown) for l in o.splitlines() if l.startswith("tracker pagestrip")]
    if layout == "tracker":
        check("Score" not in strips[0] and strips[1][strips[1].index("Roll") + 1] == "Score" and [x for x in strips[1] if x != "Score"] == strips[0],
              "tracker, offered: a page tab after Roll, the others as before", strips)

for layout in ("studio", "tracker"):  # there and back
    o = run("between_" + layout, "8 palette run win:Piano roll\n16 focusinfo\n20 devmenu piano\n24 menu click piano.openscore\n34 focusinfo\n"
            "36 menu open scmenu\n40 menu click score.openpiano\n50 focusinfo\n54 quit discard\n", True, layout)
    check(front(o) == ["Piano roll", "Score", "Piano roll"], layout + ": the piano roll's menu opens the Score, the Score's menu the piano roll", front(o))

for offered in (False, True):  # a key of the person's own
    for layout in ("studio", "tracker"):
        bind = {"keys.bindings" + ("" if layout == "studio" else ".tracker"): json.dumps({"view.score": ["Ctrl+Alt+Shift+Y"]})}
        o = run("key_%s_%d" % (layout, offered), "10 sdlkey y down ctrl+alt+shift\n11 sdlkey y up ctrl+alt+shift\n20 focusinfo\n24 quit discard\n", offered, layout, bind)
        check((front(o) == ["Score"]) == offered, layout + (", offered: their own key opens it" if offered else ", held: a key set for it does nothing"), front(o))

print("all checks passed" if not fails else "%d checks failed" % fails)
sys.exit(1 if fails else 0)
