#!/usr/bin/env python3
# Gridline - K-499 batch 3 (GitHub #93 items 6 and 7), in the real app (hidden, an isolated config folder and
# HOME, SDL's dummy audio driver), in Studio and the Tracker at interface scale 1 and 2:
#   item 6, the control bar's added parts: two spaces and the chord readout are added from the bar's model as
#   the bar list adds them (and Studio's output meter shows its level number); each space stands 16 logical px
#   wide and widens the gap it stands in by exactly that; the chord readout is drawn and reads the chord of
#   the keys held (C E G: "C"), "-" once they are up; the output meter's level number shows when switched on;
#   a flexible space put before a part sends it (and what follows) to the far end of its side; no part
#   overlaps another; the bar is saved per person (settings.json) and comes back after a restart.
#   item 7, the Corners setting (Settings > Appearance): Square / Default / Round give the corner factor 0 / 1
#   / 2 in Studio, the interface's roundings follow (the window, frame and scroll bar
#   roundings x0 / x1 / x2 of the layout's); the Tracker keeps its own look in all three (factor 1); a plugin
#   editor's body keeps its own (factor 1, Studio's 3 px frames).
#   python3 k499_bar_parts_app.py <gridline-app> <song.gridline.json> <out dir>
import json
import os
import re
import shutil
import subprocess
import sys

APP, DEMO, OUT = sys.argv[1], sys.argv[2], sys.argv[3]
failures = []
passed = 0


def ok(cond, msg):
    global passed
    if cond:
        passed += 1
        print("ok " + msg)
    else:
        failures.append(msg)
        print("FAIL: " + msg)
    sys.stdout.flush()


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)


def run(tag, layout, scale, script, frames, keep=False):
    cfg = os.path.join(OUT, "cfg_" + tag.split("#")[0])
    if not keep:
        shutil.rmtree(cfg, ignore_errors=True)
        os.makedirs(os.path.join(cfg, "gridline"))
        os.makedirs(os.path.join(cfg, "home"))
        with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
            json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": layout, "keys.profile": layout,
                                                                 "ui.menuStyle": layout}}, f)
    song = os.path.join(cfg, "song.gridline.json")
    shutil.copyfile(DEMO, song)
    sp = os.path.join(OUT, tag.replace("#", "_") + ".txt")
    with open(sp, "w") as f:
        f.write(script)
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_CONFIG_HOME=cfg, HOME=os.path.join(cfg, "home"))
    size = "1920x1080" if scale == 1 else "3840x2160"  # (wide enough for every part of each bar)
    r = subprocess.run([APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", size, "--ui-scale", str(scale),
                        "--dev-input", sp, "--frames", str(frames)], env=env, capture_output=True, text=True, timeout=600)
    with open(os.path.join(OUT, tag.replace("#", "_") + ".log"), "w") as f:
        f.write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    ok(r.returncode == 0, "%s: the app ran (%d)" % (tag, r.returncode))
    return r.stdout, cfg


def parts(out, which):
    blocks = re.findall(r"BARPARTS \S+ frame \d+ edges \S+ \S+ n \d+\n((?:BARPART [^\n]*\n)*)", out)
    got = []
    if which < len(blocks):
        for line in blocks[which].splitlines():
            _, side, pid, x0, x1 = line.split()
            got.append((side, pid, float(x0), float(x1)))
    return got


def find(ps, pid):
    for p in ps:
        if p[1] == pid:
            return p
    return None


OUTPART = {"studio": "monitor", "tracker": None}  # (Studio's monitor; no output part in the Tracker)
# A part to put the flexible space before, and the side it is in (it and what follows go to the far end).
FLEX = {"studio": ("left", "chord"), "tracker": ("menurow", "chord")}
SIDE = {"studio": "left", "tracker": "menurow"}

