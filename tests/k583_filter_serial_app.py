#!/usr/bin/env python3
"""Gridline - K-583: "Serial: Filter 1 -> Filter 2" in a Plasma filter's menu shows and changes where Filter 1 goes.
It read Filter 1's Balance, which changes nothing: with the filters in series and any Balance at the Filter 1 end (its
default) it was not ticked, and choosing it left them in series.
  python3 k583_filter_serial_app.py <gridline-app> <out dir>"""
import json, os, shutil, subprocess, sys

APP, OUT = sys.argv[1], os.path.abspath(sys.argv[2])
HERE = os.path.dirname(os.path.abspath(__file__))
fails = 0


def ok(cond, what):
    global fails
    fails += not cond
    print(("ok - " if cond else "FAIL - ") + what, flush=True)


INDEX = {}
with open(os.path.join(HERE, "param_audit_baseline.tsv"), encoding="utf-8") as f:
    for line in f:
        c = line.rstrip("\n").split("\t")
        if c[0] == "gl.plasma":
            INDEX[c[2]] = int(c[1])
DEST, BAL = INDEX["Filter 1 Output"], INDEX["Filter 1 Balance"]
FILTERS, MAIN = 0, 1


def run(tag, script, song=None):
    out = os.path.join(OUT, tag)
    shutil.rmtree(out, ignore_errors=True)
    for d in ("cfg/gridline", "home", "none"):
        os.makedirs(os.path.join(out, d))
    with open(os.path.join(out, "cfg/gridline/settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": "studio"}}, f)
    saved = os.path.join(out, "saved.gridline")
    with open(os.path.join(out, "in.txt"), "w") as f:
        f.write(script.replace("SAVED", saved))
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_LANG="en",
               HOME=os.path.join(out, "home"), GRIDLINE_CONFIG_HOME=os.path.join(out, "cfg"), GRIDLINE_CACHE_DIR=os.path.join(out, "cache"),
               GL_PLASMA_SERUM_ROOTS=os.path.join(out, "none"))
    src = ["--plugin", "gl.plasma"]
    if song:
        path = os.path.join(out, "song.gridline")
        with open(path, "w", encoding="utf-8") as f:
            json.dump(song, f)
        src = [path, "--chan", str(chan(song))]
    r = subprocess.run([APP, *src, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1600x1100", "--frames", "120", "--screenshot", os.path.join(out, "s.ppm"), "--align-audit",
                        os.path.join(out, "a.tsv"), "--dev-input", os.path.join(out, "in.txt")], env=env, capture_output=True, text=True, timeout=300)
    with open(os.path.join(out, "log.txt"), "w") as f:
        f.write(r.stdout + r.stderr)
    ok(r.returncode == 0, f"{tag}: the app ran (rc {r.returncode})")
    rows = []
    if os.path.exists(os.path.join(out, "a.tsv.texts.tsv")):
        with open(os.path.join(out, "a.tsv.texts.tsv"), encoding="utf-8") as f:
            rows = [l.rstrip("\n").split("\t") for l in f]
    song = None
    if os.path.exists(saved):
        with open(saved, encoding="utf-8") as f:
            song = json.load(f)
    return song, rows


def plasma(song):
    return next(c["plugin"] for c in song["channels"] if c.get("plugin", {}).get("type") == "gl.plasma")


def chan(song):
    return next(i for i, c in enumerate(song["channels"]) if c.get("plugin", {}).get("type") == "gl.plasma")


def find(rows, text):
    return next((r for r in rows if r[-1].replace(" ", "").startswith(text)), None)


_, rows = run("start", "")
title = [r for r in rows if r[-1].replace(" ", "") == "Filter2" and "Popup" not in r[0]]
ok(bool(title), "the editor shows Filter 2's card")
base = row = None
if title:
    t = max(title, key=lambda r: float(r[2]))
    dots = f"{float(t[1]) + 364:.0f} {float(t[2]) + 7:.0f}"  # its "..." button, right in the card's title row
    menu = f"30 sdlmove {dots}\n33 sdldown 0\n36 sdlup 0\n"
    base, rows = run("menu", menu + '60 save "SAVED"\n')
    row = find(rows, "Serial:Filter1")
ok(bool(base and row), "Filter 2's menu shows the Serial row, and the project was saved")
if base and row:
    x, y = float(row[1]) + 20, float(row[2]) + float(row[4]) / 2
    click = menu + f'50 sdlmove {x:.0f} {y:.0f}\n54 sdldown 0\n57 sdlup 0\n75 save "SAVED"\n'
    for dest, balance, want in ((FILTERS, -1, MAIN), (FILTERS, 0, MAIN), (FILTERS, 1, MAIN), (MAIN, -1, FILTERS), (MAIN, 1, FILTERS)):
        song = json.loads(json.dumps(base))
        plasma(song)["params"][DEST], plasma(song)["params"][BAL] = dest, balance
        got, _ = run(f"d{dest}b{balance}", click, song)
        p = plasma(got)["params"] if got else []
        names = {FILTERS: "in series", MAIN: "side by side"}
        ok(bool(p) and p[DEST] == want, f"{names[dest]}, Balance {balance}: choosing Serial makes them {names[want]} (Filter 1 Output {p[DEST] if p else None})")
        ok(bool(p) and p[BAL] == balance, f"{names[dest]}, Balance {balance}: the unused Balance stays as saved")
print(f"{fails} failed")
sys.exit(1 if fails else 0)
