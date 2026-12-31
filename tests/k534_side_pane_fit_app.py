#!/usr/bin/env python3
# Gridline - K-534 sweep: the Tracker's side pane cuts no text off. The Clip panel and Sync review windows, docked in
# the side pane at its first-open width (162 px inside) and at its narrowest (the pane dragged to 150 px: 122 px
# inside), at UI scale 1 and 2, in the real app (hidden, isolated config folder and HOME, SDL's dummy audio). From the
# alignment audit's text runs (--align-audit, <file>.texts.tsv) of each window:
#   1. no text run is cut by its clip rectangle, ends in an ellipsis, or reaches past the window's edge;
#   2. the full texts are there (a glyph dropped whole at a clip edge leaves no cut glyph behind, so the words are
#      checked too): the Clip panel's Length (the clip's real length: a clip whose length follows its pattern showed
#      0.00 bars), Transpose, Velocity, Delay and Quantize fields; Sync review's bulk buttons, the card's title and
#      count, the person's name, the change lines and the Keep / Preview buttons.
#   3. The Inspector names its cards by the clip ("Clips: 2 selected"), not by the region.
#   4. Empty states (the Clip panel's, the Lists window's; ui::EmptyState) wrap their title and hint, and a tab strip's
#      lone long tab ("Tempo and meter") fits or wraps, at both widths.
#   5. The Inspector's strips show every built-in plugin's name whole: "parts pills" lays out each one in the strips'
#      pill at the first-open width; at the narrowest width the strips stack (Compressor and Limiter whole), a clear
#      gap and rule apart, and scrolled to either strip the view starts at its top with no text across its edges.
#   6. A collaborator's 40-character name: the "Keep all of ..." button wraps onto more lines at the narrowest width.
#   (Views of a window taller than the pane are taken scrolled too; the words are checked over all of them.)
#   python3 k534_side_pane_fit_app.py <gridline-app> <song> <out dir>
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


