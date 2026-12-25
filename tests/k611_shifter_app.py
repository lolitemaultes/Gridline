# Gridline - K-611: a frequency shifter added in Plasma's editor carries the mark of the clean pair in the saved
# project; opened and saved again it keeps it, and another effect gets none.
#   python3 -I k611_shifter_app.py <gridline-app> <out dir>
import json, os, shutil, subprocess, sys

APP, OUT = sys.argv[1], os.path.abspath(sys.argv[2])
shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(os.path.join(OUT, "cfg/gridline"))
os.makedirs(os.path.join(OUT, "home"))
failures = 0


def check(ok, what):
    global failures
    print(("ok - " if ok else "FAIL - ") + what)
    failures += 0 if ok else 1


def run(tag, args, dev):
    script = os.path.join(OUT, tag + ".txt")
    saved = os.path.join(OUT, tag + ".gridline.json")
    with open(script, "w") as f:
        f.write("200 save \"%s\"\n210 quit discard\n" % saved)
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=os.path.join(OUT, "cfg"), HOME=os.path.join(OUT, "home"), SDL_AUDIODRIVER="dummy",
               GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all")
    if dev:
        env.update(GL_PLASMA_VIEW="patch", GL_PLASMA_PATCH_DEV=dev)
    p = subprocess.run([APP] + args + ["--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "1440x900", "--frames", "260", "--dev-input", script],
                       env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240, text=True, errors="replace")
    check(p.returncode == 0 and os.path.exists(saved), "%s: the app ran and saved (%d)" % (tag, p.returncode))
    if not os.path.exists(saved):
        print(p.stdout[-2000:])
        return saved, {}
    for ch in json.load(open(saved))["channels"]:
        if ch["plugin"]["type"] == "gl.plasma":
            data = ch["plugin"].get("data", "")
            return saved, json.loads(data).get("fxExtra", {}) if data.startswith("{") else {}
    check(False, "%s: Plasma is in the song" % tag)
    return saved, {}


SHIFTER, CHORUS = 11, 4
song, extra = run("shifter", ["--plugin", "gl.plasma"], "addfx %d 0" % SHIFTER)
check(extra.get("0", {}).get("v") == 2, "a shifter added in the editor is saved with its mark (%s)" % extra)
_, extra = run("again", [song], "")
check(extra.get("0", {}).get("v") == 2, "opened and saved again: still there (%s)" % extra)
_, extra = run("chorus", ["--plugin", "gl.plasma"], "addfx %d 0" % CHORUS)
check(extra == {}, "another effect gets no mark (%s)" % extra)
print("%d failed" % failures)
sys.exit(1 if failures else 0)
