#!/usr/bin/env python3
# Gridline - K-634: the Channel rack's pan knob carries a symbol and no name, so the text at the pointer says what it is
# while it is turned: "Pan: ..." (in the app's language). The volume knob beside it, which has no symbol, shows its value.
#   python3 k634_pan_words_app.py <gridline-app> <song> <out dir>
import json
import os
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
failures = []


def ok(cond, msg):
    print(("ok - " if cond else "not ok - ") + msg, flush=True)
    if not cond:
        failures.append(msg)


def run(tag, lang, script):
    d = os.path.join(OUT, tag)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, "cfg", "gridline"))
    with open(os.path.join(d, "cfg", "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.stage.welcomed": True}}, f)
    shutil.copy(SONG, os.path.join(d, "song.gridline.json"))
    with open(os.path.join(d, "keys.txt"), "w") as f:
        f.write(script)
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_REDUCED_MOTION="1",
               GRIDLINE_CONFIG_HOME=os.path.join(d, "cfg"), HOME=os.path.join(d, "cfg"))
    tree = os.path.join(d, "tree.tsv")
    r = subprocess.run([APP, os.path.join(d, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "1440x900",
                        "--lang", lang, "--layout", "studio", "--frames", "40", "--dev-input", os.path.join(d, "keys.txt"), "--a11y-dump", tree, "--screenshot", os.path.join(d, "frame.ppm")],
                       env=env, capture_output=True, text=True, timeout=240)
    ok(r.returncode == 0 and os.path.exists(tree), "%s: the app ran (%d)" % (tag, r.returncode))
    tips = [ln.split(": ", 1)[1] for ln in r.stdout.splitlines() if ln.startswith("tooltip frame")]
    nodes = {}
    if os.path.exists(tree):
        with open(tree, encoding="utf-8") as f:
            for line in f:
                c = line.rstrip("\n").split("\t")
                if not line.startswith("#") and len(c) >= 8:
                    nodes[c[1]] = [float(v) for v in c[-1].split(",")]
    return tips, nodes


_, nodes = run("find", "en", "")
rows = sorted((r[1], i[:-4]) for i, r in nodes.items() if i.startswith("channelRack/row") and i.endswith("/pan"))
ok(bool(rows), "the Channel rack shows its rows (%d)" % len(rows))
if rows:
    for lang, name in (("en", "Pan"), ("ja", "パン")):
        for knob in ("pan", "volume"):
            x0, y0, x1, y1 = nodes[rows[0][1] + "/" + knob]
            x, y = (x0 + x1) / 2, (y0 + y1) / 2
            tips, _ = run("%s_%s" % (lang, knob), lang, "10 move %.1f %.1f\n12 down 0\n16 move %.1f %.1f\n20 tooltip\n24 up 0\n" % (x, y, x, y - 20))
            tip = tips[0] if tips else ""
            if knob == "pan":
                ok(tip.startswith(name + ": ") and len(tip) > len(name) + 2, "%s: turning pan shows its name and value (%r)" % (lang, tip))
            else:
                ok(bool(tip) and ": " not in tip, "%s: turning volume shows its value (%r)" % (lang, tip))

if failures:
    print("FAILED: %d" % len(failures))
    sys.exit(1)
print("all passed")