for layout in ("studio", "tracker"):
    for scale in (1, 2):
        tag = "%s_%d" % (layout, scale)
        side, anchor = FLEX[layout]
        s = "5 toasts clear\n8 toolbar add space\n9 toolbar add space\n10 toolbar add chord\n"
        if OUTPART[layout]:
            s += "12 toolbar number %s on\n" % OUTPART[layout]
        s += "16 toolbar dump\n18 toolbar parts\n20 barcounters\n"
        s += "22 pads note on 60\n22 pads note on 64\n22 pads note on 67\n26 barchord\n28 pads note off 60\n28 pads note off 64\n28 pads note off 67\n32 barchord\n"
        s += "36 toolbar add flex %s %s before\n40 toolbar parts\n" % (side, anchor)
        s += "44 quit\n"
        out, cfg = run(tag, layout, scale, s, 50)
        dump = re.search(r"TOOLBAR \S+ own [^\n]*", out)
        d = dump.group(0) if dump else ""
        ok(" space " in d and " space:2 " in d and " chord" in d, "%s: two spaces and the chord readout on the bar (%s)" % (tag, d))
        if OUTPART[layout]:
            ok((" %s#" % OUTPART[layout]) in d, "%s: the output meter with its level number" % tag)
        else:
            ok(" output" not in d, "%s: no output part (the menu row's meter stays its own)" % tag)
        ps = parts(out, 0)
        sp1, sp2, ch = find(ps, "space"), find(ps, "space:2"), find(ps, "chord")
        op = find(ps, OUTPART[layout]) if OUTPART[layout] else True
        ok(sp1 is not None and sp2 is not None and ch is not None and op is not None, "%s: every added part is drawn (%s)" % (tag, [p[1] for p in ps]))
        if sp1 and sp2:
            ok(abs((sp1[3] - sp1[2]) - 16) < 0.6 and abs((sp2[3] - sp2[2]) - 16) < 0.6, "%s: a space is 16 px wide (%.1f, %.1f)" % (tag, sp1[3] - sp1[2], sp2[3] - sp2[2]))
            ok(abs(sp2[2] - sp1[3]) < 0.6, "%s: two spaces side by side make 32 px (%.1f)" % (tag, sp2[2] - sp1[3]))
        if ch:
            ok(ch[3] - ch[2] >= 40, "%s: the chord readout has room (%.1f)" % (tag, ch[3] - ch[2]))
        # No two parts of a side overlap (the flexible space and spaces are room, not controls).
        bad = []
        for i, a in enumerate(ps):
            for b in ps[i + 1:]:
                if a[0] == b[0] and a[2] < b[3] - 0.5 and b[2] < a[3] - 0.5:
                    bad.append("%s/%s" % (a[1], b[1]))
        ok(not bad, "%s: no parts overlap (%s)" % (tag, ",".join(bad)))
        if OUTPART[layout]:
            ok("level " in out[out.find("barcounters"):], "%s: the output meter's level number is drawn" % tag)
        held = re.search(r"barchord frame 26: (\S+)", out)
        ok(held is not None and held.group(1) == "C", "%s: the readout shows the held chord (%s)" % (tag, held.group(1) if held else None))
        up = re.search(r"barchord frame 32: (\S+)", out)
        ok(up is not None and up.group(1) == "-", "%s: and \"-\" once the keys are up (%s)" % (tag, up.group(1) if up else None))
        after = parts(out, 1)
        a0, a1, fl = find(ps, anchor), find(after, anchor), find(after, "flex")
        ok(fl is not None and a0 is not None and a1 is not None, "%s: the flexible space stands (%s)" % (tag, [p[1] for p in after]))
        if fl and a0 and a1:
            if layout == "tracker":  # laid from the meter: the parts before it go to the menus' end
                b0, b1 = find(ps, "space"), find(after, "space")
                ok(b0 is not None and b1 is not None and b1[2] < b0[2] - 100 and fl[3] - fl[2] > 100 and abs(a1[2] - a0[2]) < 0.6,
                   "%s: the flexible space opens room (space %.0f -> %.0f, %.0f wide; the chord stays by the meter)" % (tag, b0[2] if b0 else -1, b1[2] if b1 else -1, fl[3] - fl[2]))
            else:
                ok(a1[2] >= a0[2] - 0.5 and 0 <= a1[2] - fl[3] < 20, "%s: the part after the flexible space follows it (%s %.0f -> %.0f, flex %.0f..%.0f)" % (tag, anchor, a0[2], a1[2], fl[2], fl[3]))
                if layout == "studio":  # its side's last part ends a gap before the next group
                    nxt = "right"
                    end = max(p[3] for p in after if p[0] == side)
                    start = min(p[2] for p in after if p[0] == nxt)
                    ok(4 <= start - end <= 20, "%s: the parts after it end one gap before the %s group (%.1f)" % (tag, nxt, start - end))
        # Saved per person, back after a restart.
        with open(os.path.join(cfg, "gridline", "settings.json")) as f:
            vals = json.load(f).get("values", {})
        bar = vals.get("layout.%s.toolbar" % layout, "")
        ok("space:2" in bar and "chord" in bar and "flex" in bar and ('"number":true' in bar or not OUTPART[layout]), "%s: the bar is saved in the person's settings" % tag)
        out2, _ = run(tag + "#again", layout, scale, "10 toolbar dump\n12 quit\n", 16, keep=True)
        d2 = re.search(r"TOOLBAR \S+ own [^\n]*", out2)
        ok(d2 is not None and " flex" in d2.group(0) and " space:2" in d2.group(0) and " chord" in d2.group(0), "%s: and comes back after a restart" % tag)

