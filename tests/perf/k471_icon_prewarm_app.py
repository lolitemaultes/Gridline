#!/usr/bin/env python3
# Gridline - K-471 P6: interface icons rasterised ahead on worker threads during the splash.
# The first frame used to rasterise every icon it shows on the interface thread (~180 SVG rasters, about
# 290 ms of the start). A start now records the rasterisations its first frames made (icon-prewarm.txt in
# the settings folder) and the next start hands that list to worker threads while the splash runs.
# The real app (hidden settings folder and HOME, SDL's dummy audio driver, no plugin scan), counting only:
#   1. a first start (no list) rasterises its icons itself and writes the list;
#   2. a second start with the same settings: its interface thread rasterises (almost) none of them, the
#      workers did (GRIDLINE_ICON_PREWARM_WAIT makes the interface wait for a listed job the workers have
#      not finished, so the count does not depend on this machine's speed; normal starts never wait);
#   3. GRIDLINE_NO_ICON_PREWARM: the interface thread rasterises them all, as before;
#   4. a garbage list (random bytes, a truncated list, another build's list) is ignored, the start is
#      normal, and the list is written again;
#   5. the icon atlas is the same, byte for byte, with and without the pre-raster (dev-input atlashash at
#      frame 30), Dark and Light, at --ui-scale 1 and 2.
#   k471_icon_prewarm_app.py <gridline-app> <out-folder>
import json
import os
import random
import re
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


cfg = os.path.join(out, "cfg")
home = os.path.join(out, "home")
runs = 0


def start(env_extra=None):
    """One start (3 frames) in the shared settings folder: (return code, startup notes)."""
    global runs
    runs += 1
    rep = os.path.join(out, "startup_%d.json" % runs)
    env = dict(os.environ, HOME=home, GRIDLINE_CONFIG_HOME=cfg, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1",
               GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(out, "sentinel"))
    for k in ("GRIDLINE_ICON_PREWARM_WAIT", "GRIDLINE_NO_ICON_PREWARM"):
        env.pop(k, None)
    env.update(env_extra or {})
    p = subprocess.run([app, "--hidden", "--no-ui-sounds", "--no-update-check", "--frames", "3", "--startup-report", rep],
                       env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=600)
    with open(os.path.join(out, "run_%d.log" % runs), "wb") as f:
        f.write(p.stdout)
    notes = {}
    if os.path.isfile(rep):
        with open(rep) as f:
            notes = json.load(f).get("notes", {})
    return p.returncode, notes


def list_file():
    for root, _, files in os.walk(cfg):
        if "icon-prewarm.txt" in files:
            return os.path.join(root, "icon-prewarm.txt")
    return None


if os.path.isdir(out):
    shutil.rmtree(out)
for d in (cfg, home, os.path.join(out, "sentinel")):
    os.makedirs(d)

rc, first = start()
n0 = first.get("icon_ui_rasters")
expect(rc == 0 and n0 is not None and n0 >= 50, "a first start rasterises its icons itself (%s)" % n0)
path = list_file()
expect(path is not None, "the first start writes the list of the icons its first frames rasterised")

# (a first start in a new settings folder shows a little more than later ones: later starts compare with a
# later start that rasterises everything itself)
rc, plain = start({"GRIDLINE_ICON_PREWARM_WAIT": "1", "GRIDLINE_NO_ICON_PREWARM": "1"})
nw = plain.get("icon_ui_rasters") or 0
expect(rc == 0 and nw >= 50 and plain.get("icon_prewarm_jobs") == 0,
       "GRIDLINE_NO_ICON_PREWARM: the interface rasterises every icon itself (%s), no jobs" % plain.get("icon_ui_rasters"))

rc, second = start({"GRIDLINE_ICON_PREWARM_WAIT": "1"})
n1 = second.get("icon_ui_rasters")
expect(rc == 0 and n1 is not None and n1 <= 2,
       "a later start: the interface thread rasterises at most 2 icons, the workers the rest (%s of %d)" % (n1, nw))
