#!/usr/bin/env python3
# Gridline - K-499 batch 2 (GitHub #93 items 2, 3, 5) in the real app (hidden, isolated config folder and HOME,
# SDL's dummy audio driver), Dark and Light, 100 % and 200 %:
#   item 2 - the mixer's inspector button (the toolbar's right end) hides the inspector and the strips take the
#            whole width; Ctrl+I in the mixer shows it again; the choice is kept in the settings. With Compact
#            strips the inspector starts at 200 px; each strip size keeps its own dragged width.
#   item 3 - the inspector's sections fold from their headers (kept per person); the EQ of a flat track
#            starts folded.
#   item 5 - the channel rack's size (rows 26 / 32 / 40 px) grows the knobs, the mixer box
#            and the steps without overlaps, the steps stay under the header's step lamps; the name column's
#            right edge drags its width (kept), a double-click goes back to automatic. The Tracker's Steps
#            page takes the same size.
#   collaboration: none of these choices reaches a collaborator or changes the shared song.
# Studio and the Tracker only: Clips and Smooth leave in 0.8.0 (user, 2026-12-11).
#   python3 k499_b2_app.py <gridline-app> <song.gridline.json> <out dir>
import json
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1], sys.argv[2], sys.argv[3]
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


def run(tag, layout, script, frames, theme="dark", scale=1, values=None, extra=(), size=(1600, 1000), song_file=None):
    d = os.path.join(OUT, tag)
    cfg = os.path.join(d, "cfg")
    os.makedirs(os.path.join(cfg, "gridline"))
    os.makedirs(os.path.join(cfg, "home"))
    v = {"ui.layoutChosen": True, "ui.layoutDev": True, "ui.layout": layout, "keys.profile": layout, "ui.menuStyle": layout,
         "theme.mode": theme, "ui.darkTheme": theme == "dark"}
    v.update(values or {})
    with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": v}, f)
    song = os.path.join(d, "song.gridline.json")
    shutil.copyfile(song_file or SONG, song)
    sp = os.path.join(d, "input.txt")
    with open(sp, "w") as f:
        f.write(script)
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=cfg,
               HOME=os.path.join(cfg, "home"), GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(d, "sentinel"))
    args = [APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size",
            "%dx%d" % (size[0] * scale, size[1] * scale), "--ui-scale", str(scale), "--dev-input", sp, "--frames", str(frames)]
    if layout != "studio":
        args += ["--layout-dev", "--layout", layout]
    r = subprocess.run(args + list(extra), env=env, capture_output=True, text=True, timeout=300, stdin=subprocess.DEVNULL)
    with open(os.path.join(d, "run.log"), "w") as f:
        f.write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    ok(r.returncode == 0, "%s: gridline-app ran (%d)" % (tag, r.returncode))
    saved = {}
    try:
        with open(os.path.join(cfg, "gridline", "settings.json")) as f:
            saved = json.load(f).get("values", {})
    except (OSError, ValueError):
        pass
    return r.stdout, saved


def rects(out, frame):
    """rectof frame N: name x0 y0 x1 y1 ... -> {name: (x0, y0, x1, y1) or None}"""
    m = re.search(r"^rectof frame %d:(.*)$" % frame, out, re.M)
    res = {}
    if not m:
        return res
    t = m.group(1).split()
    i = 0
    while i < len(t):
        if i + 1 < len(t) and t[i + 1] == "-":
            res[t[i]] = None
            i += 2
        else:
            res[t[i]] = tuple(float(x) for x in t[i + 1:i + 5])
            i += 5
    return res



def widen(scale):
    """Studio: drag the mixer's dock line from 1471 to 600 (as k338_mixer_zones), so it lays out side by side."""
    return "".join("%d %s\n" % (f, c) for f, c in ((10, "sdlmove %d %d" % (1471 * scale, 500 * scale)), (12, "sdldown 0"),
                                                    (14, "sdlmove %d %d" % (1300 * scale, 500 * scale)), (16, "sdlmove %d %d" % (1000 * scale, 500 * scale)),
                                                    (18, "sdlmove %d %d" % (600 * scale, 500 * scale)), (20, "sdlup 0")))


