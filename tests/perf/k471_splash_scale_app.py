#!/usr/bin/env python3
# Gridline - K-471: the splash draws at the interface scale. It used to draw before the scale was worked
# out, so on a HiDPI desktop Gridline scales itself (X11, Windows: a 1:1 framebuffer) it showed at half size.
# The real app (hidden settings folder and HOME, SDL's dummy audio driver, no plugin scan) pictures the
# splash at the "Starting audio engine" step (GRIDLINE_SPLASH_SHOT) at --ui-scale 1 and 2 in windows of
# 1440 x 900 and 2880 x 1800 (the same logical size), and measures the bright bands across the middle of
# the frame (logo and name, tagline, bar, status line): each is twice as wide and twice as high at 2
# (the logo within 1 device px, text and bar within 2 px or 2 %). Counts pixels, never times. (The Retina
# case, a framebuffer twice its window at scale 1, is checked in test_j91: uiscale::displayAt.)
#   k471_splash_scale_app.py <gridline-app> <out-folder>
import os
import shutil
import subprocess
import sys

app, out = sys.argv[1:3]
failures = 0
checks = 0


def expect(ok, name):
    global failures, checks
    checks += 1
    print("%s %d - %s" % ("ok" if ok else "not ok", checks, name))
    sys.stdout.flush()
    if not ok:
        failures += 1


def read_ppm(path):
    with open(path, "rb") as f:
        data = f.read()
    parts = data.split(b"\n", 3)
    w, h = (int(x) for x in parts[1].split())
    return w, h, parts[3]


GATE = 40  # brighter than the bar's empty track (0x26): the faint 11 px tagline is ~50-140 at 1x


def bands(path):
    """Bright bands in the middle 60 % of rows: [(top, bottom, left, right)] (device px, exclusive ends)."""
    w, h, px = read_ppm(path)
    rows = []
    for y in range(int(h * 0.2), int(h * 0.8)):
        xs = [x for x in range(w) if max(px[(y * w + x) * 3:(y * w + x) * 3 + 3]) > GATE]
        rows.append((y, min(xs), max(xs) + 1) if xs else (y, None, None))
    out_bands = []
    cur = None
    for y, x0, x1 in rows:
        if x0 is None:
            if cur:
                out_bands.append(tuple(cur))
                cur = None
            continue
        if cur is None:
            cur = [y, y + 1, x0, x1]
        else:
            cur[1] = y + 1
            cur[2] = min(cur[2], x0)
            cur[3] = max(cur[3], x1)
    if cur:
        out_bands.append(tuple(cur))
    return [b for b in out_bands if b[3] - b[2] >= 8]  # (specks of the logo's anti-aliasing do not count)


def logo_peak(path):
    """The brightest value in the logo's rows (40-50 % of the height)."""
    w, h, px = read_ppm(path)
    return max(px[int(h * 0.4) * w * 3:int(h * 0.5) * w * 3])


def shot(scale, size):
    folder = os.path.join(out, "s%s" % scale)
    for d in ("cfg/gridline", "home", "sentinel"):
        os.makedirs(os.path.join(folder, d))
    env = dict(os.environ, HOME=os.path.join(folder, "home"), GRIDLINE_CONFIG_HOME=os.path.join(folder, "cfg"),
               GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(folder, "sentinel"), SDL_AUDIODRIVER="dummy",
               GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_SPLASH_SHOT=os.path.join(folder, "splash.ppm"))
    subprocess.run([app, "--ui-scale", str(scale), "--size", size, "--no-update-check", "--no-ui-sounds",
                    "--screenshot", os.path.join(folder, "main.ppm"), "--frames", "3"],
                   env=env, capture_output=True, text=True, timeout=600)
    p = os.path.join(folder, "splash.ppm")
    peaks.append(logo_peak(p) if os.path.isfile(p) else None)
    return bands(p) if os.path.isfile(p) else None


peaks = []


if os.path.isdir(out):
    shutil.rmtree(out)
os.makedirs(out)
one, two = shot(1, "1440x900"), shot(2, "2880x1800")
expect(one is not None and two is not None, "the splash was pictured at both scales")
if one is None or two is None:
    print("1..%d" % checks)
    sys.exit(1)
print("# 1x bands (top, bottom, left, right): %s" % (one,))
print("# 2x bands: %s" % (two,))
# The logo fades in over time; the picture is drawn fully faded in, so the bands do not depend on how
# fast this machine reached the step (they used to: a brighter logo has wider anti-aliased edges).
expect(peaks[0] is not None and peaks[0] == peaks[1], "the logo is equally bright at both scales (%s and %s)" % tuple(peaks))
expect(len(one) == 4 and len(one) == len(two), "the same bands at both scales (%d and %d)" % (len(one), len(two)))
names = ["logo and name", "tagline", "bar", "status line"]
for i, (a, b) in enumerate(zip(one, two)):
    name = names[i] if i < len(names) else "band %d" % (i + 1)
    wa, wb = a[3] - a[2], b[3] - b[2]
    ha, hb = a[1] - a[0], b[1] - b[0]
    # The logo is drawn as vectors: within 1 px. Small text is hinted and the bar's rounded ends are
    # anti-aliased, so those get 2 px or 2 % (the tagline is 92 px at 1x and 187 at 2x).
    tol = 1 if i == 0 else max(2, 0.02 * wb)
    expect(abs(wb - 2 * wa) <= tol, "%s: twice as wide at 2 (%d px at 1x, %d at 2x)" % (name, wa, wb))
    expect(abs(hb - 2 * ha) <= (1 if i == 0 else 2), "%s: twice as high at 2 (%d px at 1x, %d at 2x)" % (name, ha, hb))
print("1..%d" % checks)
sys.exit(1 if failures else 0)