expect(second.get("icon_prewarm_taken", 0) >= nw - 2, "the later start takes the workers' rasters (%s)" % second.get("icon_prewarm_taken"))

good = open(path, "rb").read() if path else b""
rnd = random.Random(471)
garbage = {
    "random bytes": bytes(rnd.randrange(256) for _ in range(4096)),
    "a truncated list": good[:len(good) // 2] + b"12 x",
    "another build's list": good.replace(b"\nbuild ", b"\nbuild other-", 1),
    "keys out of range": good + b"99999 24 1.5\n",
    "an empty file": b"",
}
for name, data in garbage.items():
    if path:
        with open(path, "wb") as f:
            f.write(data)
    rc, g = start({"GRIDLINE_ICON_PREWARM_WAIT": "1"})
    expect(rc == 0 and g.get("icon_ui_rasters") == nw and g.get("icon_prewarm_jobs") == 0,
           "%s: ignored, the interface rasterises every icon itself (%s rasters, %s jobs)" % (name, g.get("icon_ui_rasters"), g.get("icon_prewarm_jobs")))
    again = open(path, "rb").read() if path and os.path.isfile(path) else b""
    expect(again.startswith(b"gridline-icon-prewarm 1\n"), "%s: the list is written again" % name)



def hashed(folder, extra_args, env_extra):
    """A 40-frame start in `folder` that hashes the icon atlas at frame 30: (hash, entries, ui rasters, taken)."""
    inp = os.path.join(folder, "input.txt")
    with open(inp, "w") as f:
        f.write("30 atlashash\n31 quit discard\n")
    env = dict(os.environ, HOME=os.path.join(folder, "home"), GRIDLINE_CONFIG_HOME=os.path.join(folder, "cfg"),
               SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(folder, "sentinel"))
    for k in ("GRIDLINE_ICON_PREWARM_WAIT", "GRIDLINE_NO_ICON_PREWARM"):
        env.pop(k, None)
    env.update(env_extra)
    p = subprocess.run([app, "--hidden", "--no-ui-sounds", "--no-update-check", "--dev-input", inp, "--frames", "40"] + extra_args,
                       env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=600)
    text = p.stdout.decode("utf-8", "replace")
    m = re.search(r"atlashash ([0-9a-f]+) pages (\d+) entries (\d+) ui_rasters (\d+) taken (\d+)", text)
    return (m.group(1), int(m.group(3)), int(m.group(4)), int(m.group(5))) if m else None


for theme in ("dark", "light"):
    for scale, size in ((1, "1440x900"), (2, "2880x1800")):
        folder = os.path.join(out, "atlas_%s_%dx" % (theme, scale))
        for d in ("cfg", "home", "sentinel"):
            os.makedirs(os.path.join(folder, d))
        args = ["--ui-scale", str(scale), "--size", size] + (["--light"] if theme == "light" else [])
        label = "%s %dx" % (theme.capitalize(), scale)
        hashed(folder, args, {})  # records the list
        on = hashed(folder, args, {"GRIDLINE_ICON_PREWARM_WAIT": "1"})
        off = hashed(folder, args, {"GRIDLINE_NO_ICON_PREWARM": "1"})
        print("# %s: with the pre-raster %s, without %s" % (label, on, off))
        expect(on is not None and off is not None and on[0] == off[0] and on[1] == off[1],
               "%s: the icon atlas is the same byte for byte with and without the pre-raster" % label)
        expect(on is not None and off is not None and on[2] <= 2 and on[3] > 0 and off[2] >= 50,
               "%s: with it the workers made the rasters (interface %s, taken %s; without: interface %s)"
               % (label, on and on[2], on and on[3], off and off[2]))

print("1..%d" % checks)
sys.exit(1 if failures else 0)
