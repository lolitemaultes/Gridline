#!/usr/bin/env python3
# Gridline - K-452: Smooth and Clips in Studio's styling, checked in the real app (hidden, isolated config
# folder and HOME, SDL's dummy audio driver). Every check runs in Dark and Light; the pixel checks read the
# app's own offscreen frame.
#   Light faults: Smooth's display (c080: a flat panel in the bar's own tones, Studio's group panel face) has
#   digits and captions that read on it; Clips' Main title is no dark slab in Light and its name reads on it.
#   Control bars: both start with the Gridline mark; Smooth's bar is Studio's height; Clips' groups stand on
#   Studio's group panels (one height, evenly spaced) and its numbers (tempo, meter, position) are Studio's
#   LCD; at 2x too.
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


def px(img, x, y):
    w, h, b, sc = img
    x, y = int(x * sc), int(y * sc)
    if x < 0 or y < 0 or x >= w or y >= h:
        return (0, 0, 0)
    o = (y * w + x) * 3
    return (b[o], b[o + 1], b[o + 2])


def lum(c):
    def ch(v):
        v /= 255.0
        return v / 12.92 if v <= 0.03928 else ((v + 0.055) / 1.055) ** 2.4
    return 0.2126 * ch(c[0]) + 0.7152 * ch(c[1]) + 0.0722 * ch(c[2])


def contrast(a, b):
    la, lb = lum(a), lum(b)
    return (max(la, lb) + 0.05) / (min(la, lb) + 0.05)


def colours(img, r, inset=3):
    """Every pixel colour inside a rectangle (inset by a few px), in device px."""
    w, h, b, sc = img
    x0, y0, x1, y1 = [int(v * sc) for v in r]
    i = int(inset * sc)
    out = []
    for y in range(y0 + i, y1 - i):
        for x in range(x0 + i, x1 - i):
            if 0 <= x < w and 0 <= y < h:
                o = (y * w + x) * 3
                out.append((b[o], b[o + 1], b[o + 2]))
    return out


def dominant(cols):
    counts = {}
    for c in cols:
        counts[c] = counts.get(c, 0) + 1
    return max(counts.items(), key=lambda kv: kv[1])[0] if counts else (0, 0, 0)


def close(a, b, tol=6):
    return all(abs(x - y) <= tol for x, y in zip(a, b))


# ---------------------------------------------------------------- palette and geometry
# The style report (every ImGui size and the colours' hash, the frame the shot is taken) per layout: Smooth
# draws with Studio's sizes and Studio's colours exactly (Studio all the way); Clips with Studio's fields,
# padding, corners and outlines inside its own inset bands (its margins, gaps, band rounding and row spacing).
STYLE = ["Alpha", "DisabledAlpha", "WindowPadding.x", "WindowPadding.y", "WindowRounding", "WindowBorderSize", "WindowMinSize.x",
         "WindowMinSize.y", "WindowTitleAlign.x", "ChildRounding", "ChildBorderSize", "PopupRounding", "PopupBorderSize", "FramePadding.x",
         "FramePadding.y", "FrameRounding", "FrameBorderSize", "ItemSpacing.x", "ItemSpacing.y", "ItemInnerSpacing.x", "ItemInnerSpacing.y",
         "CellPadding.x", "CellPadding.y", "IndentSpacing", "ScrollbarSize", "ScrollbarRounding", "GrabMinSize", "GrabRounding", "TabRounding",
         "TabBorderSize", "SeparatorTextBorderSize", "DockingSeparatorSize", "FontSizeBase", "FontScaleMain"]
CLIPS_OWN = {"WindowRounding", "ChildRounding", "PopupRounding", "ItemSpacing.x", "ItemSpacing.y", "TabRounding", "DockingSeparatorSize"}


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
    st_vals, st_col = style_report("report_studio_" + theme, "studio", theme)
    sm_vals, sm_col = style_report("report_smooth_" + theme, "logic", theme)
    cl_vals, cl_col = style_report("report_clips_" + theme, "live", theme)
    if not (st_vals and sm_vals and cl_vals):
        continue
    diff = [k for k in STYLE if sm_vals.get(k) != st_vals.get(k)]
    ok(not diff, "%s: Smooth draws with Studio's sizes (%s)" % (theme, ", ".join("%s %s/%s" % (k, sm_vals.get(k), st_vals.get(k)) for k in diff) or "all equal"))
    ok(sm_col == st_col, "%s: Smooth draws with Studio's colours (%s, Studio %s)" % (theme, sm_col, st_col))
    diff = [k for k in STYLE if k not in CLIPS_OWN and cl_vals.get(k) != st_vals.get(k)]
    ok(not diff, "%s: Clips' fields, padding, corners, outlines and captions are Studio's (%s)" %
       (theme, ", ".join("%s %s/%s" % (k, cl_vals.get(k), st_vals.get(k)) for k in diff) or "all equal"))
    ok(cl_vals.get("WindowRounding") == "6.00" and cl_vals.get("DockingSeparatorSize") == "6.00",
       "%s: Clips keeps its inset bands (rounding %s, gap %s)" % (theme, cl_vals.get("WindowRounding"), cl_vals.get("DockingSeparatorSize")))

