#!/usr/bin/env python3
# Gridline - clips-audit: the Clips layout's windows checked in the real app (hidden, isolated config folder and HOME,
# SDL's dummy audio driver, no plugin scan). Each check is a fault the Clips audit found (analysis/reports/clips-audit).
#   1. The gaps between Clips' inset panels are the backdrop (Dark and Light): an idle divider drew the line colour,
#      a dark grey bar between the panels in Light.
#   2. Dialogs fit the work area under Clips' taller bars (1440x900 and 1280x800): the remote control settings
#      dialog was sized by Studio's 48 px top bar and reached under Clips' status line.
#   3. c080-clips-c (the Stage tiles redesign): View > Clip tiles (compact, normal, large) is a person's setting,
#      normal by default, and the grid's tiles follow it; an unnamed scene reads "Scene 3" in muted text, a named
#      one its name; the browser starts as a closed drawer.
#   python3 clips_audit_app.py <gridline-app> <song> <out dir>
import json
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
failures = []
passed = 0


def ok(cond, msg):
    global passed
    if cond:
        passed += 1
        print("ok - " + msg, flush=True)
    else:
        failures.append(msg)
        print("FAIL: " + msg, flush=True)
    return cond


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)


def run(tag, theme, lines, frames=60, size=(1440, 900), extra=(), layout="live", values=None, song_edit=None):
    """Runs the app in a fresh config; returns (stdout, image) where image is (w, h, bytes) of the last frame."""
    d = os.path.join(OUT, tag)
    cfg = os.path.join(d, "cfg")
    os.makedirs(os.path.join(cfg, "gridline"))
    os.makedirs(os.path.join(cfg, "home"))
    with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
        v = {"ui.layoutChosen": True, "ui.layout": layout, "keys.profile": layout, "ui.menuStyle": layout}
        v.update(values or {})
        json.dump({"format": "gridline-settings", "values": v}, f)
    song = os.path.join(d, "song.gridline.json")
    shutil.copyfile(SONG, song)
    if song_edit:
        with open(song) as f:
            j = json.load(f)
        song_edit(j)
        with open(song, "w") as f:
            json.dump(j, f)
    shot = os.path.join(d, "shot.ppm")
    script = os.path.join(d, "input.txt")
    with open(script, "w") as f:
        f.write("\n".join(["5 toasts clear"] + lines + ["%d shot \"%s\"" % (frames - 8, shot)]) + "\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=cfg,
               HOME=os.path.join(cfg, "home"))
    args = [APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "%dx%d" % size,
            "--dev-input", script, "--frames", str(frames)] + (["--light"] if theme == "light" else []) + list(extra)
    r = subprocess.run(args, env=env, capture_output=True, text=True, timeout=300, stdin=subprocess.DEVNULL)
    with open(os.path.join(d, "run.log"), "w") as f:
        f.write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    ok(r.returncode == 0, "%s: gridline-app ran (%d)" % (tag, r.returncode))
    img = None
    if os.path.exists(shot):
        with open(shot, "rb") as f:
            data = f.read()
        m = re.match(rb"P6\s+(\d+)\s+(\d+)\s+(\d+)\s", data)
        if m:
            img = (int(m.group(1)), int(m.group(2)), data[m.end():])
    ok(img is not None, "%s: the frame was saved" % tag)
    return r.stdout, img


def px(img, x, y):
    w, h, b = img
    o = (y * w + x) * 3
    return (b[o], b[o + 1], b[o + 2])


def close(a, b, tol=4):
    return all(abs(x - y) <= tol for x, y in zip(a, b))


def gap_runs(img, y, x0, x1, width):
    """Runs of at least `width` identical pixels along row y between x0 and x1: [(x, colour)]."""
    out, start = [], x0
    for x in range(x0 + 1, x1 + 1):
        if x == x1 or px(img, x, y) != px(img, start, y):
            if x - start >= width:
                out.append((start, px(img, start, y)))
            start = x
    return out


# ---------------------------------------------------------------- 1. the gaps between the panels
for theme in ("dark", "light"):
    out, img = run("gaps_" + theme, theme, [], extra=("--pane", "browser"))  # c080-clips-c: the drawer opened
    if img:
        backdrop = px(img, 2, 600)  # the outer margin, left of the browser
        # the 6 px gap between the browser and the clip grid (c080-clips-c: the drawer opened, 292 px wide inside an 8 px margin)
        runs = [r for r in gap_runs(img, 600, 250, 330, 5)]
        ok(any(close(c, backdrop) for _, c in runs),
           "%s: the gap beside the browser is the backdrop %s (runs %s)" % (theme, backdrop, runs))
        ok(not any(not close(c, backdrop) and sum(c) < sum(backdrop) - 40 for _, c in runs),
           "%s: no darker bar between the browser and the clip grid (runs %s)" % (theme, runs))

# ---------------------------------------------------------------- 2. dialogs inside the work area
for size in ((1440, 900), (1280, 800)):
    tag = "remote_%dx%d" % size
    out, img = run(tag, "dark", ["40 dialogfit"], size=size, extra=("--show", "remote"))
    rows = [ln for ln in out.splitlines() if ln.startswith("dialogfit window")]
    ok(any("Remote control settings" in ln for ln in rows), "%s: the remote control settings dialog is open" % tag)
    ok(rows and all("inside 1" in ln for ln in rows), "%s: every dialog inside the work area: %s" % (tag, rows))

