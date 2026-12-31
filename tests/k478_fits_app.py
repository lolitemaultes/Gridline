#!/usr/bin/env python3
# Gridline - K-478: the browser's "Fits this song" filter follows the open song, in the real app (hidden, isolated
# config and HOME, SDL's dummy audio driver, a folder of generated sounds):
#   1. at 124 BPM it lists the 124 BPM loop and leaves the 90 BPM one out;
#      loops at half (62) and double (248) the tempo stay: they play in time as they are; the filter taken off again:
#      the whole list is back in the next frames;
#   2. the tempo changed to 90 while the list is open: the other loop, without typing again;
#   3. two chords in different keys: the one in the song's key comes first, and the other one first after the
#      playhead moves to a part in its key;
#   4. each row says why it is there: "in key", "+3 st", a loop's tempo; and its hint says the same in words;
#   5. a song with no key and no chords: the filter says "tempo only"; with a key it does not.
#   python3 k478_fits_app.py <gridline-app> <project.gridline.json> <out dir>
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
for sub in ("cfg/gridline", "home", "lib"):
    os.makedirs(os.path.join(OUT, sub))
failures = 0
hints = []  # per run: what the hint bar showed


def check(ok, name):
    global failures
    print(("ok - " if ok else "FAIL - ") + name)
    failures += not ok


def loop(bpm, name="Beat", notes=()):  # two bars of clicks, or of a struck chord
    rate, beat = 44100, 60.0 / bpm
    n = int(rate * beat * 8)
    data = bytearray()
    for i in range(n):
        t = (i / rate) % beat
        data += struct.pack("<h", int(20000 * math.exp(-t * 30) * math.sin(2 * math.pi * 90 * t)) if not notes else
                            int(6000 * math.exp(-t * 3) * sum(math.sin(2 * math.pi * 440 * 2 ** ((m - 69) / 12) * i / rate) for m in notes)))
    with wave.open(os.path.join(OUT, "lib", "%s %d bpm.wav" % (name, bpm)), "wb") as w:
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(rate)
        w.writeframes(bytes(data))


def chord(name, notes):  # a sustained triad, under a second (no loop)
    rate = 44100
    n = int(rate * 0.9)
    data = bytearray()
    for i in range(n):
        t = i / rate
        v = sum(math.sin(2 * math.pi * 440 * 2 ** ((m - 69) / 12) * t) + 0.4 * math.sin(4 * math.pi * 440 * 2 ** ((m - 69) / 12) * t) for m in notes)
        data += struct.pack("<h", int(4500 * v * min(1, t * 20) * min(1, (0.9 - t) * 20)))
    with wave.open(os.path.join(OUT, "lib", name + ".wav"), "wb") as w:
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(rate)
        w.writeframes(bytes(data))


def run(tag, script, song):
    path = os.path.join(OUT, tag + ".gridline.json")
    with open(path, "w") as f:
        json.dump(song, f)
    with open(os.path.join(OUT, tag + ".txt"), "w") as f:
        f.write(script)
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=os.path.join(OUT, "cfg"), HOME=os.path.join(OUT, "home"), SDL_AUDIODRIVER="dummy",
               GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all")
    p = subprocess.run([APP, path, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--layout", "studio", "--size", "1440x900",
                        "--dev-input", os.path.join(OUT, tag + ".txt")],
                       env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240, text=True, errors="replace")
    with open(os.path.join(OUT, tag + ".log"), "w") as f:
        f.write(p.stdout)
    check(p.returncode == 0, "%s: the app ran (%d)" % (tag, p.returncode))
    lists = [re.findall(r"path \S*/lib/(.*)\.wav", part.split("\nbrowser")[0]) for part in p.stdout.split("browserrows frame ")[1:]]
    chips = re.findall(r'browserfilterrow [^\n]* labels "[^"]*(Fits this song[^"|]*)', p.stdout)
    rows = [dict((n, (d, h)) for n, d, h in re.findall(r'path \S*/lib/(.*)\.wav\n +shows "([^"]*)" reason "([^"]*)"', part.split("\nbrowser")[0]))
            for part in p.stdout.split("browserrows frame ")[1:]]
    hints.append(re.findall(r'^hint(.*)$', p.stdout, re.M))
    return lists + [None] * 4, chips + [None] * 2, rows + [{}] * 4


for bpm in (124, 90, 62, 248):
    loop(bpm)
loop(120, "Near")
loop(124, "Keyed", (64, 68, 71))
chord("Chord C maj", (60, 64, 67))
chord("Chord Gb maj", (66, 70, 73))
with open(os.path.join(OUT, "cfg/gridline/browser-folders.txt"), "w") as f:
    f.write(os.path.join(OUT, "lib") + "\n")
