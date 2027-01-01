#!/usr/bin/env python3
# Gridline - K-478 B2: "More like this" in the browser, in the real app (hidden, isolated config and HOME, SDL's dummy
# audio driver, a folder of generated sounds in two packs):
#   1. a right-click on a kick, More like this: the other kicks first, the closest of them on top, never the kick itself;
#      no other type of sound; the chips "Like: <file>", "Any type" and "Same pack" stand whole in the row;
#   2. Same pack keeps to the kick's pack; a click on it again brings the others back; words typed narrow the list too;
#   3. the x on the Like chip, and Esc in the list (the first one stops the sound), bring the browser back; like:<name> typed finds the same;
#   4. a click on the chip's name plays the kick again;
#   5. at 200 % the strokes of a lit chip's x are as thin as its letters, not half as thick again.
#   python3 k478_like_app.py <gridline-app> <project.gridline.json> <out dir>
import json
import math
import os
import random
import re
import shutil
import struct
import subprocess
import sys
import wave

APP, DEMO, OUT = (os.path.abspath(x) for x in sys.argv[1:4])
shutil.rmtree(OUT, ignore_errors=True)
for sub in ("cfg/gridline", "home"):
    os.makedirs(os.path.join(OUT, sub))
LIB = os.path.join(OUT, "lib")
failures = 0


def check(ok, name):
    global failures
    print(("ok - " if ok else "FAIL - ") + name)
    failures += not ok


def write(path, seconds, at):
    rate = 44100
    os.makedirs(os.path.dirname(os.path.join(LIB, path)), exist_ok=True)
    data = b"".join(struct.pack("<h", int(max(-1, min(1, at(i / rate))) * 32000)) for i in range(int(rate * seconds)))
    with wave.open(os.path.join(LIB, path), "wb") as w:
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(rate)
        w.writeframes(data)


CLOSE = ("Pack A/Kicks/KickOne.wav", "Pack A/Kicks/Kick Near.wav", "Pack B/Kicks/Kick Close.wav")
REST = 20 * 44100 * 2  # bytes of silence behind these sounds, in a chunk of their own that players pass over


def add_rest(path):
    with open(os.path.join(LIB, path), "ab") as f:
        f.write(b"junk" + struct.pack("<I", REST) + bytes(REST))
    set_size(path, 4, os.path.getsize(os.path.join(LIB, path)) - 8)


def set_size(path, at, size):
    with open(os.path.join(LIB, path), "r+b") as f:
        f.seek(at)
        f.write(struct.pack("<I", size))


def sound_all(path):
    """The rest becomes part of the sound; the file keeps its size and its time."""
    was = os.stat(os.path.join(LIB, path))
    set_size(path, 40, was.st_size - 44)  # (the data chunk's size: the wave module writes a header of 44 bytes)
    os.utime(os.path.join(LIB, path), ns=(was.st_atime_ns, was.st_mtime_ns))


def kick(f, decay):
    return lambda t: 0.8 * math.exp(-t * decay) * math.sin(2 * math.pi * (f * t + 4 * (1 - math.exp(-t * 40))))


def hat(seed, decay):
    r = random.Random(seed)
    last = [0.0]

    def at(t):
        x = r.uniform(-1, 1)
        y, last[0] = x - last[0], x
        return 0.4 * math.exp(-t * decay) * y
    return at


write("Pack A/Kicks/KickOne.wav", 0.4, kick(50, 12))
write("Pack A/Kicks/Kick Near.wav", 0.4, kick(51, 12.5))
write("Pack A/Kicks/Kick Other.wav", 0.7, kick(75, 5))
write("Pack B/Kicks/Kick Close.wav", 0.4, kick(52, 13))
for name in CLOSE:
    add_rest(name)
write("Pack A/Hats/Hat One.wav", 0.15, hat(1, 60))
write("Pack B/Hats/Hat Two.wav", 0.15, hat(2, 50))
with open(os.path.join(OUT, "cfg/gridline/browser-folders.txt"), "w") as f:
    f.write(LIB + "\n")
with open(os.path.join(OUT, "cfg/gridline/settings.json"), "w") as f:
    f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true}}\n')


