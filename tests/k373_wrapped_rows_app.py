#!/usr/bin/env python3
# Gridline - K-373: a text kept to a number of rows (progui::WrappedRows) is whole down to its letters' tails, in the real
# app (hidden, isolated config and HOME, SDL's dummy audio). It was cut at the last row's end, through the y, p and g.
#   whole: the drive warning in "Opening project" fills both its rows; at 100%, 150% and 200% the tails of its last row
#          reach as far below it as the first row's reach below that one.
#   kept:  a longer text (a translation made up here) still stops after its last row: nothing is drawn past its tails.
#   python3 k373_wrapped_rows_app.py <gridline-app> <out dir> <gridline/assets>
import os
import shutil
import subprocess
import sys

APP, OUT, ASSETS = sys.argv[1:4]
failures = []


def ok(cond, msg):
    print(("ok - " if cond else "FAIL: ") + msg, flush=True)
    if not cond:
        failures.append(msg)


WARNING = "The drive is not answering. It may be offline or still downloading. Cancel goes back to your project."


# Gridline's assets with a German catalogue that holds only this warning, five times over.
def long_assets():
    out = os.path.join(OUT, "assets")
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(os.path.join(out, "i18n"))
    for name in os.listdir(ASSETS):
        if name != "i18n":
            os.symlink(os.path.join(ASSETS, name), os.path.join(out, name))
    with open(os.path.join(out, "i18n", "de.po"), "w", encoding="utf-8") as f:
        f.write('msgid ""\nmsgstr ""\n"Content-Type: text/plain; charset=UTF-8\\n"\n"Language: de\\n"\n"Language-Name: Deutsch\\n"\n\n')
        f.write(f'msgid "{WARNING}"\nmsgstr "{" ".join(["Laufwerk antwortet nicht, project copying goes on."] * 5)}"\n')
    return out


def shot(tag, scale, lang="en", assets=None):
    out = os.path.join(OUT, tag)
    shutil.rmtree(out, ignore_errors=True)
    cfg = os.path.join(out, "cfg")
    os.makedirs(os.path.join(cfg, "gridline"))
    os.makedirs(os.path.join(out, "home"))
    with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
        f.write('{"format": "gridline-settings", "values": {"theme.mode": "dark", "ui.layoutChosen": true}}\n')
    with open(os.path.join(out, "in.txt"), "w") as f:
        f.write('8 progsize show projectload 0.5 1 "Song"\n')
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_QUIET_WINDOWS="1",
               GRIDLINE_LANG=lang, HOME=os.path.join(out, "home"), GRIDLINE_CONFIG_HOME=cfg, GRIDLINE_CACHE_DIR=os.path.join(out, "cache"))
    if assets:
        env["GRIDLINE_ASSETS"] = assets
    path = os.path.join(out, "shot.ppm")
    r = subprocess.run([APP, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", f"{int(1200 * scale)}x{int(800 * scale)}", "--ui-scale", str(scale),
                        "--frames", "40", "--dev-input", os.path.join(out, "in.txt"), "--screenshot", path, "--align-audit", os.path.join(out, "a.tsv")],
                       env=env, capture_output=True, text=True, timeout=300)
    ok(r.returncode == 0, f"{tag}: the app ran (rc {r.returncode})")
    data = open(path, "rb").read()
    head = data.split(None, 4)
    w, h = int(head[1]), int(head[2])
    rows = [ln.split("\t") for ln in open(os.path.join(out, "a.tsv.texts.tsv"), encoding="utf-8").read().splitlines()[1:]]
    return (w, h, data[-w * h * 3:]), rows


# How many pixel rows below y (in pixels) hold ink, up to `most`, between x0 and x1.
def ink(img, x0, x1, y, most):
    w, _, px = img
    deep = 0
    for k in range(most):
        row = px[((y + k) * w + x0) * 3:((y + k) * w + x1) * 3]
        bg = px[((y + k) * w + x0) * 3:((y + k) * w + x0) * 3 + 3]
        if max(abs(row[i] - bg[i % 3]) for i in range(len(row))) > 24:
            deep = k + 1
    return deep


# How far the ink of the warning's first and second row reaches below each row's 14 px, in pixels. (The first row's tails
# are read right of the short second row.)
def depths(tag, scale, lang="en", assets=None):
    img, rows = shot(tag, scale, lang, assets)
    at = [c for c in rows if len(c) >= 9 and c[0] == "##projectload" and float(c[3]) > 400]
    ok(at, f"{tag}: the drive warning shows")
    if not at:
        return 0, 0, 0
    x, y, w = (float(v) for v in at[0][1:4])
    px = [int(round(v * scale)) for v in (x - 3, x + 0.45 * w, x + w, y + 14, y + 28)]
    return ink(img, px[1], px[2], px[3], int(6 * scale)), ink(img, px[0], px[1], px[4], int(6 * scale)), ink(img, px[0], px[2], px[4], int(12 * scale))


os.makedirs(OUT, exist_ok=True)
for s in (1, 1.5, 2):
    first, last, _ = depths(f"at_{s}", s)
    ok(first >= 1 and last == first, f"{int(s * 100)}%: the last row's tails are as whole as the first row's ({last} of {first} pixel rows)")
for s in (1, 1.5, 2):
    _, _, below = depths(f"long_{s}", s, "de", long_assets())
    ok(1 <= below <= 2 * s, f"{int(s * 100)}%: a longer text stops after its last row, tails included ({below} pixel rows of ink below it)")
print("k373_wrapped_rows_app: " + ("all passed" if not failures else f"{len(failures)} failed"))
sys.exit(1 if failures else 0)
