#!/usr/bin/env python3
# Gridline - K-538 (K-539, the user's rule: no clipped or ellipsized text anywhere): the FL Studio export report shows
# every cell whole. Its table fitted each cell to its column with an ellipsis ("no audio copy: the channel play...",
# the note about settings that follow the song cut mid-word); the cells now wrap and their rows grow. A song with a
# Scribe on the song's key (a long detail and a long note) is exported in the real app (hidden, isolated config and
# HOME, SDL's dummy audio; --show flpexport opens the report) and the alignment audit's text runs of the report
# window are read: no run ends in an ellipsis, the note's end ("kept in the Gridline project only") is drawn, the
# audit finds no overlapping or clipped text in the window, and every run keeps as much room to its cell's right edge
# as it has to its left (GRIDLINE_DEV_FLPREPORT prints the columns). The line above the table names the file
# (GRIDLINE_DEV_FLP_NAME gives a long name): drawn whole, no run past the table's right edge. The first column's text
# keeps the cell padding from the table's visible left edge, as the inner columns do from their lines (it sat flush on
# the header band and on the shaded rows), and the last column's from the right edge. Dark and Light, at 100% and 200%;
# in German the note about settings that follow the song is a whole German sentence, drawn to its end.
#   python3 k538_flp_report_fit_app.py <gridline-app> <song> <out dir>
import os
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
failures = []
NAME = ("Festival remix extended edition - final mastered v12 (alt take) with the string section_"
        "Averyveryveryverylongwordwithoutanybreaks_2026-12-19.flp")
WIN = "FL Studio export report###flpexportreport"


def ok(cond, msg):
    print(("ok - " if cond else "FAIL: ") + msg, flush=True)
    if not cond:
        failures.append(msg)


