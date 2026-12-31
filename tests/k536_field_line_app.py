#!/usr/bin/env python3
"""Gridline - K-536 / K-633: a field's name and its value stand on one line.

Every value bar, drop-down field and shown-only value drawn by the shared Dusk helpers notes the baseline of its name and of
its value as drawn (togglelog "base" lines). Each was centred by the capitals of its own face, so the sans name and the mono
value were up to 1 px apart. For each editor at 100, 125, 150 and 200 %:
  - a name and the value of the same field are at most half a pixel apart;
  - the fields, choices, Off | On pairs and buttons of one row (same top and bottom) are at most half a pixel apart.
  python3 k536_field_line_app.py <gridline-app> <out dir> [type ...]
"""
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

TYPES = ["gl.delay", "gl.bankeq", "gl.freefilter", "gl.stepbass", "gl.twinstring", "gl.membranepad", "gl.grainscan", "gl.imagesynth",
         "gl.spectramorph", "gl.pocketrack", "gl.turntable", "gl.splitter", "gl.vocoder", "gl.cvin", "gl.cvctl", "gl.keyctl", "gl.envctl",
         "gl.scope", "gl.meter", "gl.minipress", "gl.minibands", "gl.patchplayer", "gl.notesarp", "gl.lowlift", "gl.freqshift", "gl.transient",
         "gl.pluck", "gl.analyzer", "gl.multiband", "gl.eq", "gl.notesq", "gl.arp", "gl.limiter"]
OWNERS = ("lg::valueBar", "lg::combo", "dusk::valueBar", "dusk::comboField", "dusk::plainReadout", "lg::routeField")
WORDS = ("lg::face",)  # the words of a choice, a pair or a button: on the line of the fields in their row


def run(app, out, ty, scale):
    d = os.path.join(out, f"{ty}_{int(scale * 100)}")
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, "home"))
    keys = os.path.join(d, "keys.txt")
    with open(keys, "w") as f:
        f.write("30 togglelog shot\n34 quit discard\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_PLUGIN_WINDOW_SIZE="1", GRIDLINE_CONFIG_HOME=d,
               HOME=os.path.join(d, "home"))
    r = subprocess.run([app, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--frames", "60", "--size", "1440x900",
                        "--scale", str(scale), "--plugin", ty, "--dev-input", keys], env=env, capture_output=True, text=True, timeout=300)
    with open(os.path.join(d, "run.out"), "w") as f:
        f.write(r.stdout + r.stderr)
    return ty, scale, r.stdout


def main():
    app, out = sys.argv[1], sys.argv[2]
    types = sys.argv[3:] or TYPES
    jobs = [(t, s) for t in types for s in (1, 1.25, 1.5, 2)]
    with ThreadPoolExecutor(max_workers=3) as ex:
        runs = list(ex.map(lambda j: run(app, out, *j), jobs))
    bad = names = 0
    for ty, scale, log in runs:
        rows, last = {}, None
        worst, pairs = 0.0, 0
        if "togglelog shot:" not in log:
            print(f"FAIL - {ty} {scale * 100:.0f} %: no report")
            bad += 1
            continue
        for who, y0, y1, base in re.findall(r"^\s+base (\S+) ([\d.-]+) ([\d.-]+) ([\d.-]+)$", log, re.M):
            owner, part = (who[:-5], "name") if who.endswith(".name") else (who, "value")
            if owner in WORDS:
                rows.setdefault((y0, y1), []).append(float(base))
            if owner not in OWNERS:
                continue
            key, b = (y0, y1), float(base)
            if last and last[0] == (owner, key) and last[1] != part:  # the two texts of one field are noted one after the other
                pairs += 1
                worst = max(worst, abs(last[2] - b))
                last = None
            else:
                last = ((owner, key), part, b)
            if part == "value":
                rows.setdefault(key, []).append(b)
        spread = max([max(v) - min(v) for v in rows.values()] or [0.0])
        ok = worst <= 0.55 and spread <= 0.55
        names += pairs
        bad += not ok
        print(("ok - " if ok else "FAIL - ") + f"{ty} {scale * 100:.0f} %: {pairs} named fields, name and value {worst:.1f} px apart, a row {spread:.1f} px")
    if names < 100:
        print(f"FAIL - only {names} named fields seen")
        bad += 1
    print(f"k536 field line: {names} named fields,", "all passed" if not bad else f"{bad} failed")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
