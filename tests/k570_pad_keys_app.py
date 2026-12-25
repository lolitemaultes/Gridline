#!/usr/bin/env python3
# K-570: Settings > Shortcuts > Controller names every command in full: a long name goes on below, none is cut by its
# column's edge. The list's top shows the palette by its name alone; its end, in a narrow window, has a name wider than
# its column.  k570_pad_keys_app.py <gridline-app> <out dir>
import os
import shutil
import subprocess
import sys

APP, OUT = sys.argv[1:3]
LONG = "Moves the lit tile on the command pad"
shutil.rmtree(OUT, ignore_errors=True)
bad = []


# The texts of the list's column "Alone", top to bottom: [(text, x, width, cut)], and where the next column starts.
def column(name, size, wheel):
    out = os.path.join(OUT, name)
    os.makedirs(os.path.join(out, "cfg", "gridline"))
    os.makedirs(os.path.join(out, "home"))
    with open(os.path.join(out, "cfg", "gridline", "settings.json"), "w") as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "input.gamepad": "on"}}\n')
    with open(os.path.join(out, "in.txt"), "w") as f:
        f.write('30 atitem "Controller"\n34 sdldown 0\n36 sdlup 0\n' + wheel + "64 move 5 5\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_QUIET_WINDOWS="1", GRIDLINE_LANG="en",
               HOME=os.path.join(out, "home"), GRIDLINE_CONFIG_HOME=os.path.join(out, "cfg"), GRIDLINE_CACHE_DIR=os.path.join(out, "cache"))
    tsv = os.path.join(out, "a.tsv")
    r = subprocess.run([APP, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", size, "--show", "settings:8", "--dev-input",
                        os.path.join(out, "in.txt"), "--frames", "100", "--align-audit", tsv, "--screenshot", os.path.join(out, "shot.ppm")],
                       env=env, capture_output=True, text=True, timeout=300)
    rows = []
    if os.path.exists(tsv + ".texts.tsv"):
        with open(tsv + ".texts.tsv", encoding="utf-8") as f:
            rows = [q for q in (ln.split("\t") for ln in f.read().splitlines()[1:]) if len(q) >= 9 and q[0].startswith("Settings")]
    texts = [q[8].replace(" ", "") for q in rows]
    top = next((float(q[2]) for t, q in zip(texts, rows) if t == "Alone"), 0.0)
    heads = {t: float(q[1]) for t, q in zip(texts, rows) if t in ("Alone", "WithL1held")}
    if r.returncode or len(heads) != 2:
        bad.append(f"{name}: the controller's list did not show (rc {r.returncode}, {heads})")
        return []
    here = [(t, float(q[1]), float(q[3]), q[6]) for t, q in zip(texts, rows)
            if float(q[2]) > top and heads["Alone"] - 1 <= float(q[1]) < heads["WithL1held"] - 1]
    bad.extend(f'{name}: "{t}" runs past its column' for t, x, w, cut in here if cut != "0" or x + w > heads["WithL1held"])
    return [t for t, _, _, _ in here]


top = column("top", "1440x1200", "")
if not any(t.startswith("Play/stop") for t in top):
    bad.append("top: the list does not start with Play/stop")
if "Commandpalette" not in top:
    bad.append("top: the palette is not listed by its name in full")
end = column("end", "800x1200", "44 move 200 640\n" + "".join(f"{46 + 2 * i} wheel -5\n" for i in range(6)))
want = LONG.replace(" ", "")
if want in end:
    bad.append("end: the long name fits on one line, so this run does not test that it goes on below")
if want not in "".join(end):
    bad.append(f"end: the long name is not shown in full ({end[-3:]})")
for b in bad:
    print("FAIL:", b)
print("k570_pad_keys_app:", "all passed" if not bad else f"{len(bad)} failed")
sys.exit(1 if bad else 0)
