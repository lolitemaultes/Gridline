#!/usr/bin/env python3
# Gridline - K-532: faults the Clips and Smooth audit found, checked in the real app (hidden, isolated config folder
# and HOME, SDL's dummy audio driver, no plugin scan, a fixed frame time), driven by the dev input script, in Studio.
# (K-534: the Smooth faults (a) dup, (b) regiondel and (c) ghosts left with the layout.)
#   damaged    (f) a settings.json that is not valid JSON: Gridline starts with the defaults, keeps the file as
#              settings.json.damaged-<timestamp> byte for byte, and says so once (a calm card: the file was kept,
#              and where). It used to overwrite the file with the defaults at quit, and said nothing.
#   python3 k532_audit_bugs_app.py <gridline-app> <test song> <out dir> [check...]
import glob
import json
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
ONLY = set(sys.argv[4:])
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


def run(tag, lines, layout="studio", frames=120, extra=(), song_edit=None, settings_text=None, theme="dark", clear_toasts=True):
    """Runs the app in a fresh config; returns (stdout, dir)."""
    d = os.path.join(OUT, tag)
    cfg = os.path.join(d, "cfg")
    os.makedirs(os.path.join(cfg, "gridline"))
    os.makedirs(os.path.join(cfg, "home"))
    with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
        if settings_text is not None:
            f.write(settings_text)
        else:
            v = {"ui.layoutChosen": True, "ui.layout": layout, "keys.profile": layout, "ui.menuStyle": layout}
            json.dump({"format": "gridline-settings", "values": v}, f)
    song = os.path.join(d, "song.gridline.json")
    with open(SONG) as f:
        j = json.load(f)
    if song_edit:
        song_edit(j)
    with open(song, "w") as f:
        json.dump(j, f)
    script = os.path.join(d, "input.txt")
    with open(script, "w") as f:
        f.write("\n".join((["5 toasts clear"] if clear_toasts else []) + [l.replace("$D", d) for l in lines]) + "\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=cfg,
               HOME=os.path.join(cfg, "home"), GRIDLINE_DEV_KEY_TEXT="1")
    args = [APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x900",
            "--dev-input", script, "--frames", str(frames)] + (["--light"] if theme == "light" else []) + list(extra)
    r = subprocess.run(args, env=env, capture_output=True, text=True, timeout=300, stdin=subprocess.DEVNULL)
    with open(os.path.join(d, "run.log"), "w") as f:
        f.write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    ok(r.returncode == 0, "%s: gridline-app ran (%d)" % (tag, r.returncode))
    return r.stdout, d


def want(name):
    return not ONLY or name in ONLY


# ---------------------------------------------------------------- (f) a damaged settings file
if want("damaged"):
    bad = '{"format": "gridline-settings", "version": 1, "values": {"ui.layoutChosen": true, "ui.scale": 1.25, "general.language": "de"'
    out, d = run("damaged", ["30 toastlist", "50 quit"], settings_text=bad, layout="studio", frames=80, clear_toasts=False)
    cfgdir = os.path.join(d, "cfg", "gridline")
    copies = glob.glob(os.path.join(cfgdir, "settings.json.damaged-*"))
    ok(len(copies) == 1, "damaged: the damaged file is kept as settings.json.damaged-<timestamp> (%s)" % [os.path.basename(c) for c in copies])
    if copies:
        with open(copies[0]) as f:
            ok(f.read() == bad, "damaged: the kept copy is the damaged file, byte for byte")
        ok(re.search(r"settings\.json\.damaged-\d{8}-\d{6}$", copies[0]) is not None, "damaged: the copy's name ends in a timestamp")
    m = re.search(r"toastlist frame 30: (\d+)\n((?:  toast .*\n)*)", out)
    cards = m.group(2) if m else ""
    ok("damaged-" in cards and "kept" in cards, "damaged: a card says the file was kept, and where (%s)" % cards.strip())
    ok(len(re.findall(r"settings\.json\.damaged-", cards)) == 1, "damaged: one card")
    card = next((l for l in cards.splitlines() if "damaged-" in l), "")
    ok("{warning}" in card, "damaged: the card has the warning lamp (%s)" % card.strip())
    ok("{no-close}" in card and "[OK]" in card, "damaged: OK is the card's one way to close, no x (%s)" % card.strip())
    # A second start (the damaged copy is there, settings.json is good again): no card.
    with open(os.path.join(cfgdir, "settings.json")) as f:
        txt = f.read()
    try:
        json.loads(txt)
        good = True
    except ValueError:
        good = False
    ok(good, "damaged: after the card, quitting saved good settings again")

print("%d passed, %d failed" % (passed, len(failures)))
for f in failures:
    print("FAIL: " + f)
sys.exit(1 if failures else 0)