WIDE = (1920, 1080)
MIXR = "mixinsp mixstrips mixinspector mixsplit mixfold.effects mixfold.sends mixfold.strip mixfold.eq"

# ---- item 2 + 3: Studio's mixer ----
for theme in ("dark", "light"):
    for scale in (1, 2):
        tag = "studio_mix_%s_%d" % (theme, scale)
        script = (widen(scale) + "30 rectof " + MIXR + "\n"
                  "32 sdlat mixinsp\n34 sdldown 0\n36 sdlup 0\n"          # the button: hide
                  "50 rectof " + MIXR + "\n"
                  "52 shot \"%s\"\n" % os.path.join(OUT, tag + "_hidden.ppm") +
                  "54 sdlat mixstrips\n56 sdldown 0\n58 sdlup 0\n"        # focus the mixer
                  "60 mod ctrl 1\n61 key i\n62 mod ctrl 0\n"            # Ctrl+I: shown again
                  "76 rectof " + MIXR + "\n"
                  "78 sdlat mixfold.sends\n80 sdldown 0\n82 sdlup 0\n"   # fold Sends
                  "96 rectof " + MIXR + "\n"
                  "98 shot \"%s\"\n" % os.path.join(OUT, tag + "_folded.ppm") +
                  "100 quit discard\n")
        out, saved = run(tag, "studio", script, 104, theme, scale, size=WIDE, extra=["--hide", "rack", "--mixer-view", "sel1"])
        a, b, c, e = rects(out, 30), rects(out, 50), rects(out, 76), rects(out, 96)
        ok(a.get("mixinsp") is not None and a.get("mixinspector") is not None, "%s: the inspector and its button show at first" % tag)
        if a.get("mixinsp") and a.get("mixstrips") and a.get("mixinspector"):
            ok(a["mixinsp"][2] >= a["mixinspector"][2] - 12, "%s: the button sits at the toolbar's right end (%s)" % (tag, a["mixinsp"]))
            ok(a["mixfold.eq"] is None or a["mixfold.eq"][0] >= a["mixinspector"][0], "%s: the EQ's header is in the inspector" % tag)
        ok(b.get("mixinspector") is None and b.get("mixsplit") is None, "%s: a click on the button hides the inspector" % tag)
        if b.get("mixstrips") and a.get("mixinspector"):
            ok(abs(a["mixinspector"][2] - b["mixstrips"][2] - 6) <= 1, "%s: hidden, the strips end 6 px before the mixer's right edge, their margin (%.1f vs %.1f)" %
               (tag, b["mixstrips"][2], a["mixinspector"][2]))
        ok(c.get("mixinspector") is not None, "%s: Ctrl+I in the mixer shows it again" % tag)
        ok(saved.get("ui.mixerInspector", True) is True, "%s: shown again is kept" % tag)
        ok(saved.get("ui.mixer.fold.sends") == 1, "%s: folding Sends is kept (%s)" % (tag, saved.get("ui.mixer.fold.sends")))
        if c.get("mixfold.sends") and c.get("mixfold.strip") and e.get("mixfold.strip"):
            ok(e["mixfold.strip"][1] < c["mixfold.strip"][1] - 4, "%s: folded, Sends takes less room (Strip moves up %.1f)" %
               (tag, c["mixfold.strip"][1] - e["mixfold.strip"][1]))
        ok(saved.get("ui.mixer.fold.eq", -1) == -1, "%s: the EQ's own choice is left unmade" % tag)

# The button kept hidden in the settings: a new start shows no inspector.
out, saved = run("studio_hidden_kept", "studio", widen(1) + "30 rectof " + MIXR + "\n32 quit discard\n", 36, values={"ui.mixerInspector": False},
                 size=WIDE, extra=["--hide", "rack"])
r = rects(out, 30)
ok(r.get("mixinsp") is not None and r.get("mixinspector") is None, "kept: hidden at the next start, the button still there")

# Compact: the inspector starts at 200 px; a dragged width per strip size. (A song with 32 more mixer tracks, so the
# strips fill the mixer and the inspector does not take the rest.)
BIG = os.path.join(OUT, "big.gridline.json")
with open(SONG) as f:
    big = json.load(f)
