#!/usr/bin/env python3
# Gridline - K-452: Smooth and Clips in Studio's styling, checked in the real app (hidden, isolated config
# folder and HOME, SDL's dummy audio driver). K-534: Smooth and Clips left with their layouts; what is left
# are the Studio runs these checks measured against, in Dark and Light: Studio's style report is written,
# and its tempo display, its control bar's group panels and its status bar are noted (each run ran and its
# offscreen frame was saved).
#   python3 k452_layout_look_app.py <gridline-app> <song> <out dir>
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


def run(tag, layout, theme, lines, frames=60, scale=1, extra=()):
    """Runs the app in a fresh config; returns (stdout, image) where image is (w, h, bytes) of the last shot."""
    d = os.path.join(OUT, tag)
    cfg = os.path.join(d, "cfg")
    os.makedirs(os.path.join(cfg, "gridline"))
    os.makedirs(os.path.join(cfg, "home"))
    with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": layout, "keys.profile": layout,
                                                             "ui.menuStyle": layout}}, f)
    song = os.path.join(d, "song.gridline.json")
    shutil.copyfile(SONG, song)
    shot = os.path.join(d, "shot.ppm")
    script = os.path.join(d, "input.txt")
    with open(script, "w") as f:
        f.write("\n".join(lines + ["%d shot \"%s\"" % (frames - 8, shot)]) + "\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=cfg,
               HOME=os.path.join(cfg, "home"))
    size = "%dx%d" % (1440 * scale, 900 * scale)
    args = [APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", size, "--ui-scale", str(scale),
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
            img = (int(m.group(1)), int(m.group(2)), data[m.end():], scale)
    ok(img is not None, "%s: the frame was saved" % tag)
    return r.stdout, img


def rects(out):
    """The last rectof line: {name: (x0, y0, x1, y1)} in logical px."""
    res = {}
    for ln in out.splitlines():
        if ln.startswith("rectof frame"):
            parts = ln.split(":", 1)[1].split()
            i = 0
            while i < len(parts):
                if i + 1 < len(parts) and parts[i + 1] == "-":
                    i += 2
                    continue
                if i + 4 < len(parts):
                    res[parts[i]] = tuple(float(v) for v in parts[i + 1:i + 5])
                i += 5
    return res


# ---------------------------------------------------------------- the style report
# The style report (every ImGui size and the colours' hash, the frame the shot is taken).
STYLE = ["Alpha", "DisabledAlpha", "WindowPadding.x", "WindowPadding.y", "WindowRounding", "WindowBorderSize", "WindowMinSize.x",
         "WindowMinSize.y", "WindowTitleAlign.x", "ChildRounding", "ChildBorderSize", "PopupRounding", "PopupBorderSize", "FramePadding.x",
         "FramePadding.y", "FrameRounding", "FrameBorderSize", "ItemSpacing.x", "ItemSpacing.y", "ItemInnerSpacing.x", "ItemInnerSpacing.y",
         "CellPadding.x", "CellPadding.y", "IndentSpacing", "ScrollbarSize", "ScrollbarRounding", "GrabMinSize", "GrabRounding", "TabRounding",
         "TabBorderSize", "SeparatorTextBorderSize", "DockingSeparatorSize", "FontSizeBase", "FontScaleMain"]


def style_report(tag, layout, theme):
    rep = os.path.join(OUT, tag + ".txt")
    run(tag, layout, theme, [], frames=40, extra=("--style-report", rep, "--screenshot", os.path.join(OUT, tag + "_end.ppm")))
    vals, col = {}, None
    if os.path.exists(rep):
        for ln in open(rep).read().splitlines():
            if ln.startswith("style "):
                vals = dict(zip(STYLE, ln.split()[1:]))
            elif ln.startswith("colours "):
                col = ln.split()[1]
    ok(bool(vals) and col is not None, "%s: the style report was written" % tag)
    return vals, col


for theme in ("dark", "light"):
    style_report("report_studio_" + theme, "studio", theme)

# ---------------------------------------------------------------- Studio's tempo display
for theme in ("dark", "light"):
    out, img = run("studio_" + theme, "studio", theme, ["30 rectof bar_tempo bar_group0"])
    st = rects(out).get("bar_tempo")
    ok(st is not None, "%s: Studio's tempo display is noted" % theme)

# ---------------------------------------------------------------- Studio's control bar
for theme in ("dark", "light"):
    out, img = run("bars_studio_" + theme, "studio", theme, ["30 rectof bar_tempo " + " ".join("bar_group%d" % i for i in range(8))])
    r = rects(out)
    g0 = r.get("bar_group0")
    ok(g0 is not None, "%s: Studio's group panels are noted" % theme)

# ---------------------------------------------------------------- Studio's status bar
for theme in ("dark", "light"):
    out, img = run("sb_studio_" + theme, "studio", theme, ["30 rectof statusbar"])
    sb = rects(out).get("statusbar")
    ok(sb is not None, "%s: Studio's status bar is noted" % theme)

print("%d passed, %d failed" % (passed, len(failures)), flush=True)
sys.exit(1 if failures else 0)
