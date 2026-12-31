#!/usr/bin/env python3
# Gridline - K-560: the Score in the Gridline plugin's own window (X11, a real window, a real key press).
#   opens     the plugin draws the Score with the music font its bundle carries
#   fallback  without the font file, and with a cut or an empty one, the plugin runs on and draws its own signs
#   suites    the Suite plugins, which have no Score, do not carry the font
#   python3 k560_plugin_app.py <test_k560_plugin> <folder with the bundles> <song> <out dir>
import json, os, shutil, subprocess, sys

PROBE, PLUGINS, SONG, OUT = sys.argv[1:5]
FONT = "Bravura.otf"
fails = 0


def check(ok, what, more=""):
    global fails
    print(("ok - " if ok else "FAIL: ") + what + ("" if ok else "\n   " + str(more)), flush=True)
    fails += 0 if ok else 1


def picture(path):
    data = open(path, "rb").read()
    head, size, _, px = data.split(b"\n", 3)
    return tuple(map(int, size.split())), px


def differ(a, b):
    return sum(a[1][i:i + 3] != b[1][i:i + 3] for i in range(0, len(a[1]), 3))


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
d = json.load(open(SONG))
s = d.get("song", d)
channel = s["channels"][0]["id"]
s["patterns"][0]["steps"] = {}
s["patterns"][0]["notes"] = {str(channel): [dict(start=96 * i, length=96, pitch=60 + k, velocity=0.8) for i, k in enumerate((0, 4, 7, 11))]}
song = os.path.join(OUT, "song.gridline.json")
json.dump(s, open(song, "w"))


def run(tag, bundle, font, score="1"):
    """font: None (the bundle's own files), or a function that changes a copy of the assets."""
    out = os.path.join(OUT, tag)
    os.makedirs(os.path.join(out, "gridline"))
    json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": "studio", "keys.profile": "studio",
                                                          "keys.bindings": json.dumps({"view.score": ["Ctrl+Shift+F8"]})}},
              open(os.path.join(out, "gridline", "settings.json"), "w"))
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=out, HOME=out, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_NO_UPDATE_CHECK="1",
               GRIDLINE_QUIET_WINDOWS="1", CI="1", GRIDLINE_DEV_SCORE=score)
    env.pop("GRIDLINE_ASSETS", None)
    if font:
        own = os.path.join(out, "assets")
        os.makedirs(own)
        for n in os.listdir(os.path.join(PLUGINS, "Gridline-assets")):  # links but for the fonts
            if n != "fonts":
                os.symlink(os.path.join(PLUGINS, "Gridline-assets", n), os.path.join(own, n))
        shutil.copytree(os.path.join(PLUGINS, "Gridline-assets", "fonts"), os.path.join(own, "fonts"))
        font(os.path.join(own, "fonts", FONT))
        env["GRIDLINE_ASSETS"] = own
    shot = os.path.join(out, "window.ppm")
    r = subprocess.run([PROBE, os.path.join(PLUGINS, bundle), song, str(channel), shot], env=env, capture_output=True, text=True, timeout=200)
    open(os.path.join(out, "run.log"), "w").write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    check(r.returncode == 0 and os.path.exists(shot), tag + ": the plugin opens, draws and closes", (r.returncode, r.stdout[-400:], r.stderr[-400:]))
    if fails and not os.path.exists(shot):
        sys.exit(1)
    return picture(shot)


def cut(path):
    data = open(path, "rb").read()
    open(path, "wb").write(data[: len(data) // 3])


for bundle in ("Gridline.clap", "Gridline.vst3"):
    kind = bundle.split(".")[1]
    closed = run(kind + "_closed", bundle, None, "0")
    real = run(kind + "_font", bundle, None)
    check(differ(closed, real) > 100000, "opens: the %s shows the Score window" % kind, differ(closed, real))
    without = run(kind + "_no_font", bundle, os.remove)
    n = differ(real, without)
    check(200 < n < 20000, "fallback: without the font only the signs differ in the %s" % kind, n)
    for tag, change in (("cut", cut), ("empty", lambda p: open(p, "wb").close())):
        check(differ(without, run(kind + "_" + tag, bundle, change)) == 0, "fallback: a font file that is %s counts as none in the %s" % (tag, kind))

for name in ("Gridline Suite", "Gridline Suite Mini"):
    have = [n for root in (name + "-assets", name + ".vst3") for _, _, files in os.walk(os.path.join(PLUGINS, root)) for n in files if "Bravura" in n]
    check(os.path.isdir(os.path.join(PLUGINS, name + "-assets")) and not have, "suites: %s has no music font" % name, have)

print("all checks passed" if not fails else "%d checks failed" % fails)
sys.exit(1 if fails else 0)