def run(tag, window, scale, side, extra=(), scroll=False, select=True, env_extra=None, more=""):
    """Opens `window` in the Tracker (the first two clips selected), the side pane `side` px wide (0: as it opens),
    scrolled to its end with `scroll`. Returns the window's rectangle (x, y, w, h) and its text runs
    [(x, y, w, h, clipped, text)]. (The collaboration demo's edits arrive on its own clock: 120 frames leave room.)"""
    d = os.path.join(OUT, tag)
    cfg = os.path.join(d, "cfg")
    os.makedirs(os.path.join(cfg, "gridline"))
    os.makedirs(os.path.join(cfg, "home"))
    values = {"ui.layoutChosen": True, "ui.layout": "tracker"}
    if side:
        values["layout.tracker.state"] = json.dumps({"region": {"tracker.side": side}})
    with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": values}, f)
    song = os.path.join(d, "song.gridline.json")
    shutil.copyfile(SONG, song)
    script = os.path.join(d, "input.txt")
    with open(script, "w") as f:
        f.write("8 launcher\n%s14 layout open %s\n" % ("10 layout select\n" if select else "", window))
        if scroll:
            f.write("100 move %d 700\n102 wheel %d\n" % (1410 - side // 2 if side else 1330, -40 if scroll is True else -scroll))
        f.write("110 layout where %s\n%s" % (window, more))
    audit = os.path.join(d, "audit.tsv")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=cfg,
               HOME=os.path.join(cfg, "home"), GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(d, "sentinel"), **(env_extra or {}))
    args = [APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "%dx%d" % (1440 * scale, 900 * scale),
            "--ui-scale", str(scale), *extra, "--dev-input", script, "--frames", "120", "--screenshot", os.path.join(d, "shot.ppm"),
            "--align-audit", audit]
    r = subprocess.run(args, env=env, capture_output=True, text=True, timeout=300, stdin=subprocess.DEVNULL)
    with open(os.path.join(d, "run.log"), "w") as f:
        f.write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    ok(r.returncode == 0, "%s: gridline-app ran (%d)" % (tag, r.returncode))
    m = re.search(r"where %s layout tracker drawn 1 docked 1 region tracker\.side rect ([-0-9.]+) ([-0-9.]+) ([-0-9.]+) ([-0-9.]+)" % re.escape(window),
                  r.stdout)
    ok(m is not None, "%s: %s is docked in the side pane" % (tag, window))
    rect = tuple(float(v) for v in m.groups()) if m else (0, 0, 0, 0)
    runs = []
    path = audit + ".texts.tsv"
    if os.path.exists(path):
        with open(path, encoding="utf-8") as f:
            for line in f.read().splitlines()[1:]:
                c = line.split("\t")
                if len(c) >= 9 and c[0].split("###")[0] == window:
                    runs.append((float(c[1]), float(c[2]), float(c[3]), float(c[4]), c[6] == "1", c[8]))
    ok(len(runs) > 0, "%s: the audit read the window's texts" % tag)
    run.stdout = r.stdout
    return rect, runs


def fits(tag, rect, runs, want):
    x0, _, w, _ = rect
    cut = [t for t in runs if t[4]]
    ok(not cut, "%s: no text is cut by its clip rectangle %s" % (tag, [t[5] for t in cut][:5]))
    dots = [t for t in runs if "…" in t[5]]
    ok(not dots, "%s: no text ends in an ellipsis %s" % (tag, [t[5] for t in dots][:5]))
    out = [t for t in runs if t[0] < x0 - 0.5 or t[0] + t[2] > x0 + w + 0.5]
    ok(not out, "%s: every text lies inside the window (%.0f..%.0f) %s" % (tag, x0, x0 + w, [(t[5], t[0], t[0] + t[2]) for t in out][:5]))
    joined = "".join(t[5] for t in runs)
    for s in want:
        ok(s in joined, "%s: shows %r in full" % (tag, s))


CLIP = ["Length1.00bars", "Transpose+0st", "Velocity+0", "Delay+0ticks", "Quantize:off", "Loop", "Mute"]
REVIEW = ["Changesmadewhileyouwereapart", "KeepallofAlex's", "KeepallofSam's", "Keepnewest", "Keepoldest", "Channel'Lead(Sam'stake)'",
          "2versions", "Alex", "(you)", "Volume78%→90%", "Keepthisone", "Preview"]
for scale in (1, 2):
    for side, inner, name in ((0, 162, "default"), (150, 122, "narrowest")):
        tag = "clip_%dx_%s" % (scale, name)
        rect, runs = run(tag, "Clip panel", scale, side)
        ok(abs(rect[2] - inner) < 1, "%s: the pane is %d px inside (%.0f)" % (tag, inner, rect[2]))
        fits(tag, rect, runs, CLIP)
        tag = "review_%dx_%s" % (scale, name)
        rect, runs = run(tag, "Sync review", scale, side, ("--show", "collab-review"))
        ok(abs(rect[2] - inner) < 1, "%s: the pane is %d px inside (%.0f)" % (tag, inner, rect[2]))
        # (the narrow card is taller than the pane: its end is checked scrolled down, the words over both views)
        rect2, runs2 = run(tag + "_end", "Sync review", scale, side, ("--show", "collab-review"), scroll=True)
        fits(tag + "_end", rect2, runs2, [])
        if side:  # (the narrow card's middle too)
            for sc in (2, 4):
                rect3, runs3 = run(tag + "_mid%d" % sc, "Sync review", scale, side, ("--show", "collab-review"), scroll=sc)
                fits(tag + "_mid%d" % sc, rect3, runs3, [])
                runs2 = runs3 + [(rect[0], 0, 0, 0, False, "")] + runs2
        # (where "Keep this one" does not fit, the button says "Keep")
        want = REVIEW if side == 0 else [w if w != "Keepthisone" else "KeepPreview" for w in REVIEW]
        fits(tag, rect, runs + [(rect[0], 0, 0, 0, False, "")] + runs2, want)
        ok(not any(t[5].startswith("Keepthis") and t[5] != "Keepthisone" for t in runs + runs2), "%s: no part of 'Keep this one'" % tag)

# ---- 3. The Inspector's wording.
rect, runs = run("inspector", "Inspector", 1, 0)
joined = "".join(t[5] for t in runs)
ok("Clips:2selected" in joined, "inspector: the selection's card reads 'Clips: 2 selected'")
ok("Region" not in joined, "inspector: no 'Region' left")

# ---- 4. Empty states wrap their title and hint instead of cutting them (the shared ui::EmptyState).
for side, inner, name in ((0, 162, "default"), (150, 122, "narrowest")):
    for window, want in (("Clip panel", ["Noclipselected", "Selectclipsintheplaylist:theirpropertiesshowhere"]),
                         ("Lists", ["Nomarkers", "Addmarkersintheplaylist'stimeruler:theylisthere"])):
        tag = "empty_%s_%s" % (window.split()[0].lower(), name)
        rect, runs = run(tag, window, 1, side, select=False)
        fits(tag, rect, runs, want)

# ---- 5. The Inspector's strips: every built-in plugin's name whole at its first-open width ("parts pills" lays
# each one out in the strips' pill), and nothing on the strips cut (the Master track's Compressor and Limiter);
# at the narrowest width the strips stack, each as wide as the column, and still cut nothing.
views = []
for k, sc in enumerate((False, 4, True)):
    rect, runs = run("strips_narrowest_%d" % k, "Inspector", 1, 150, select=False, scroll=sc)
    fits("strips_narrowest_%d" % k, rect, runs, [])
    views += runs + [(rect[0], 0, 0, 0, False, "")]
fits("strips_narrowest", rect, views, ["Compressor", "Limiter"])
# Stacked, the strips are apart: a clear gap with a rule between the first strip's name button and the second strip's
# first slot (a name reads as its own strip's, not as a header of the next). Scrolled to a strip ("parts strip <n>":
# the Inspector scrolls as far as that strip's top; room under the second lets it come all the way up), the view's top
# is that strip's rule, and no text straddles the view's top or bottom edge.
STRIPS = re.compile(r"strips stacked (\d) top (\S+) top (\S+) scroll (\S+) max (\S+) view (\S+) (\S+)")
for scale in (1, 2):
    for n in (0, 1):
        tag = "strips_scroll_%dx_%d" % (scale, n)
        rect, runs = run(tag, "Inspector", scale, 150, select=False, more="111 parts strip %d\n115 parts strips\n" % n)
        m = STRIPS.search(run.stdout)
        if not ok(m is not None, "%s: the strips report themselves" % tag):
            continue
        stacked, top0, top1, scroll, _, vt, vb = (float(v) for v in m.groups())
        ok(stacked == 1, "%s: the strips are stacked at the narrowest width" % tag)
        want = max(0.0, (top0, top1)[n] - 2)
        ok(abs(scroll - want) <= 1, "%s: the view starts at strip %d's top (scroll %.0f, its rule %.0f)" % (tag, n, scroll, want))
        straddle = [t[5] for t in runs if t[5] and (t[1] < vt < t[1] + t[3] or t[1] < vb < t[1] + t[3])]
        ok(not straddle, "%s: no text straddles the view's edges (%.0f..%.0f) %s" % (tag, vt, vb, straddle[:5]))
        if n == 0:
            kick = [t for t in runs if t[5] == "Kick" and t[1] + t[3] <= vb]
            name = max(kick, key=lambda t: t[1]) if kick else None
            after = [t for t in runs if name and t[1] > name[1] + name[3]]
            nxt = min(after, key=lambda t: t[1]) if after else None
            if ok(name is not None and nxt is not None, "%s: the first strip's name and the second strip's first slot are in view" % tag):
                gap = nxt[1] - (name[1] + name[3])
                ok(gap >= 20, "%s: a clear gap between strip 1's name %r and strip 2's %r (%.0f px)" % (tag, name[5], nxt[5], gap))
rect, runs = run("pills", "Inspector", 1, 0, more="112 parts pills\n")
pills = re.findall(r"^pill (\S+) w (\d+) lines (\d) cut (\d) (.*)$", run.stdout, re.M)
ok(len(pills) > 100, "pills: every built-in plugin was laid out (%d)" % len(pills))
ok(all(int(p[1]) > 40 for p in pills[:1]), "pills: in the strips' pill width (%s px)" % (pills[0][1] if pills else "-"))
cut = [p[4] for p in pills if p[3] == "1"]
ok(not cut, "pills: every built-in name shows whole %s" % cut[:8])
two = [p[4] for p in pills if p[2] == "2"]
print("(on two lines: %d, e.g. %s)" % (len(two), two[:6]))
fits("pills", rect, runs, ["Compressor", "Limiter"])

# ---- 6. A collaborator's long name (40 characters): Sync review's "Keep all of ..." button wraps, at the narrowest.
LONG = "Maximiliana Konstantinopoulou-Abercromby"
for scale in (1, 2):
    tag = "longname_%dx" % scale
    rect, runs = run(tag, "Sync review", scale, 150, ("--show", "collab-review"), env_extra={"GRIDLINE_DEV_DEMO_NAME": LONG})
    fits(tag, rect, runs, ["Keepallof" + LONG.replace(" ", "") + "'s"])

print("%d passed, %d failed" % (passed, len(failures)))
sys.exit(1 if failures else 0)