# ---------------------------------------------------------------- Light faults (and the same in Dark)
for theme in ("dark", "light"):
    out, img = run("studio_" + theme, "studio", theme, ["30 rectof bar_tempo bar_group0"])
    st = rects(out).get("bar_tempo")
    sg0 = rects(out).get("bar_group0")
    # c080: a group panel's face (its padding band inside the outline, left of its first control)
    studio_panel = px(img, sg0[0] + 2, (sg0[1] + sg0[3]) * 0.5) if sg0 and img else None
    ok(st is not None, "%s: Studio's tempo display is noted" % theme)
    studio_well = dominant(colours(img, st)) if st and img else None
    # The digits only: bar_tempo also holds the tap-tempo hand at its right (a third of it), drawn in
    # the bar's ink; on Light's light well (smooth audit L4) that glyph out-read the digits.
    st_lcd = (st[0], st[1], st[0] + (st[2] - st[0]) * 0.66, st[3]) if st else None
    studio_ink = max((contrast(c, studio_well) for c in colours(img, st_lcd)), default=1.0) if studio_well else 1.0

    out, img = run("smooth_" + theme, "logic", theme, ["30 rectof bar_display"])
    disp = rects(out).get("bar_display")
    ok(disp is not None, "%s: Smooth's display is noted" % theme)
    if disp and img and studio_well:
        cols = colours(img, disp)
        well = dominant(cols)
        # c080 (Smooth redesign A, the user's pick): the display is a calm flat panel in the bar's own tones
        # (Studio's group panel face), its digits in the text colour; it was Studio's lit LCD well.
        ok(studio_panel is not None and close(well, studio_panel), "%s: Smooth's display is a flat panel in the bar's tones (%s, the group panels %s)" % (theme, well, studio_panel))
        best = max((contrast(c, well) for c in cols), default=1.0)
        ok(best >= 4.5, "%s: the display's digits read on it (%.2f:1 of 4.5:1 or more; Studio's LCD %.2f:1)" % (theme, best, studio_ink))
        caps = [c for c in cols if contrast(c, well) >= 3.0]
        ok(len(caps) >= 5, "%s: its captions read on it (%d px at 3:1 or more)" % (theme, len(caps)))
        if theme == "light":
            ok(lum(well) > 0.12, "light: the display is no dark slab (luminance %.3f)" % lum(well))

    out, img = run("clips_" + theme, "live", theme, ["30 rectof clipsmaintitle"])
    mt = rects(out).get("clipsmaintitle")
    ok(mt is not None, "%s: Clips' Main title is noted" % theme)
    if mt and img:
        cols = colours(img, mt, inset=1)
        fill = dominant(cols)
        best = max((contrast(c, fill) for c in cols), default=1.0)
        ok(best >= 4.5, "%s: Main's name reads on its title (%.1f:1)" % (theme, best))
        if theme == "light":
            ok(lum(fill) > 0.3, "light: Main's title is no dark slab (luminance %.3f)" % lum(fill))