for k in range(32):
    t = dict(big["mixer"][-1])
    t.update({"id": big["nextId"], "name": "Extra %d" % (k + 1), "slots": [], "sends": [{"level": 1, "to": big["mixer"][0]["id"]}]})
    big["nextId"] += 1
    big["mixer"].append(t)
with open(BIG, "w") as f:
    json.dump(big, f)
for scale in (1, 2):
    tag = "studio_compact_%d" % scale
    out, saved = run(tag, "studio", widen(scale) + "30 rectof " + MIXR + "\n32 quit discard\n", 36, scale=scale, size=WIDE,
                     values={"ui.mixerLayout": 0}, extra=["--hide", "rack", "--mixer-view", "compact,sel1"], song_file=BIG)
    r = rects(out, 30)
    if ok(r.get("mixinspector") is not None, "%s: the inspector shows" % tag):
        w = (r["mixinspector"][2] - r["mixinspector"][0])
        ok(abs(w - 200) <= 1.5, "%s: Compact: the inspector is 200 px (%.1f)" % (tag, w))
    # The label + field rows share one label column: at 200 px no field touches its label (6 px at least) and
    # every field stays inside the inspector (review 12-11).
    for theme in ("dark", "light"):
        tag = "studio_compact_rows_%s_%d" % (theme, scale)
        names = "insp.monlabel insp.monfield insp.trimlabel insp.trimfield insp.sendlabel insp.sendfield insp.latlabel insp.latfield mixinspector"
        out, saved = run(tag, "studio", widen(scale) + "30 rectof " + names + "\n32 shot \"%s\"\n34 quit discard\n" % os.path.join(OUT, tag + ".ppm"), 38,
                         theme, scale=scale, size=WIDE, values={"ui.mixerLayout": 0, "ui.mixer.fold.effects": 1},
                         extra=["--hide", "rack", "--mixer-view", "compact,sel1"], song_file=BIG)
        r = rects(out, 30)
        insp = r.get("mixinspector")
        for row in ("mon", "trim", "send", "lat"):
            lab, fld = r.get("insp.%slabel" % row), r.get("insp.%sfield" % row)
            if not ok(lab is not None and fld is not None and insp is not None, "%s: %s row drawn" % (tag, row)):
                continue
            ok(fld[0] - lab[2] >= 6 - 0.01, "%s: %s: the field keeps 6 px from its label (%.1f)" % (tag, row, fld[0] - lab[2]))
            ok(fld[2] <= insp[2] + 0.5, "%s: %s: the field stays inside the inspector (%.1f <= %.1f)" % (tag, row, fld[2], insp[2]))
            ok(fld[2] - fld[0] >= 36, "%s: %s: the field is wide enough for its text (%.1f)" % (tag, row, fld[2] - fld[0]))
        xs = {r["insp.%sfield" % k][0] for k in ("mon", "trim", "send", "lat") if r.get("insp.%sfield" % k)}
        ok(len(xs) == 1, "%s: the fields share one column (%s)" % (tag, sorted(xs)))
    tag = "studio_compact_kept_%d" % scale
    out, saved = run(tag, "studio", widen(scale) + "30 rectof " + MIXR + "\n32 quit discard\n", 36, scale=scale, size=WIDE,
                     values={"ui.mixerLayout": 0, "ui.mixerInspectorW.compact": 230, "ui.mixerInspectorW": 400},
                     extra=["--hide", "rack", "--mixer-view", "compact,sel1"], song_file=BIG)
    r = rects(out, 30)
    if r.get("mixinspector"):
        ok(abs(r["mixinspector"][2] - r["mixinspector"][0] - 230) <= 1.5, "%s: Compact uses its own dragged width (%.1f)" %
           (tag, r["mixinspector"][2] - r["mixinspector"][0]))

# The folded EQ's summary is drawn (its ink is the captions', checked on the pictures).
out, saved = run("studio_eq_summary", "studio", widen(1) + "30 rectof mixfoldsum.eq mixfold.eq\n32 quit discard\n", 36, size=WIDE,
                 extra=["--hide", "rack", "--mixer-view", "sel1"])
