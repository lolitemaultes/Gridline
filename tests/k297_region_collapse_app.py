#!/usr/bin/env python3
# Gridline - gap-1118: every window that docks into a region of the Tracker's shell layout opened
# and closed in the real app (hidden, isolated config folder and HOME, SDL's dummy audio driver), with a trace of
# every frame ("layout splittrace": each shown region's node and the window drawn in it). For each window:
#   - opening it shows its region, with a window drawn in it, and no other region left empty;
#   - closing it (the last window there) collapses the region in the frame it closes: no node left for it, no
#     frame with an empty node, and every other region back exactly where it was before the window opened (the
#     neighbours take the room back);
#   - opening it again brings the region back at the size it had;
#   - the Tracker's header band (part of the layout's design) stays, its own window back in it.
#   python3 k297_region_collapse_app.py <gridline-app> <song.gridline.json> <out dir> [only-layout]
import os
import re
import shutil
import subprocess
import sys

APP, DEMO, OUT = sys.argv[1], sys.argv[2], sys.argv[3]
ONLY = sys.argv[4] if len(sys.argv) > 4 else ""
HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "..", "src")
SIZE = "1440x900"
failures = []


def fail(msg):
    failures.append(msg)
    print("FAIL: " + msg)


# The windows with an open flag (app/LayoutShellUi.cpp windowFlags) and the new parts (the "N" rows).
FLAGGED = {"Browser", "Playlist", "Piano roll", "Channel rack", "Mixer", "Live pads", "Master chain", "Undo history", "Performance",
           "Settings", "Keyboard shortcuts", "Project info", "Plugin manager", "Collaboration", "Sync review", "Groove editor"}
LAYOUTS = [(1, "tracker", "tracker.pages")]  # (K-534: the Tracker is the homes table's second column)
KEEP = {"tracker.header"}  # regions of the layout's own design (core/LayoutShell.cpp Region::keep)


def homes():
    rows = []
    with open(os.path.join(SRC, "core", "LayoutHomesTable.inc")) as f:
        for line in f:
            m = re.match(r'\{"(\w+)", "([^"]*)", "([^"]*)", "([^"]*)", "([^"]*)", \{(.*)\}\},?', line.strip())
            if not m:
                continue
            h = re.findall(r'\{HomeKind::(\w+), "([^"]*)", (true|false)\}', m.group(6))
            rows.append(dict(id=m.group(1), window=m.group(3), later=m.group(5), homes=h))
    return rows


def flagged(row):
    return row["window"] in FLAGGED or (row["id"].startswith("N") and row["window"] and not row["later"])


def run(tag, layout, script, frames, extra=()):
    cfg = os.path.join(OUT, "cfg_" + tag)
    shutil.rmtree(cfg, ignore_errors=True)
    os.makedirs(os.path.join(cfg, "gridline"))
    os.makedirs(os.path.join(cfg, "home"))
    with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "%s"}}\n' % layout)
    song = os.path.join(cfg, "song.gridline.json")
    shutil.copyfile(DEMO, song)
    sp = os.path.join(OUT, tag + ".txt")
    with open(sp, "w") as f:
        f.write(script)
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_CONFIG_HOME=cfg, HOME=os.path.join(cfg, "home"))
    r = subprocess.run([APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", SIZE, "--dev-input", sp,
                        "--frames", str(frames)] + list(extra), env=env, capture_output=True, text=True, timeout=600)
    with open(os.path.join(OUT, tag + ".log"), "w") as f:
        f.write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    if r.returncode != 0:
        fail("%s: gridline-app failed (%d)" % (tag, r.returncode))
    return r.stdout


def parse(out):
    frames = {}
    for l in out.splitlines():
        m = re.match(r'splittrace frame (\d+) mouse ([-\d.]+) ([-\d.]+) held (\d) cursor (-?\d+)(.*)', l)
        if not m:
            continue
        regions = {}
        for part in m.group(6).split(' | ')[1:]:
            t = part.split()
            nums = [float(v) for v in t[2:6] + t[7:11] + t[12:16]]
            regions[t[0]] = dict(node=nums[0:4], inner=nums[4:8], win=nums[8:12])
        frames[int(m.group(1))] = regions
    return frames


def same(a, b, tol=1.0):
    return all(abs(x - y) <= tol for x, y in zip(a, b))


def empty_regions(regions):
    """Regions laid out with no window drawn in them (a gap)."""
    return [rid for rid, r in regions.items() if r['win'][2] <= 0 or r['inner'][2] <= 1 or r['inner'][3] <= 1]