# ---------------------------------------------------------------- control bars
CLIPS_BAR = ["bar_mark", "clipstempo", "clipspos", "clipsview"] + ["bar_group%d" % i for i in range(8)]
for theme in ("dark", "light"):
    def face(img, g):
        # a group panel's face: its padding band inside the outline (left of its first control)
        return px(img, g[0] + 2, (g[1] + g[3]) * 0.5)

    out, img = run("bars_studio_" + theme, "studio", theme, ["30 rectof bar_tempo " + " ".join("bar_group%d" % i for i in range(8))])
    r = rects(out)
    st = r.get("bar_tempo")
    studio_well = dominant(colours(img, st)) if st and img else None
    g0 = r.get("bar_group0")
    ok(g0 is not None, "%s: Studio's group panels are noted" % theme)
    studio_panel = face(img, g0) if g0 and img else None
    out, img = run("bars_smooth_" + theme, "logic", theme, ["30 rectof bar_mark bar_display " + " ".join("bar_group%d" % i for i in range(8))])
    r = rects(out)
    ok("bar_mark" in r, "%s: Smooth's bar starts with the Gridline mark" % theme)
    d = r.get("bar_display")
    ok(d is not None and abs((d[1] + d[3]) * 0.5 - (24 + 24)) <= 1.0,
       "%s: Smooth's bar is Studio's height (48 px under the menu row: the display centred at %s)" % (theme, d and (d[1] + d[3]) * 0.5))
    sgroups = [r[k] for k in ["bar_group%d" % i for i in range(8)] if k in r]
    ok(len(sgroups) >= 4, "%s: Smooth's controls stand in group panels (%d)" % (theme, len(sgroups)))
    if studio_panel and sgroups and img:
        faces = [face(img, g) for g in sgroups]
        ok(all(close(f, studio_panel) for f in faces), "%s: every Smooth group panel is Studio's (%s, Studio %s)" % (theme, faces, studio_panel))
        ok(len({(g[1], g[3]) for g in sgroups}) == 1, "%s: Smooth's group panels share one height (%s)" % (theme, sorted({(g[1], g[3]) for g in sgroups})))
    for scale in (1, 2):
        tag = "bars_clips_%s_%d" % (theme, scale)
        if scale == 2 and theme == "light":
            continue
        out, img = run(tag, "live", theme, ["30 rectof " + " ".join(CLIPS_BAR)], scale=scale)
        r = rects(out)
        ok("bar_mark" in r, "%s: Clips' menu row starts with the Gridline mark" % tag)
        groups = [r[k] for k in ["bar_group%d" % i for i in range(8)] if k in r]
        ok(len(groups) >= 4, "%s: Clips' controls stand in group panels (%d)" % (tag, len(groups)))
        if groups:
            ok(len({(g[1], g[3]) for g in groups}) == 1, "%s: the group panels share one height (%s)" % (tag, sorted({(g[1], g[3]) for g in groups})))
            gs = sorted(groups)
            ok(all(b[0] - a[2] >= 4 for a, b in zip(gs, gs[1:])), "%s: no two group panels touch or overlap" % tag)
            if studio_panel and img:
                faces = [face(img, g) for g in groups]
                ok(all(close(f, studio_panel) for f in faces), "%s: every group panel is Studio's (%s, Studio %s)" % (tag, faces, studio_panel))
        for k in ("clipstempo", "clipspos"):
            if k in r and img and studio_well:
                well = dominant(colours(img, r[k]))
                ok(close(well, studio_well), "%s: %s is Studio's LCD (%s, Studio %s)" % (tag, k, well, studio_well))
            else:
                ok(False, "%s: %s is noted" % (tag, k))

# ---------------------------------------------------------------- status bar and strips
for theme in ("dark", "light"):
    out, img = run("sb_studio_" + theme, "studio", theme, ["30 rectof statusbar"])
    sb = rects(out).get("statusbar")
    ok(sb is not None, "%s: Studio's status bar is noted" % theme)
    st_face = dominant(colours(img, sb, inset=1)) if sb and img else None
    out, img = run("sb_smooth_" + theme, "logic", theme, ["30 rectof statusbar bar_display"])
    r = rects(out)
    ssb = r.get("statusbar")
    ok(ssb is not None, "%s: Smooth has a status bar" % theme)
    if sb and ssb:
        ok(abs((ssb[3] - ssb[1]) - (sb[3] - sb[1])) < 0.5 and abs(ssb[3] - 900) < 0.5,
           "%s: Smooth's status bar is Studio's height along the foot (%s, Studio %s)" % (theme, ssb, sb))
        if st_face and img:
            face = dominant(colours(img, ssb, inset=1))
            ok(close(face, st_face), "%s: Smooth's status bar is Studio's colour (%s, Studio %s)" % (theme, face, st_face))
    if img:
        # the inspector's strips (x 210..440, y 150..330): no fill of the old slot blue or instrument green
        blue = green = 0
        for y in range(150, 330, 2):
            for x in range(210, 440, 2):
                c = px(img, x, y)
                blue += close(c, (0x23, 0x63, 0xB4), 10)
                green += close(c, (0x2F, 0x8A, 0x47), 10)
        ok(blue < 20 and green < 20, "%s: Smooth's strip slots are Studio's (no blue or green pills: %d, %d px)" % (theme, blue, green))

print("%d passed, %d failed" % (passed, len(failures)), flush=True)
sys.exit(1 if failures else 0)