with open(os.path.join(OUT, "cfg/gridline/settings.json"), "w") as f:
    f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true}}\n')
song = json.load(open(DEMO))

lists, chips, rows = run("tempo", "2 browser rows on\n5 browser search Beat\n200 browser rows\n205 browser search \"Beat fits:song\"\n280 browser rows\n"
                   "281 browser filterrow\n283 browser search Beat\n285 browser rows\n290 browser search \"Beat fits:song\"\n"
                   "295 tempo 90\n400 browser rows\n410 quit discard\n", song)
ALL = ["Beat 124 bpm", "Beat 248 bpm", "Beat 62 bpm", "Beat 90 bpm"]
check(sorted(lists[0] or []) == ALL, "without the filter all loops are listed (%s)" % lists[0])
check(sorted(lists[1] or []) == ALL[:3], "Fits this song at 124 BPM: the loops of that, half and double tempo only (%s)" % lists[1])
check(sorted(lists[2] or []) == ALL, "the filter off: the whole list two frames later (%s)" % lists[2])
check(lists[3] == ["Beat 90 bpm"], "the tempo set to 90: the 90 BPM loop only (%s)" % lists[3])
check(chips[0] == "Fits this song: tempo only", "no key, no chords: the filter says so (%s)" % chips[0])
SONG = "the song's tempo"
check(rows[0].get("Beat 90 bpm") == ("90bpm", ""), "without the filter a row has no reason (%s)" % (rows[0].get("Beat 90 bpm"),))
for name, want in (("Beat 124 bpm", ("124bpm", "At " + SONG)), ("Beat 62 bpm", ("62bpm", "Half " + SONG)),
                   ("Beat 248 bpm", ("248bpm", "Double " + SONG))):
    check(rows[1].get(name) == want, "%s at 124: its row and hint say how it plays (%s)" % (name, rows[1].get(name)))

bar = song.get("ppq", 960) * 4
song["harmony"] = {"v": 1, "keys": [{"id": 990001, "pos": 0, "root": 0, "scale": 1}, {"id": 990002, "pos": bar * 4, "root": 6, "scale": 1}]}
lists, chips, rows = run("key", "2 browser rows on\n5 playmode song\n8 browser search \"Chord fits:song\"\n200 browser rows\n201 browser filterrow\n"
                   "205 seekbeat 20 seek\n330 browser rows\n331 browser search \"Near fits:song\"\n345 browser rows\n346 browser search \"Keyed fits:song\"\n360 browser rows\n361 move 130 253\n366 hint\n370 quit discard\n", song)
check(lists[0] == ["Chord C maj", "Chord Gb maj"], "in C major the C major chord comes first (%s)" % lists[0])
check(lists[1] == ["Chord Gb maj", "Chord C maj"], "the playhead in the F# major part: the other one first (%s)" % lists[1])
MINUS = "\u2212"
check(rows[0].get("Chord C maj") == ("in key", "In the song's key"), "in C major: the C major chord is in key (%s)" % (rows[0].get("Chord C maj"),))
check(rows[0].get("Chord Gb maj") == (MINUS + "1 st", "In key when moved %s1 st" % MINUS), "and the F# major chord says how far to move it (%s)" % (rows[0].get("Chord Gb maj"),))
check(rows[1].get("Chord Gb maj", ("",))[0] == "in key" and rows[1].get("Chord C maj", ("",))[0] in ("+1 st", MINUS + "1 st"),
      "in the F# major part the two change places (%s)" % rows[1])
check(rows[2].get("Near 120 bpm") == ("120bpm", "In time when stretched to 124 BPM"), "a 120 BPM loop at 124: the hint names the stretch (%s)" % (rows[2].get("Near 120 bpm"),))
keyed = rows[3].get("Keyed 124 bpm", ("", ""))  # an E major loop in the F# major part
check(re.fullmatch(r"[+%s]\d st" % MINUS, keyed[0]) and keyed[1] == "In key when moved %s  \u00b7  At the song's tempo" % keyed[0],
      "a loop that has to move: the row names the move, the hint also the tempo (%s)" % (keyed,))
check(len(hints[-1]) == 1 and keyed[1] in hints[-1][0], "the pointer on that row: the hint bar shows the reason (%s)" % hints[-1])
check(max(len(r) for part in (rows, ) for d in part for _, r in d.values()) <= 70, "every reason fits the hint bar of the smallest window (70 characters)")
check(chips[0] == "Fits this song", "with a key the filter's name stands alone (%s)" % chips[0])
print("%d failed" % failures)
sys.exit(1 if failures else 0)