# ---------------------------------------------------------------- 3. the Stage tiles redesign (c080-clips-c)
def named_scene(j):
    j["live"] = dict(j.get("live") or {}, scenes=[{}, {"name": "Chorus"}])


tiles = {}
for size, label in ((None, "default"), (0, "compact"), (1, "normal"), (2, "large")):
    out, img = run("tiles_" + label, "dark", ["30 livegrid"], values=({} if size is None else {"clips.tileSize": size}),
                   song_edit=named_scene)
    m = re.search(r"livegrid tiles (\d+) col (\d+) cell (\d+)", out)
    ok(m is not None, "tiles %s: the grid printed its tile size" % label)
    if m:
        tiles[label] = (int(m.group(1)), int(m.group(2)), int(m.group(3)))
    if label == "default":
        labels = {int(k): (t, how) for k, t, how in re.findall(r'livegrid scenelabel (\d+) "([^"]*)" (\w+)', out)}
        ok(labels.get(0) == ("Scene 1", "muted"), "an unnamed scene reads \"Scene 1\" in muted text: %s" % (labels.get(0),))
        ok(labels.get(1) == ("Chorus", "named"), "a named scene shows its name: %s" % (labels.get(1),))
        ok(labels.get(2) == ("Scene 3", "muted"), "a scene past the named ones reads \"Scene 3\", muted: %s" % (labels.get(2),))
        ok(not re.search(r'livegrid scenelabel \d+ "\d+"', out), "no scene label is a bare number")
if len(tiles) == 4:
    ok(tiles["default"] == tiles["normal"] and tiles["normal"][0] == 1, "tiles: normal by default %s" % (tiles["default"],))
    ok(tiles["compact"][0] == 0 and tiles["large"][0] == 2, "tiles: the setting picks the size")
    ok(tiles["compact"][2] < tiles["normal"][2] < tiles["large"][2] and tiles["compact"][1] < tiles["normal"][1] < tiles["large"][1],
       "tiles: compact smaller than normal, normal smaller than large %s" % (tiles,))
    ok(tiles["normal"][1:] == (152, 40), "tiles: normal tiles are 152 x 40 %s" % (tiles["normal"],))
out, img = run("tiles_bad", "dark", ["30 livegrid"], values={"clips.tileSize": 9})
ok("livegrid tiles 1 " in out, "tiles: an unknown saved size reads as normal")

# the browser is a closed drawer on a new start, opened by its bar button
out, img = run("drawer", "dark", ["30 layout dump"])
ok(re.search(r"region live\.browser visible 0", out) is not None,
   "the browser starts closed (a drawer)")

# c080-clips-arr: the view toggle, one icon button (it was a Grid | Arrangement switch): 26 px wide, as tall as the
# bar's other icon buttons and on their line, inside the window at 1440 and 1280, 1x and 2x; a click flips the view
# (the clip grid answers "livegrid" only while it is drawn) and a second click flips it back
for size, scale in (((1440, 900), 1), ((1280, 800), 1), ((1440, 900), 2)):
    tag = "viewtoggle_%dx%d_%dx" % (size[0], size[1], scale)
    out, img = run(tag, "dark", ["20 livegrid", "24 rectof clipsviewtoggle follow", "26 sdlat clipsviewtoggle", "28 sdldown 0", "29 sdlup 0",
                                 "34 rectof follow", "36 livegrid", "37 rectof follow",
                                 "38 sdldown 0", "39 sdlup 0", "40 rectof follow", "46 livegrid", "47 rectof follow"],
                   size=(size[0] * scale, size[1] * scale), extra=("--ui-scale", str(scale)))
    m = re.search(r"rectof frame 24: clipsviewtoggle ([\d.]+) ([\d.]+) ([\d.]+) ([\d.]+) follow ([\d.]+) ([\d.]+) ([\d.]+) ([\d.]+)", out)
    ok(m is not None, "%s: the toggle and Follow are drawn" % tag)
    if m:
        t = [float(v) for v in m.groups()[:4]]
        f = [float(v) for v in m.groups()[4:]]
        ok(abs((t[2] - t[0]) - 26) < 0.6 and abs((t[2] - t[0]) - (f[2] - f[0])) < 0.6, "%s: the toggle is an icon button's width (%s)" % (tag, t))
        ok(abs(t[1] - f[1]) < 0.6 and abs(t[3] - f[3]) < 0.6, "%s: as tall as Follow and on its line (%s, %s)" % (tag, t, f))
        ok(t[2] <= size[0], "%s: inside the window" % tag)
    ok(re.search(r"sdlat frame 26: clipsviewtoggle at", out) is not None, "%s: the pointer reaches the toggle" % tag)
    def answers(f0, f1):  # the clip grid's answers printed between two frame markers
        i, j = out.find("rectof frame %d:" % f0), out.find("rectof frame %d:" % f1)
        return -1 if i < 0 or j < 0 else out[i:j].count("livegrid tiles ")
    ok(out[:out.find("rectof frame 24:")].count("livegrid tiles ") == 1, "%s: the clip grid shows first" % tag)
    ok(answers(34, 40) == 0, "%s: a click shows the arrangement (no clip grid drawn)" % tag)
    ok(answers(40, 47) >= 1, "%s: a second click shows the clip grid again (an ask made in the arrangement waits for it)" % tag)

print("%d passed, %d failed" % (passed, len(failures)))
sys.exit(1 if failures else 0)