r = rects(out, 30)
ok(r.get("mixfoldsum.eq") is not None and r["mixfoldsum.eq"][2] - r["mixfoldsum.eq"][0] > 10, "the folded EQ shows its summary (%s)" % (r.get("mixfoldsum.eq"),))
# The EQ of a flat track starts folded; a shaped EQ starts open (the summary is checked in test_mixer_zones).
out, saved = run("studio_eq_flat", "studio", widen(1) + "30 rectof " + MIXR + "\n32 quit discard\n", 36, size=WIDE, extra=["--hide", "rack", "--mixer-view", "sel1"])
r = rects(out, 30)
ok(r.get("mixfold.eq") is not None, "flat EQ: its header shows")

# ---- item 5: the rack ----
ROW = re.compile(r"^  rowgeom 0 .*?pan ([-0-9. ]+?) vol ([-0-9. ]+?) mix ([-0-9. ]+?) name ([-0-9. ]+?) lamp ([-0-9. ]+?) steps ([-0-9. ]+?) phones ([-0-9. ]+?) phonestate", re.M)
RACK = re.compile(r"^rack frame (\d+): steps \d+ avail [-0-9.]+ nameW ([-0-9.]+) stepW ([-0-9.]+).*?rowsScrollMax ([-0-9.]+).*? rows (\d+).*\n  geom .*?rowPitch ([-0-9.]+)", re.M)
ICON = re.compile(r"^  rowgeom 0 .* icon ([-0-9.]+) ([-0-9.]+) ([-0-9.]+) ([-0-9.]+)$", re.M)


def rackgeom(out):
    m = list(RACK.finditer(out))
    g = list(ROW.finditer(out))
    if not m or not g:
        return None
    parts = [tuple(float(x) for x in g[-1].group(i).split()) for i in range(1, 8)]
    names = ("pan", "vol", "mix", "name", "lamp", "steps", "phones")
    ic = list(ICON.finditer(out))
    icon = tuple(float(ic[-1].group(i)) for i in range(1, 5)) if ic else (0, 0, 0, 0)
    return {"nameW": float(m[-1].group(2)), "stepW": float(m[-1].group(3)), "scrollMaxY": float(m[-1].group(4)), "rows": int(m[-1].group(5)),
            "pitch": float(m[-1].group(6)), "icon": icon, **dict(zip(names, parts))}


for layout, base in (("studio", 26),):
    prev = None
    for size in (0, 1, 2):
        for theme, scale in (("dark", 1), ("light", 2)):
            tag = "rack_%s_%d_%s_%d" % (layout, size, theme, scale)
            # Rack size chosen while the app runs (as from the rack menu): the floating rack grows once to fit.
            script = "5 toasts clear\n20 rack\n30 setting ui.rack.size %d\n60 rack\n62 shot \"%s\"\n64 quit discard\n" % (size, os.path.join(OUT, tag + ".ppm"))
            out, saved = run(tag, layout, script, 68, theme, scale, extra=["--pane", "rack"] if layout != "studio" else ["--show", "rack"])
            g = rackgeom(out)
            if not ok(g is not None, "%s: the rack reports its rows" % tag):
                continue
            g0 = rackgeom(out.split("rack frame 60")[0])
            ok(g["rows"] == 8 and g["scrollMaxY"] <= 0.5, "%s: every row fits after the size change (rows %d, scroll %.1f)" % (tag, g["rows"], g["scrollMaxY"]))
            sc = (1, 32 / 26, 40 / 26)[size]
            if g0:
                ok(g["nameW"] + 0.5 >= int(g0["nameW"] * sc), "%s: names at least Normal's width scaled (%.1f >= %d)" % (tag, g["nameW"], int(g0["nameW"] * sc)))
            ok(g["icon"][2] - g["icon"][0] > 4, "%s: the channel's icon shows (%s)" % (tag, g["icon"],))
            ok(g["stepW"] >= int(22 * sc) - 1, "%s: the steps grow to the size's own width (%.1f >= %d)" % (tag, g["stepW"], int(22 * sc) - 1))
            want = round(base * (1, 32 / 26, 40 / 26)[size])
            ok(abs((g["phones"][3] - g["phones"][1]) - round(18 * (1, 32 / 26, 40 / 26)[size])) <= 1, "%s: the headphones button grows with the size" % tag)
            kw = g["pan"][2] - g["pan"][0]
            ok(kw >= 22 - 0.5, "%s: the knobs are at least 22 px (%.1f)" % (tag, kw))
            order = ("phones", "pan", "vol", "mix", "name", "lamp", "steps")
            over = [order[i] + "/" + order[i + 1] for i in range(len(order) - 1) if g[order[i]][2] > g[order[i + 1]][0] + 0.5]
            ok(not over, "%s: the row's controls do not overlap (%s)" % (tag, over))
            ok(g["pitch"] >= want, "%s: rows at least %d px (pitch %.1f)" % (tag, want, g["pitch"]))
            if scale == 1 and prev is not None:
                ok(g["pitch"] > prev["pitch"] and kw > prev["pan"][2] - prev["pan"][0], "%s: rows and knobs grow from the size before" % tag)
            if scale == 1:
                prev = g