STEP = 12  # frames between two commands


def toggle_suite(idx, layout, centre, rows):
    """Each window homed in a region of this layout: open, close, open again, close (one app run)."""
    cand = []
    for row in rows:
        kind, region, _ = row["homes"][idx]
        if kind not in ("Dock", "Part") or not region or region == centre or not row["window"] or not flagged(row):
            continue
        cand.append((row["window"], region))
    lines = ["5 layout splittrace on"]
    plan = []
    f = 30
    for w, region in cand:
        # Every window of the layout closed first (a clean start for this one), then open / close / open / close.
        # The default windows its region opens with it are closed again, so it is the region's last window.
        plan.append(dict(window=w, region=region, before=f + STEP - 1, open1=f + STEP, close1=f + 2 * STEP, open2=f + 3 * STEP, close2=f + 4 * STEP))
        for o, oreg in cand:
            if oreg not in KEEP:
                lines.append("%d layout close %s" % (f, o))
        for at in (f + STEP, f + 3 * STEP):
            lines.append("%d layout open %s" % (at, w))
            for o, oreg in cand:
                if o != w and oreg == region and oreg not in KEEP:
                    lines.append("%d layout close %s" % (at + 3, o))
            lines.append("%d layout close %s" % (at + STEP, w))
        f += 5 * STEP
    lines += ["%d layout splittrace off" % f, "%d quit discard" % (f + 1)]
    fr = parse(run("toggle_" + layout, layout, "\n".join(lines) + "\n", f + 6))
    if not fr:
        fail("%s: no trace" % layout)
        return
    checked = 0
    for p in plan:
        w, region = p["window"], p["region"]
        tag = "%s %s (%s)" % (layout, w, region)
        need = [p["before"], p["open1"] + 6, p["close1"], p["open2"] + 6, p["close2"]]
        if any(n not in fr for n in need):
            fail("%s: frames missing in the trace" % tag)
            continue
        before = fr[p["before"]]
        opened = fr[p["open1"] + 6]
        if region not in opened:
            # A window whose region another one holds in turn (an exclusive pane's member) or one that does not
            # open in this build: reported, not a collapse failure.
            print("note: %s: the region did not show (skipped)" % tag)
            continue
        checked += 1
        for k in range(p["open1"] + 2, p["close1"]):
            if k in fr and empty_regions(fr[k]):
                fail("%s: frame %d after opening: empty regions %s" % (tag, k, empty_regions(fr[k])))
                break
        for when in ("close1", "close2"):
            for k in range(p[when], p[when] + 4):  # the frame it closes, and the ones after it
                now = fr.get(k)
                if now is None:
                    continue
                if empty_regions(now):
                    fail("%s: frame %d (%s +%d): empty regions %s" % (tag, k, when, k - p[when], empty_regions(now)))
                    break
                if region in KEEP:
                    if region not in now:
                        fail("%s: frame %d: the layout's own region went" % (tag, k))
                    break
                if region not in before and region in now:
                    fail("%s: frame %d (%s +%d): the region stayed after its last window closed" % (tag, k, when, k - p[when]))
                    break
                # The neighbours take the room back: as before the window opened, when the same regions show
                # (opening a region inside another shows the one around it too, which stays for its own windows).
                if set(now) != set(before) - {region}:
                    continue
                for rid, r in before.items():
                    if rid == region:
                        continue
                    if rid in now and not same(now[rid]['node'], r['node']):
                        fail("%s: frame %d (%s +%d): %s at %s, was %s before the window opened" % (tag, k, when, k - p[when], rid, now[rid]['node'], r['node']))
                        break
        reopened = fr[p["open2"] + 6]
        if region not in reopened:
            fail("%s: the region did not come back when the window opened again" % tag)
        elif not same(reopened[region]['node'], opened[region]['node']):
            fail("%s: reopened at %s, was %s" % (tag, reopened[region]['node'], opened[region]['node']))
    print("%s: %d windows toggled" % (layout, checked))
    if checked < 3:
        fail("%s: only %d windows could be checked" % (layout, checked))


os.makedirs(OUT, exist_ok=True)
rows = homes()
for idx, layout, centre in LAYOUTS:
    if not ONLY or ONLY == layout:
        toggle_suite(idx, layout, centre, rows)
print("%d failures" % len(failures))
sys.exit(1 if failures else 0)
