#!/usr/bin/env python3
# Gridline - Smooth's channel card (c080, the Smooth redesign A), in the real app (hidden, isolated config
# folder and HOME, SDL's dummy audio driver). The card replaced the inspector's two tall strips; every
# function they had must still be reached from it, with real clicks and drags:
#   1. the card follows the selected track (a region on Bass, then one on Chords) and the channel window
#      (opened on another track's sound, the card shows that track);
#   2. mute, solo and record arm; pan and level (drags); the instrument and an effect open; Add effect
#      opens the effect list; Add send makes a send to a new bus (shown on the card's second half);
#      the output moves to another new bus; each edit is one undo step where it edits the song;
#   3. one grid: in Dark and Light at 100 % and in Dark at 200 %, every row of the card inside the
#      inspector's column, its rows on one left and one right edge, M S R the same size with equal gaps,
#      and no two rows overlapping.
#   python3 c080_smooth_card_app.py <gridline-app> <song> <out dir>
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


def run(tag, theme, lines, frames, scale=1):
    d = os.path.join(OUT, tag)
    cfg = os.path.join(d, "cfg")
    os.makedirs(os.path.join(cfg, "gridline"))
    os.makedirs(os.path.join(cfg, "home"))
    with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layoutDev": True, "ui.layout": "logic",
                                                             "keys.profile": "logic", "ui.menuStyle": "logic"}}, f)
    song = os.path.join(d, "song.gridline.json")
    shutil.copyfile(SONG, song)
    script = os.path.join(d, "input.txt")
    with open(script, "w") as f:
        f.write("\n".join(lines) + "\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_CONFIG_HOME=cfg, HOME=os.path.join(cfg, "home"))
    args = [APP, song, "--hidden", "--layout-dev", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "%dx%d" % (1440 * scale, 900 * scale),
            "--ui-scale", str(scale), "--dev-input", script, "--frames", str(frames), "--screenshot", os.path.join(d, "end.ppm")]
    args += ["--light"] if theme == "light" else []
    r = subprocess.run(args, env=env, capture_output=True, text=True, timeout=300, stdin=subprocess.DEVNULL)
    with open(os.path.join(d, "run.log"), "w") as f:
        f.write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    ok(r.returncode == 0, "%s: gridline-app ran (%d)" % (tag, r.returncode))
    return r.stdout


CARD = re.compile(r"card frame \d+: track (-?\d+) \[([^\]]*)\] strip (-?\d+) shows (\w+) dest (-?\d+) muted (\d) solo (\d) armed (\d) volume ([-0-9.]+) "
                  r"pan ([-0-9.]+) fx (\d+) sends \[([^\]]*)\] out (-?\d+) group \[([^\]]*)\] auto (-?\d+) inst (\w+) settings (\d) fxeditor (-?\d+)/(-?\d+) undo (\d+)")
KEYS = ("track", "name", "strip", "shows", "dest", "muted", "solo", "armed", "volume", "pan", "fx", "sends", "out", "group", "auto", "inst", "settings",
        "fxstrip", "fxslot", "undo")


def cards(out):
    """Every "parts card" answer, in order, as dicts."""
    res = []
    for m in CARD.finditer(out):
        c = dict(zip(KEYS, m.groups()))
        for k in ("track", "strip", "dest", "muted", "solo", "armed", "fx", "out", "auto", "settings", "fxstrip", "fxslot", "undo"):
            c[k] = int(c[k])
        c["volume"], c["pan"] = float(c["volume"]), float(c["pan"])
        res.append(c)
    return res


TARGETS = ["cardown", "carddest", "cardmenu", "cardlevel", "cardpan", "cardmute", "cardsolo", "cardrec", "cardinst", "cardfx0", "fxslotempty", "cardsendadd",
           "cardout", "cardgroup", "cardauto"]


def rects(out, frame):
    m = re.search(r"rectof frame %d:([^\n]*)" % frame, out)
    if not m:
        return {}
    toks = m.group(1).split()
    res, i = {}, 0
    while i < len(toks):
        if i + 1 < len(toks) and toks[i + 1] == "-":
            i += 2
            continue
        res[toks[i]] = tuple(float(v) for v in toks[i + 1:i + 5])
        i += 5
    return res


def inspector_rect(out):
    m = re.search(r"region logic\.inspector visible 1 node 1 rect ([-0-9.]+) ([-0-9.]+) ([-0-9.]+) ([-0-9.]+)", out)
    return tuple(float(v) for v in m.groups()) if m else None


# ---- 3. one grid (and the targets the drags below use) ----
geom = {}
for tag, theme, scale in (("grid_dark", "dark", 1), ("grid_light", "light", 1), ("grid_dark_2x", "dark", 2)):
    out = run(tag, theme, ["30 clipsel 47", "40 layout dump", "42 rectof " + " ".join(TARGETS), "44 parts card"], 50, scale)
    r = rects(out, 42)
    insp = inspector_rect(out)
    if not ok(insp is not None and all(t in r for t in TARGETS), "%s: the card and every target are drawn (%s)" % (tag, ",".join(t for t in TARGETS if t not in r))):
        continue
    geom[tag] = r
    x, y, w, h = insp
    ok(all(r[t][0] >= x - 0.5 and r[t][2] <= x + w + 0.5 for t in TARGETS), "%s: every row inside the inspector's column %.0f..%.0f" % (tag, x, x + w))
    rows = ["cardinst", "cardfx0", "fxslotempty", "cardsendadd", "cardout", "cardgroup", "cardauto"]
    ok(len({round(r[t][0]) for t in rows}) == 1 and len({round(r[t][2]) for t in rows}) == 1, "%s: the list rows share one left and one right edge" % tag)
    ok(len({round(r[t][3] - r[t][1]) for t in rows + ["cardown"]}) == 1, "%s: every row the same height (%s)" % (tag, sorted({round(r[t][3] - r[t][1]) for t in rows})))
    sw = [round(r[t][2] - r[t][0]) for t in ("cardmute", "cardsolo", "cardrec")]
    sh = [round(r[t][3] - r[t][1]) for t in ("cardmute", "cardsolo", "cardrec")]
    gaps = [round(r["cardsolo"][0] - r["cardmute"][2]), round(r["cardrec"][0] - r["cardsolo"][2])]
    ok(len(set(sw)) == 1 and len(set(sh)) == 1 and gaps[0] == gaps[1] > 0, "%s: M S R the same size with equal gaps (%s %s %s)" % (tag, sw, sh, gaps))
    ok(abs(r["cardrec"][2] - r["cardout"][2] + 6) <= 1, "%s: R ends on the values' right edge" % tag)
    ok(abs(r["cardpan"][0] - (r["cardinst"][0] + 6)) <= 1 and abs(r["cardlevel"][0] - r["cardpan"][0]) <= 1, "%s: the level and pan start on the names' left edge" % tag)
    order = sorted(rows + ["cardown", "cardlevel", "cardpan"], key=lambda t: r[t][1])
    ok(all(r[order[i]][3] <= r[order[i + 1]][1] + 0.5 for i in range(len(order) - 1)), "%s: no two rows overlap" % tag)
    ok(r["cardauto"][3] <= y + h, "%s: the card fits the column at 900 px (ends %.0f, column %.0f)" % (tag, r["cardauto"][3], y + h))

# ---- 1 and 2: every function, with real clicks and drags (the windows that open over the tracks last) ----
g = geom.get("grid_dark")
if g:
    def centre(t):
        return int(round((g[t][0] + g[t][2]) * 0.5)), int(round((g[t][1] + g[t][3]) * 0.5))
    px, py = centre("cardpan")
    lx, ly = centre("cardlevel")
    lines = ["30 clipsel 47", "34 parts card",
             "40 sdlat cardmute", "42 sdldown 0", "43 sdlup 0", "48 parts card",
             "50 sdlat cardsolo", "52 sdldown 0", "53 sdlup 0", "58 parts card",
             "60 sdlat cardrec", "62 sdldown 0", "63 sdlup 0", "68 parts card",
             "70 sdlmove %d %d" % (px, py), "72 sdldown 0", "74 sdlmove %d %d" % (px, py - 30), "76 sdlmove %d %d" % (px, py - 50), "78 sdlup 0", "82 parts card",
             "84 sdlmove %d %d" % (lx, ly), "86 sdldown 0", "88 sdlmove %d %d" % (lx - 30, ly), "90 sdlmove %d %d" % (lx - 60, ly), "92 sdlup 0", "96 parts card",
             "100 sdlat fxslotempty", "102 sdldown 0", "103 sdlup 0", "106 slotpick", "108 closepopups",
             "112 sdlat cardsendadd", "114 sdldown 0", "115 sdlup 0", "120 atitem \"New bus\"", "122 down 0", "123 up 0", "130 parts card",
             "132 sdlat cardout", "134 sdldown 0", "135 sdlup 0", "140 atitem \"New bus\"", "142 down 0", "143 up 0", "150 parts card",
             "152 sdlat cardinst", "154 sdldown 0", "155 sdlup 0", "160 parts card",
             "162 sdlat cardfx0", "164 sdldown 0", "165 sdlup 0", "170 parts card",
             "174 clipsel 53", "178 parts card",
             "180 clipsel 47", "184 typing select Chords open", "190 parts card",
             "196 quit discard"]
    out = run("functions", "dark", lines, 206)
    c = cards(out)
    if ok(len(c) == 12, "the card answered every ask (%d of 12)" % len(c)):
        a0, mute, solo, arm, pan, lvl, send, outp, inst, fx, chords, follow = c[0], c[1], c[2], c[3], c[4], c[5], c[6], c[7], c[8], c[9], c[10], c[11]
        ok(a0["track"] == 1 and a0["name"] == "Bass" and a0["inst"] == "yes" and a0["fx"] >= 1 and a0["shows"] == "own",
           "a region on Bass: the card shows Bass, its instrument and its chain (%s)" % a0)
        ok(mute["muted"] == 1 and mute["undo"] == a0["undo"] + 1, "M mutes the strip, one undo step")
        ok(solo["solo"] == 1 and solo["undo"] > mute["undo"], "S solos the strip")
        ok(arm["armed"] == 1, "R arms the track for recording")
        ok(abs(pan["pan"] - arm["pan"]) > 0.01 and pan["undo"] > arm["undo"], "a drag on the pan knob pans the strip (%.3f -> %.3f)" % (arm["pan"], pan["pan"]))
        ok(lvl["volume"] < pan["volume"] - 0.01 and lvl["undo"] == pan["undo"] + 1, "a drag on the level lowers it, one undo step (%.3f -> %.3f)" % (pan["volume"], lvl["volume"]))
        ok(inst["settings"] == 1, "the instrument row opens the instrument")
        ok(fx["fxstrip"] == a0["strip"] and fx["fxslot"] >= 0, "an effect row opens that effect (%d/%d)" % (fx["fxstrip"], fx["fxslot"]))
        m = re.search(r"slotpick frame \d+ [^\n]* open 1 ", out)
        ok(m is not None, "Add effect opens the effect list")
        ok(send["sends"] != "" and send["dest"] == int(send["sends"].split(",")[-1]), "Add send > New bus sends to a new bus, shown on the card (sends [%s], dest %d)" % (send["sends"], send["dest"]))
        ok(outp["out"] > 0 and outp["out"] != send["dest"] and outp["dest"] == outp["out"], "Output > New bus moves the output (out %d)" % outp["out"])
        ok(chords["track"] == 2 and chords["name"] == "Chords" and chords["strip"] != a0["strip"], "a region on Chords: the card follows the selected track")
        ok(follow["track"] == 2 and follow["name"] == "Chords", "a region on Bass, the channel window opened on Chords' sound: the card follows the window (%s)" % follow["name"])

print("\n%d passed, %d failed" % (passed, len(failures)))
for f in failures:
    print("FAIL: " + f)
sys.exit(1 if failures else 0)