# The name column: a drag on its edge sets the width (kept), a double-click goes back to automatic.
for layout in ("studio",):
    for scale in (1, 2):
        tag = "rack_name_%s_%d" % (layout, scale)
        script = ("5 toasts clear\n30 rack\n31 rectof racknamesplit\n32 sdlat racknamesplit\n34 sdldown 0\n36 sdlrel 80 0\n38 sdlrel 40 0\n40 sdlup 0\n"
                  "56 rack\n58 quit discard\n")
        out, saved = run(tag, layout, script, 62, scale=scale, extra=["--pane", "rack"] if layout != "studio" else ["--show", "rack"])
        ws = [float(m.group(2)) for m in RACK.finditer(out)]
        r = rects(out, 31)
        ok(r.get("racknamesplit") is not None, "%s: the name column's edge is a handle" % tag)
        if len(ws) == 2:
            ok(abs(ws[1] - ws[0] - 120 / scale) <= 3, "%s: the drag widens the names by %d px (%.1f -> %.1f)" % (tag, 120 / scale, ws[0], ws[1]))
        ok(abs(float(saved.get("ui.rack.nameW", 0)) - (ws[1] if len(ws) == 2 else -1)) <= 1, "%s: the width is kept (%s)" % (tag, saved.get("ui.rack.nameW")))
        tag2 = tag + "_auto"
        script = "5 toasts clear\n30 rack\n32 sdlat racknamesplit\n34 sdldown 0\n35 sdlup 0\n36 sdldown 0\n37 sdlup 0\n50 rack\n52 quit discard\n"
        out, saved = run(tag2, layout, script, 56, scale=scale, values={"ui.rack.nameW": 300},
                         extra=["--pane", "rack"] if layout != "studio" else ["--show", "rack"])
        ws = [float(m.group(2)) for m in RACK.finditer(out)]
        ok(len(ws) == 2 and abs(ws[0] - 300) <= 1 and ws[1] < 300, "%s: a double-click goes back to automatic (%s)" % (tag2, ws))
        ok(float(saved.get("ui.rack.nameW", -1)) == 0, "%s: automatic is kept (%s)" % (tag2, saved.get("ui.rack.nameW")))

# The Tracker's Steps page takes the size.
shots = []
for size in (0, 2):
    tag = "tracker_steps_%d" % size
    run(tag, "tracker", "5 toasts clear\n20 tracker page Steps\n30 shot \"%s\"\n32 quit discard\n" % os.path.join(OUT, tag + ".ppm"), 36,
        values={"ui.rack.size": size})
    try:
        with open(os.path.join(OUT, tag + ".ppm"), "rb") as f:
            shots.append(f.read())
    except OSError:
        shots.append(b"")
ok(len(shots) == 2 and shots[0] and shots[1] and shots[0] != shots[1], "Tracker: the Steps page follows the rack's size")

