#!/usr/bin/env python3
# Gridline - K-478 B5/B6: the sample library in the real app (hidden, isolated config and HOME, SDL's dummy audio driver, a
# folder of generated sounds):
#   1. on battery the sounds are listed and found but not listened to, and Settings > Files says so; plugged in they are;
#   2. the switch there stops the listening, for new sounds too;
#   3. Rebuild asks first, then listens to all of them again;
#   4. Analyse this folder in a folder's menu leaves it and what is below it out, and brings it back.
#   python3 k478_library_app.py <gridline-app> <project.gridline.json> <out dir>
import json
import math
import os
import re
import shutil
import struct
import subprocess
import sys
import wave

APP, DEMO, OUT = (os.path.abspath(x) for x in sys.argv[1:4])
shutil.rmtree(OUT, ignore_errors=True)
CFG, LIB, POWER = (os.path.join(OUT, x) for x in ("cfg/gridline", "lib", "power"))
for d in (CFG, os.path.join(OUT, "home"), POWER + "/BAT0"):
    os.makedirs(d)
failures = 0


def check(ok, name):
    global failures
    print(("ok - " if ok else "FAIL - ") + name)
    failures += not ok


def sound(path, hz):
    path = os.path.join(LIB, path)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with wave.open(path, "wb") as w:
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(44100)
        w.writeframes(b"".join(struct.pack("<h", int(20000 * math.exp(-i / 4000) * math.sin(i * hz / 7000))) for i in range(12000)))


def write(path, text):
    with open(path, "w") as f:
        f.write(text)


sound("Drums/one.wav", 60), sound("Drums/Deep/two.wav", 90), sound("Keys/three.wav", 440)
write(POWER + "/BAT0/type", "Battery\n")
write(CFG + "/browser-folders.txt", LIB + "\n")
write(CFG + "/settings.json", '{"format": "gridline-settings", "values": {"ui.layoutChosen": true}}\n')


def run(tag, steps, page=True):
    at, lines = 2, ["2 a11y tree on"]
    for wait, cmd in steps:
        at += wait
        lines.append("%d %s" % (at, cmd))
    script = os.path.join(OUT, tag + ".txt")
    write(script, "\n".join(lines) + "\n%d quit discard\n" % (at + 10))
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=os.path.join(OUT, "cfg"), HOME=os.path.join(OUT, "home"), SDL_AUDIODRIVER="dummy",
               GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_POWER_SUPPLY=POWER)
    p = subprocess.run([APP, DEMO, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--layout", "studio", "--size", "1440x900", "--dev-input", script]
                       + (["--show", "settings:6"] if page else []),
                       env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240, text=True, errors="replace")
    write(os.path.join(OUT, tag + ".log"), p.stdout)
    check(p.returncode == 0, "%s: the app ran (%d)" % (tag, p.returncode))
    return p.stdout


def facts():
    with open(CFG + "/browser-index.json") as f:
        return {os.path.basename(k): v.get("fv", 0) for k, v in json.load(f)["files"].items() if k.startswith(LIB)}


def dump(name):
    return "a11y tree dump \"%s\"" % os.path.join(OUT, name + ".tsv")


SAY = "browser library"


def said(out):
    return re.findall(r"browserlibrary frame \d+: (.*)", out) or [""]


write(POWER + "/BAT0/status", "Discharging\n")
out = run("battery", [(200, SAY), (2, "browser rows on"), (2, "browser search two"), (20, "browser rows")])
check(said(out)[0].startswith("0 of 3 sounds analysed") and "mains power" in said(out)[0], "on battery: the settings say what it waits for (%s)" % said(out))
check("two.wav" in out.split("browserrows frame")[-1], "on battery: a sound is found by its name")
write(POWER + "/BAT0/status", "Charging\n")
out = run("plugged", [(300, SAY)])
check(said(out)[0] == "3 of 3 sounds analysed", "plugged in: all are listened to (%s)" % said(out)[0])

CLICK = [(3, "down 0"), (2, "up 0")]
run("off", [(60, 'atitem "Analyse the sample folders"')] + CLICK + [(20, "move 3 3")])
with open(CFG + "/settings.json") as f:
    check(json.load(f)["values"].get("browser.listen") is False, "the switch is saved")
sound("Keys/four.wav", 330)
out = run("offnew", [(300, SAY)])
check(said(out)[0] == "3 of 4 sounds analysed" and facts().get("four.wav", 0) == 0, "off: a new sound is only listed (%s, %s)" % (said(out)[0], facts()))
out = run("on", [(60, 'atitem "Analyse the sample folders"')] + CLICK + [(300, SAY)])
check(said(out)[0] == "4 of 4 sounds analysed", "on again: it is listened to at once (%s)" % said(out)[0])

out = run("rebuild", [(190, "move 720 600"), (3, "wheel -2"), (7, 'atitem "Rebuild library..."')] + CLICK + [(10, SAY), (2, 'atitem "Rebuild"')] + CLICK + [(3, SAY), (400, SAY)])
check(said(out)[0] == "4 of 4 sounds analysed", "Rebuild asks first (%s)" % said(out))
check(said(out)[1:2] != ["4 of 4 sounds analysed"] and said(out)[-1] == "4 of 4 sounds analysed", "Rebuild listens to all of them again (%s)" % said(out))

QUIET = CFG + "/browser-quiet.txt"
TAB = [(5, "browser addtab " + LIB), (30, dump("where"))]
out = run("where", TAB, False)
with open(os.path.join(OUT, "where.tsv")) as f:
    row = re.search(r"browser/tree/row\S*\ttreeItem\tDrums\t.*?(\d+),(\d+),(\d+),(\d+)\n", f.read())
check(bool(row), "the folder's row is there")
if row:
    x, y = float(row.group(1)) + 60, (float(row.group(2)) + float(row.group(4))) / 2
    ITEM = [(5, "browser addtab " + LIB), (30, "move %.0f %.0f" % (x, y)), (3, "down 1"), (2, "up 1"), (8, 'atitem "Analyse this folder"')] + CLICK + [(120, "move 700 700")]
    run("quiet", ITEM, False)
    check(os.path.exists(QUIET) and open(QUIET).read().rstrip().endswith("/lib/Drums"), "Analyse this folder off: the folder is kept")
    sound("Drums/Deep/five.wav", 200)
    out = run("quietnew", [(300, SAY)])
    check(said(out)[0] == "4 of 4 sounds analysed" and facts().get("five.wav", 0) == 0, "a new sound below it is only listed (%s, %s)" % (said(out)[0], facts()))
    run("loud", ITEM + [(300, "move 3 3")], False)
    check(facts().get("five.wav", 0) > 0 and "/Drums" not in open(QUIET).read(), "on again: it is listened to (%s)" % facts())
check(sorted(f for _, _, fs in os.walk(LIB) for f in fs) == ["five.wav", "four.wav", "one.wav", "three.wav", "two.wav"], "nothing was written into the sample folder")
print("%d failed" % failures)
sys.exit(1 if failures else 0)