def check(theme, scale, lang="en"):
    out = os.path.join(OUT, f"{theme}_{scale}_{lang}")
    shutil.rmtree(out, ignore_errors=True)
    cfg = os.path.join(out, "cfg")
    os.makedirs(os.path.join(cfg, "gridline"))
    os.makedirs(os.path.join(out, "home"))
    with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
        f.write('{"format": "gridline-settings", "values": {"theme.mode": "%s", "ui.layoutChosen": true}}\n' % theme)
    env = dict(os.environ, GRIDLINE_DEV_FLPREPORT="1", GRIDLINE_DEV_FLP_NAME=NAME, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all",
               GRIDLINE_QUIET_WINDOWS="1", GRIDLINE_LANG=lang, HOME=os.path.join(out, "home"), GRIDLINE_CONFIG_HOME=cfg,
               GRIDLINE_CACHE_DIR=os.path.join(out, "cache"))
    size = "1440x900" if scale == 1 else "2880x1800"
    tsv, shot = os.path.join(out, "audit.tsv"), os.path.join(out, "report.ppm")
    cmd = [APP, SONG, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", size, "--ui-scale", str(scale),
           "--show", "flpexport", "--frames", "90", "--align-audit", tsv, "--screenshot", shot]
    r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=300)
    if r.returncode != 0 or not os.path.exists(tsv + ".texts.tsv"):
        ok(False, f"{theme} {scale}x: the app exported the song and audited its report (rc {r.returncode})")
        return
    runs, boxes = [], []
    for line in open(tsv + ".texts.tsv", encoding="utf-8").read().splitlines()[1:]:
        cols = line.split("\t")
        if len(cols) >= 9 and cols[0] == WIN:
            runs.append(cols[8])
            boxes.append((float(cols[1]), float(cols[2]), float(cols[3]), cols[8]))
    # GRIDLINE_DEV_FLPREPORT: the table's columns, "flpreportcol <i> <min x> <max x> <cell padding>", and its top and
    # bottom and visible left and right edges, "flpreporttable <y0> <y1> <x0> <x1>" (screen px), each frame: the last are read
    columns, table = {}, (0.0, 0.0, 0.0, 0.0)
    for line in r.stderr.splitlines():
        p = line.split()
        if len(p) == 5 and p[0] == "flpreportcol":
            columns[int(p[1])] = (float(p[2]), float(p[3]), float(p[4]))
        if len(p) == 5 and p[0] == "flpreporttable":  # the table's frame (its cells, not the text around it)
            table = tuple(float(v) for v in p[1:])
    ok(len(columns) == 4, f"{theme} {scale}x: the report names its four columns ({len(columns)})")
    tight = []
    for (x, y, w, t) in boxes:
        for (c0, c1, pad) in columns.values():
            if c0 <= x < c1 and table[0] <= y < table[1]:
                left = x - c0
                right = c1 - (x + w)
                if left > 0.5 and right + 1.0 < left:
                    tight.append(f"{t[:24]} (left {left:.0f}, right {right:.0f})")
    ok(not tight, f"{theme} {scale}x: every cell's text keeps the left inset from its cell's right edge too ({tight[:3]})")
    # the outer columns: the same inset as the inner ones, from the table's visible edges
    pad = max((c[2] for c in columns.values()), default=0.0)
    cells = [(x, w, t) for (x, y, w, t) in boxes if table[0] <= y < table[1]]
    left = min((x for (x, _, _) in cells), default=0.0) - table[2]
    right = table[3] - max((x + w for (x, w, _) in cells), default=0.0)
    ok(pad > 0 and abs(left - pad) <= 1.0, f"{theme} {scale}x: the first column's text is inset as the inner columns' ({left:.0f} of {pad:.0f} px)")
    ok(pad > 0 and right + 1.0 >= pad, f"{theme} {scale}x: the last column's text keeps that inset on the right ({right:.0f} of {pad:.0f} px)")
    if lang == "de":  # (headings and names are other rows of the catalogue)
        ok("nurimGridline-Projektgespeichert." in "".join(runs), f"German {scale}x: the note about settings that follow the song is a whole German sentence")
        ok(not any("\u2026" in t for t in runs), f"German {scale}x: no cell is cut with an ellipsis")
        return
    ok(any(t.startswith("Details") for t in runs), f"{theme} {scale}x: the report's table is drawn ({len(runs)} text runs)")
    cut = [t for t in runs if "\u2026" in t]
    ok(not cut, f"{theme} {scale}x: no cell is cut with an ellipsis ({cut[:3]})")
    joined = "".join(runs)
    ok("keptintheGridlineprojectonly" in joined, f"{theme} {scale}x: the note about settings that follow the song is drawn to its end")
    # K-570 d: the plugin written, and only the setting that follows the song
    ok("GridlineSuiteplugin:Scribe" in joined and "FruityWrapper" not in joined, f"{theme} {scale}x: \"Written as\" names the Suite plugin")
    ok("Scribe'skeyfromthesong" in joined and "Notesfrom" not in joined, f"{theme} {scale}x: the note names only the setting that follows the song")
    ok(NAME.replace(" ", "") in joined, f"{theme} {scale}x: the saved line names the whole file")
    edge = max((c1 for (_, c1, _) in columns.values()), default=0.0)
    past = [f"{t[:24]} (ends {x + w:.0f}, edge {edge:.0f})" for (x, _, w, t) in boxes if x + w > edge + 1.0]
    ok(not past, f"{theme} {scale}x: no text runs past the table's right edge ({past[:3]})")
    bad = []
    for line in open(tsv, encoding="utf-8").read().splitlines()[1:]:
        cols = line.split("\t")
        if len(cols) >= 2 and cols[0] == WIN and cols[1] in ("overlap", "clip"):
            bad.append(line)
    ok(not bad, f"{theme} {scale}x: no overlapping or clipped text in the report ({bad[:2]})")


for theme in ("dark", "light"):
    for scale in (1, 2):
        check(theme, scale)
check("dark", 1, "de")

print(f"({len(failures)} failed)")
sys.exit(1 if failures else 0)