# ---- collaboration: Alex's inspector, folds, rack size and name width send nothing to Sam ----
C = os.path.join(OUT, "collab")
os.makedirs(C)
for who in ("A", "B"):
    os.makedirs(os.path.join(C, "cfg" + who, "gridline"))
    os.makedirs(os.path.join(C, "cfg" + who, "home"))
    with open(os.path.join(C, "cfg" + who, "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": "studio"}}, f)
A = """5 collab profile Alex
10 collab new "{C}/Alex/Song"
20 collab invite "{C}/invite.txt"
21 waitfor collab-invite-ready 30
30 waitfor collab-connected 120
31 waitfor collab-synced 60
32 waitfor never 3
33 collab report "{C}/a0.json"
34 waitfor "file:{C}/b0.json" 150
40 sdlat mixinsp
41 sdldown 0
42 sdlup 0
44 mod ctrl 1
45 key i
46 mod ctrl 0
48 sdlat mixfold.effects
49 sdldown 0
50 sdlup 0
52 setting ui.rack.size 2
53 setting ui.rack.nameW 240
56 waitfor never 3
58 collab report "{C}/a1.json"
59 waitfor "file:{C}/b1.json" 150
65 quit discard
""".format(C=C)
B = """5 collab profile Sam
6 waitfor never 3
10 collab join "{C}/invite.txt" "{C}/Sam/Song"
11 waitfor collab-joined 120
12 waitfor never 3
13 collab report "{C}/b0.json"
20 waitfor "file:{C}/a1.json" 300
21 waitfor never 3
22 collab report "{C}/b1.json"
30 quit discard
""".format(C=C)
for who, script in (("A", A), ("B", B)):
    with open(os.path.join(C, who + ".txt"), "w") as f:
        f.write(script)


def env(who):
    return dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all",
                GRIDLINE_CONFIG_HOME=os.path.join(C, "cfg" + who), HOME=os.path.join(C, "cfg" + who, "home"))


pb = subprocess.Popen([APP, "--hidden", "--no-ui-sounds", "--no-update-check", "--dev-input", os.path.join(C, "B.txt")], env=env("B"),
                      stdout=open(os.path.join(C, "b.log"), "w"), stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)
pa = subprocess.Popen([APP, "--hidden", "--no-ui-sounds", "--no-update-check", "--size", "1920x1080", "--hide", "rack", "--mixer-view", "sel1",
                       "--dev-input", os.path.join(C, "A.txt")], env=env("A"), stdout=open(os.path.join(C, "a.log"), "w"), stderr=subprocess.STDOUT,
                      stdin=subprocess.DEVNULL)
rcs = []
for p in (pa, pb):
    try:
        rcs.append(p.wait(timeout=600))
    except subprocess.TimeoutExpired:
        p.kill()
        rcs.append(-9)


def digest(name):
    try:
        with open(os.path.join(C, name + ".json")) as f:
            return json.load(f).get("song")
    except (OSError, ValueError):
        return None


a0, a1, b0, b1 = digest("a0"), digest("a1"), digest("b0"), digest("b1")
ok(rcs == [0, 0], "collab: both apps quit cleanly (%s)" % rcs)
ok(a0 is not None and a0 == a1, "collab: Alex's view changes leave the shared song as it was")
ok(b0 is not None and b0 == b1 and b1 == a1, "collab: Sam's song is unchanged and the same as Alex's")
with open(os.path.join(C, "cfgA", "gridline", "settings.json")) as f:
    sa = json.load(f).get("values", {})
with open(os.path.join(C, "cfgB", "gridline", "settings.json")) as f:
    sb = json.load(f).get("values", {})
ok(sa.get("ui.mixer.fold.effects") == 1 and sa.get("ui.rack.size") == 2, "collab: Alex's choices are kept in Alex's settings")
ok(sb.get("ui.mixer.fold.effects", -1) == -1 and sb.get("ui.rack.size", 0) == 0 and sb.get("ui.rack.nameW", 0) == 0 and sb.get("ui.mixerInspector", True) is True,
   "collab: Sam's settings did not change")

print("%d passed, %d failed" % (passed, len(failures)))
if failures:
    print("FAILURES:\n  " + "\n  ".join(failures))
    sys.exit(1)