def run(tag, steps, *more):
    """`steps`: (frames to wait first, command); the output, cut at each `browser rows`."""
    at, lines = 2, []
    for wait, cmd in steps:
        at += wait
        lines.append("%d %s" % (at, cmd))
    script = os.path.join(OUT, tag + ".txt")
    with open(script, "w") as f:
        f.write("\n".join(lines) + "\n%d quit discard\n" % (at + 10))
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=os.path.join(OUT, "cfg"), HOME=os.path.join(OUT, "home"), SDL_AUDIODRIVER="dummy",
               GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all")
    p = subprocess.run([APP, DEMO, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--layout", "studio", "--size", "1440x900", "--dev-input", script, *more],
                       env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240, text=True, errors="replace")
    with open(os.path.join(OUT, tag + ".log"), "w") as f:
        f.write(p.stdout)
    check(p.returncode == 0, "%s: the app ran (%d)" % (tag, p.returncode))
    lists = [re.findall(r"path \S.*/lib/.*/(.*)\.wav$", part.split("\nbrowser")[0], re.M) for part in p.stdout.split("browserrows frame ")[1:]]
    return lists, re.findall(r'browserfilterrow frame \d+: chips (\d+) search "([^"]*(?:"[^"]*")?[^"]*)" labels "([^"]*)" missing (\d+) inside (\d+)', p.stdout), p.stdout


def click(path, button=0):
    return [(1, "gsfrequest 6"), (4, "atpath browser/filters/chip[#chip:%s]" % path), (2, "down %d" % button), (2, "up %d" % button), (3, "move 700 500")]


# Where the kick's row is, once the library has been listened to.
FIND = [(0, "browser rows on"), (3, 'browser search "KickOne"')]
lists, _, out = run("where", FIND + [(220, "browser rows")])
row = re.search(r'x ([\d.]+) ([\d.]+) y ([\d.]+) ([\d.]+) path \S.*/KickOne\.wav', out)
check(bool(row), "the kick is found (%s)" % lists)
if not row:
    sys.exit(1)
x, y = (float(row.group(1)) + 60), (float(row.group(3)) + float(row.group(4))) / 2
LIKE = "browser/filters/chip[#chip:like]"
OPEN = FIND + [(220, "move %.0f %.0f" % (x, y)), (3, "down 1"), (2, "up 1"), (8, 'atitem "More like this"'), (3, "down 0"), (2, "up 0"), (3, "move 700 500"), (2, "browser search")]

lists, chips, out = run("like", OPEN + [(6, "browser rows"), (1, "browser filterrow")] + [(1, "gsfrequest 6"), (4, "paths " + LIKE)] + click("samepack") + [(4, "browser rows")] + click("samepack") + [(3, 'browser search "Near"'), (6, "browser rows"), (1, "browser search")]
                        + click("anytype") + [(4, "browser rows"), (1, "browser filterrow")])
KICKS, HATS = {"Kick Near", "Kick Close", "Kick Other"}, {"Hat One", "Hat Two"}
check(len(lists) == 4, "four lists (%d)" % len(lists))
lists += [[]] * 5
check(set(lists[0]) == KICKS and lists[0][2:] == ["Kick Other"], "More like this: the close kicks, then the other kick; no hats, not the kick itself (%s)" % lists[0])
check(lists[1] == ["Kick Near", "Kick Other"], "Same pack: only sounds of its pack (%s)" % lists[1])
check(lists[2] == ["Kick Near"], "Same pack off again, and a word typed: only what has it (%s)" % lists[2])
check(set(lists[3][:3]) == KICKS and set(lists[3][3:]) == HATS, "Any type: the hats too (%s)" % lists[3])
first = re.search(r'browserrows frame .*?row "[^"]*" x [\d.]+ [\d.]+ y ([\d.]+)', out, re.S)
check(first and float(first.group(1)) < 460, "the sounds stand at the top, not under the plugins (y %s)" % (first and first.group(1)))
chips += [("0", "", "", "", "")] * 2
check(chips[0][2].endswith("|Like: KickOne.wav|Any type|Same pack") and chips[0][0] == chips[0][4] == "9" and chips[0][3] == "0", "the chips stand whole in the row (%s)" % (chips[0],))

at = re.search(r"chip\[#chip:like\] at [\d.]+,[\d.]+ ([\d.]+)x", out)
check(bool(at), "the Like chip has its path")
half = float(at.group(1)) / 2 if at else 50
lists, chips, out = run("leave", OPEN + [(6, "browser rows"), (1, "gsfrequest 6"), (4, "atpath %s %.0f 0" % (LIKE, half - 7)), (2, "down 0"), (2, "up 0"), (4, "browser filterrow"), (1, "browser search Hat"), (6, "browser rows")])
check(len(lists) == 2 and len(lists[0]) == 3 and lists[1] == ["Hat One", "Hat Two"] and chips and chips[0][0] == "6", "the x ends it: six chips, a plain search by name (%s, %s)" % (lists, chips))

# On a slow computer a kick of 0.4 s is over before the key comes, and Esc has nothing to stop: from here on the kicks
# sound for 20 s (the kick, then silence). Same size and time of the files: the library need not listen to them again.
for name in CLOSE:
    sound_all(name)
lists, chips, out = run("esc", OPEN + [(3, "move %.0f %.0f" % (x, y + 40)), (2, "down 0"), (2, "up 0"), (12, "browser nav"), (0, "key escape"), (6, "browser filterrow"),
                                 (1, "browser nav"), (1, "key escape"), (6, "browser filterrow")]
                        + [(1, 'browser search like:kickone'), (6, "browser rows")])
chips += [("0", "", "", "", "")] * 2
playing = re.findall(r"browsernav frame .* previewing (\d)", out)  # (said in the frame that gets the key)
check(playing == ["1", "0"] and chips[0][0] == "9", "Esc in the list stops the sound first (%s, %s)" % (playing, chips[0]))
check(chips[1][0] == "6", "the next Esc ends the list (%s)" % (chips[1],))
check(bool(lists) and set(lists[-1][:3]) == KICKS and "KickOne" not in lists[-1], 'like:kickone typed finds the same (%s)' % lists)

lists, chips, out = run("again", OPEN + [(4, "browser nav"), (1, "gsfrequest 6"), (4, "atpath %s -20 0" % LIKE), (2, "down 0"), (2, "up 0")] + [(1, "browser nav")] * 40 + [(1, "browser filterrow")])
plays = re.findall(r"browsernav .* previewing (\d)", out)
check(plays[:1] == ["0"] and "1" in plays[1:] and chips and chips[0][0] == "9", "a click on the chip's name plays the sound again (%s)" % plays)

shot = os.path.join(OUT, "chip.ppm")
_, _, out = run("weight", [(4, "browser search tone:dark"), (6, "gsfrequest 6"), (4, "paths browser/filters/chip[#chip:tone]")], "--scale", "2", "--screenshot", shot, "--frames", "24")
at = re.search(r"chip\[#chip:tone\] at ([\d.]+),([\d.]+) ([\d.]+)x([\d.]+)", out)
check(bool(at) and os.path.exists(shot), "the Tone chip is on the picture")
if at and os.path.exists(shot):
    raw = open(shot, "rb").read()
    head = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", raw)
    W, body = int(head.group(1)), raw[head.end():]
    X, Y, CW, CH = (2 * float(v) for v in at.groups())

    def ink(x, y):  # how much of the pixel is letter, 0..1 (the chip's own colour is its corner's)
        lum = [body[3 * (int(yy) * W + int(xx)) + 1] for xx, yy in ((x, y), (X + 8, Y + 8))]
        return max(0.0, 1 - lum[0] / max(1, lum[1]))
    mid = int(Y + CH / 2)
    right, left = int(X + CW), int(X)
    xs = [x for x in range(right - 28, right - 2) if max(ink(x, y) for y in range(mid - 12, mid + 12)) > 0.4]
    rows = [y for y in range(mid - 12, mid + 12) if max(ink(x, y) for x in range(xs[0], xs[-1] + 1)) > 0.4]
    # The x: a row near its top cuts both strokes at 45 degrees. The letters: the T's stem, half way down.
    near = rows[0] + (rows[-1] - rows[0]) // 4
    weight = sum(ink(x, near) for x in range(xs[0] - 1, xs[-1] + 2)) / 2 / math.sqrt(2)
    first = next(x for x in range(left + 4, right) if any(ink(x, y) > 0.4 for y in range(mid - 10, mid + 10)))
    stem = sum(ink(x, mid + 2) for x in range(first, first + 9))
    print("# x %d by %d px, stroke %.2f px, the letter's stem %.2f px" % (xs[-1] - xs[0] + 1, rows[-1] - rows[0] + 1, weight, stem))
    check(weight < 1.25 * stem, "the x is as thin as the letters")
print("%d failed" % failures)
sys.exit(1 if failures else 0)