# ---- item 7: the Corners setting ----
OWN = {"studio": (3, 4), "tracker": (0, 0)}  # the layout's frame and window rounding at Default
for layout in ("studio", "tracker"):
    tag = "corners_" + layout
    s = "5 toasts clear\n"
    for i, v in enumerate((0, 1, 2)):
        s += "%d setting ui.cornerScale %d\n%d corners\n" % (10 + i * 6, v, 13 + i * 6)
    s += "40 quit\n"
    out, _ = run(tag, layout, 1, s, 46)
    rows = re.findall(r"corners frame \d+ layout \S+ setting (\S+) factor (\S+) radius (\S+) (\S+) (\S+) window (\S+) child \S+ popup \S+ frame (\S+) grab \S+ tab \S+ scroll (\S+)\ncorners editor factor (\S+) radius (\S+) frame (\S+)", out)
    ok(len(rows) == 3, "%s: three reports (%d)" % (tag, len(rows)))
    for r in rows:
        k = float(r[0])
        f, rad, win, frm, scroll = float(r[1]), float(r[3]), float(r[5]), float(r[6]), float(r[7])
        want = 1.0 if layout == "tracker" else k  # the Tracker keeps its own look in all three
        ok(abs(f - want) < 1e-3, "%s %g: corner factor %.2f (want %.2f)" % (tag, k, f, want))
        ok(abs(rad - 3 * want) < 1e-3, "%s %g: theme radius %.2f" % (tag, k, rad))
        ok(abs(frm - OWN[layout][0] * want) < 1e-3 and abs(win - OWN[layout][1] * want) < 1e-3, "%s %g: the frame and window roundings follow (%.1f %.1f)" % (tag, k, frm, win))
        ok(layout == "tracker" and scroll == 0 or layout != "tracker" and abs(scroll - 10 * k) < 1e-3, "%s %g: the scroll bars too (%.1f)" % (tag, k, scroll))
        ok(float(r[8]) == 1.0 and float(r[9]) == 3.0 and float(r[10]) == 3.0, "%s %g: a plugin editor keeps its own corners (%s %s %s)" % (tag, k, r[8], r[9], r[10]))

print("%d passed, %d failed" % (passed, len(failures)))
sys.exit(1 if failures else 0)
