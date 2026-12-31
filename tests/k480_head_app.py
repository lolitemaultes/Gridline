# Gridline - K-480: Settings > Audio > Head, the head that Headphones (3D) is heard through (the real app; hidden, its own
# config, HOME and assets folder, dummy audio driver).
#   1. a new user's setting is the calculated head; a click on Measured is kept in settings.json, and the Export window's
#      headphone file uses it;
#   2. without the measured head's file (a build that leaves it out): only Calculated is offered, a line says why, the export
#      uses the calculated head, and the user's choice is still in settings.json afterwards.
#   3. the same with a damaged file (one wrong bit): as good as none.
#   4. a stereo project makes no measured head ready, whatever the setting; turning surround on does;
#   5. a render above 384 kHz (192 kHz oversampled 4 times) cannot use it: the Export window says so and uses the calculated one.
#   python3 -I k480_head_app.py <gridline-app> <test_song.gridline.json> <assets dir> <out dir>
import json, os, shutil, subprocess, sys

APP, DEMO, ASSETS, OUT = sys.argv[1], sys.argv[2], os.path.abspath(sys.argv[3]), os.path.abspath(sys.argv[4])
DATA = "sadie2_ku100_h0_48k.bin"
shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
failures = 0


def check(ok, what):
    global failures
    print(("ok - " if ok else "FAIL - ") + what)
    failures += 0 if ok else 1


song = json.load(open(DEMO))
song["surround"] = {"layout": "5.1"}
SONG = os.path.join(OUT, "surround.gridline.json")
json.dump(song, open(SONG, "w"))

def below(tree):  # the top edge of the first control under the Head row
    rows = [x.split("\t") for x in tree.splitlines()]
    at = max((i for i, r in enumerate(rows) if len(r) > 1 and r[1].startswith("settings/headphoneHead")), default=-1)
    return float(rows[at + 1][-1].split(",")[1]) if 0 <= at < len(rows) - 1 else 0.0


DEMO_COPY = os.path.join(OUT, "stereo.gridline.json")
shutil.copy(DEMO, DEMO_COPY)

# The assets without the measured head: links to everything else.
BARE = os.path.join(OUT, "assets")
os.makedirs(BARE)
for name in os.listdir(ASSETS):
    if name != "hrir":
        os.symlink(os.path.join(ASSETS, name), os.path.join(BARE, name))


# ... and with a damaged one: one bit of the measurements is wrong.
HURT = os.path.join(OUT, "assets_hurt")
shutil.copytree(BARE, HURT, symlinks=True)
shutil.copytree(os.path.join(ASSETS, "hrir"), os.path.join(HURT, "hrir"))
with open(os.path.join(HURT, "hrir", DATA), "r+b") as f:
    f.seek(90000)
    byte = f.read(1)[0]
    f.seek(90000)
    f.write(bytes([byte ^ 0x40]))


def run(tag, head, click, assets, song=SONG, script=None):
    cfg, home = os.path.join(OUT, tag), os.path.join(OUT, tag, "home")
    os.makedirs(os.path.join(cfg, "gridline")), os.makedirs(home)
    keep = os.path.join(cfg, "gridline", "settings.json")
    values = {"ui.layoutChosen": True, "audio.listenOn": "headphones"}
    if head:
        values["audio.headphoneHead"] = head
    json.dump({"format": "gridline-settings", "values": values}, open(keep, "w"))
    tree, export = os.path.join(cfg, "tree.txt"), os.path.join(cfg, "input.txt")
    plan = "5 toasts clear\n"
    plan += "8 a11y tree on\n24 a11y tree dump \"%s\"\n" % tree
    for i, at in enumerate(click or []):  # (the song plays: each click fades to the other head)
        plan += "%d atpath %s\n%d down 0\n%d up 0\n" % (30 + 6 * i, at, 32 + 6 * i, 34 + 6 * i)
    plan += "50 exportdlg open\n56 exportdlg surround headphones\n62 exportdlg dump\n70 quit discard\n"
    open(export, "w").write(script or plan)
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=cfg, HOME=home, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all",
               GRIDLINE_NO_UPDATE_CHECK="1", GRIDLINE_ASSETS=assets, CI="1")
    p = subprocess.run([APP, song, "--hidden", "--no-ui-sounds", "--size", "1100x1600", "--show", "settings:0", "--settings-size", "860x1500", "--frames", "200",
                        "--dev-input", export] + (["--play"] if click else []), env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240, text=True, errors="replace")
    open(os.path.join(cfg, "run.log"), "w").write(p.stdout)
    check(p.returncode == 0, "%s: the app ran its script (%d)" % (tag, p.returncode))
    seen = open(tree, errors="replace").read() if os.path.exists(tree) else ""
    kept = json.load(open(keep)).get("values", {}).get("audio.headphoneHead", "calculated")
    lines = [x.strip() for x in p.stdout.splitlines() if x.strip().startswith(("headphones head ", "measured heads made "))]
    if script:
        return lines
    line = next((x for x in lines if x.startswith("headphones head ")), "")
    return seen, kept, line


CLICK = ["settings/headphoneHead[#option:%d]" % i for i in (1, 0, 1)]
seen, kept, line = run("fresh", None, None, ASSETS)
check("Calculated" in seen and "Measured" in seen, "both heads are offered")
check(kept == "calculated" and line.endswith("headphones head calculated"), "a new user hears the calculated head (%s; %s)" % (kept, line))

seen, kept, line = run("click", None, CLICK, ASSETS)
check(kept == "measured", "clicks on Measured, Calculated and Measured while the song plays: the last one is kept in settings.json (%s)" % kept)
check(line.endswith("headphones head measured"), "... and the headphone file is made with it (%s)" % line)

seen, kept, line = run("missing", "measured", None, BARE)
check("Calculated" in seen and "Measured" not in seen, "without its file the measured head is not offered")
plain, _, _ = run("missing_calculated", "calculated", None, BARE)
check(below(seen) >= below(plain) + 14, "... and a line under it says that the calculated one plays (the next row is %g px lower)" % (below(seen) - below(plain)))
check(line.endswith("headphones head calculated"), "... the headphone file is made with the calculated one (%s)" % line)
check(kept == "measured", "... and the user's choice is kept (%s)" % kept)

seen, kept, line = run("damaged", "measured", None, HURT)
check("Calculated" in seen and "Measured" not in seen and below(seen) >= below(plain) + 14, "a damaged file: the measured head is not offered, and the same line says so")
check(line.endswith("headphones head calculated") and kept == "measured", "... the calculated one is used and the choice is kept (%s; %s)" % (line, kept))

made = run("stereo", "measured", None, ASSETS, DEMO_COPY, "5 toasts clear\n30 exportdlg dump\n34 surround 5.1\n60 exportdlg dump\n70 quit discard\n")
check(made[1::2] == ["measured heads made 0", "measured heads made 1"], "a stereo project makes no measured head ready, turning surround on does (%s)" % made[1::2])
fast = run("fast", "measured", None, ASSETS, SONG, "5 toasts clear\n20 exportdlg open\n24 exportdlg surround headphones\n26 exportdlg rate 192000 2\n30 exportdlg dump\n"
           "32 exportdlg rate 192000 4\n40 exportdlg dump\n50 quit discard\n")
check(fast[0::2] == ["headphones head measured", "headphones head calculated"], "192 kHz: measured at 2x, calculated at 4x oversampling (%s)" % fast[0::2])

print("%d failed" % failures if failures else "k480_head_app: all checks passed")
sys.exit(1 if failures else 0)
