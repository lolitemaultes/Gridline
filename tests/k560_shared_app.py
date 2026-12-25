#!/usr/bin/env python3
# Gridline - K-560 S10: the Score in a shared project, two hidden apps over the app's real network path (settings and a
# home of their own each), an assistant writing while it is open, and a pattern of 5,000 notes.
#
#   written    a note written in one Score stands in the other's; so do the clef and the instrument the part is written for
#   selected   a note selected in one Score stays the selected one while the other writes an earlier note
#   assistant  notes, a key, a clef and a metre set over MCP are written at once
#   gone       a channel whose plugin is missing here
#   python3 k560_shared_app.py <gridline-app> <test_song.gridline.json> <out dir>
import json, os, re, shutil, subprocess, sys

APP, DEMO, OUT = sys.argv[1:4]
fails = 0


def check(ok, what, more=""):
    global fails
    print(("ok - " if ok else "FAIL: ") + what + ("" if ok else "\n   " + str(more)[:900]))
    fails += 0 if ok else 1


def start(who, script, song=None):
    home = os.path.join(OUT, "cfg" + who)
    os.makedirs(os.path.join(home, "home"))
    os.makedirs(os.path.join(home, "gridline"))
    json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True}}, open(os.path.join(home, "gridline", "settings.json"), "w"))
    path = os.path.join(OUT, who + ".txt")
    open(path, "w").write(script)
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=home, HOME=os.path.join(home, "home"), SDL_AUDIODRIVER="dummy", GRIDLINE_DEV_SCORE="1", GRIDLINE_HIDE_PLUGINS="all",
               GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_QUIET_WINDOWS="1", GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(OUT, "sentinel" + who))
    return subprocess.Popen([APP] + ([song] if song else []) + ["--hidden", "--no-ui-sounds", "--no-update-check", "--size", "1440x900", "--edit", "0", "0", "--hide", "rack", "--hide", "mixer",
                             "--hide", "piano", "--dev-input", path], env=env, stdout=open(os.path.join(OUT, who + ".out"), "w"), stderr=subprocess.STDOUT)


def out(who):
    return open(os.path.join(OUT, who + ".out")).read()


def heads(o):  # the last dump: {(start, pitch): (x, y, selected)}, and the clef
    b = o[:o.rindex("score end")]
    b = b[b.rfind("score view", 0, b.rfind("score view")) + 1:]
    return {(int(t), int(p)): (float(x), float(y), int(k)) for t, p, k, x, y in re.findall(r"score head start (-?\d+) pitch (\d+) sel (\d) x (\S+) y (\S+)", b)}, re.search(r" clef (\d) key (.*)", b).groups()


def notes(o):  # every "notes" answer: [(start, length, pitch)]
    return [sorted(tuple(map(int, n)) for n in re.findall(r"note \d+ start (-?\d+) len (\d+) pitch (\d+)", m.group(1)))
            for m in re.finditer(r"^notes frame \d+: .*\n((?:  note .*\n)*)", o, re.M)]


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
TUNE = [(96, 96, 64), (192, 96, 67), (288, 48, 65)]
d = json.load(open(DEMO))
s = d.get("song", d)


def song(name, tune):
    s["patterns"][0]["notes"] = {"20": [dict(start=t, length=l, pitch=p, velocity=100) for t, l, p in tune]}
    s["patterns"][0]["steps"] = {}
    s["playlist"] = [dict(id=900, length=0, pattern=19, start=0, track=0)]
    path = os.path.join(OUT, name + ".gridline.json")
    json.dump(d, open(path, "w"))
    return path


F = lambda n: '"file:%s"' % os.path.join(OUT, n)
REP = lambda f, n: '%d collab report "%s"\n' % (f, os.path.join(OUT, n))
OPEN = "%d layout open Score\n%d windowat Score 20 80\n"


def choose(f, *path):
    o = "%d menu open scmenu\n" % f
    f += 6
    for p in path:
        o += '%d atitem "%s"\n%d down 0\n%d up 0\n' % (f, p, f + 2, f + 3)
        f += 8
    return o


def places(o, k):  # the ticks one can write on, in the k-th dump
    return [int(t) for t in re.findall(r"score place (\d+)", o.split("score end")[k])]


def click(f, x, y):
    return "%d move %d %d\n%d down 0\n%d up 0\n" % (f, round(x), round(y), f + 2, f + 3)


SHOW = "%d parts score heads\n%d notes\n"
one = song("tune", TUNE)
start("solo", OPEN % (5, 7) + SHOW % (20, 22) + "26 quit discard\n", one).wait(120)
H, how = heads(out("solo"))
at = H[(96, 64)][:2]

A = ("5 collab profile Alex\n10 collab new \"%s\"\n20 collab invite \"%s\"\n21 waitfor collab-invite-ready 30\n30 waitfor collab-connected 120\n31 waitfor collab-synced 60\n"
     % (os.path.join(OUT, "Alex", "Song"), os.path.join(OUT, "invite.txt"))
     + "32 waitfor %s 150\n" % F("b0") + OPEN % (33, 35) + click(40, *at) + SHOW % (48, 50) + REP(52, "a1")
     + "54 waitfor %s 150\n55 waitfor never 3\n" % F("b1") + SHOW % (58, 60) + "62 sdlkey up down\n63 sdlkey up up\n" + SHOW % (68, 70)
     + "72 waitfor collab-synced 60\n" + REP(73, "a2") + "74 waitfor %s 150\n80 quit discard\n" % F("b2"))
B = ("5 collab profile Sam\n6 waitfor never 3\n10 collab join \"%s\" \"%s\"\n11 waitfor collab-joined 120\n12 waitfor never 2\n" % (os.path.join(OUT, "invite.txt"), os.path.join(OUT, "Sam", "Song"))
     + OPEN % (14, 16) + REP(18, "b0") + "20 waitfor %s 150\n" % F("a1") + SHOW % (22, 24)
     + choose(30, "Clef", "Alto") + choose(60, "Written for", "In F: horn") + "90 collab note NAME 0 96 72\n" + SHOW % (94, 96) + "102 waitfor collab-synced 60\n" + REP(103, "b1")
     + "104 waitfor %s 150\n105 waitfor never 3\n" % F("a2") + SHOW % (108, 110) + REP(114, "b2") + "118 quit discard\n")
B = B.replace("NAME", '"%s"' % s["channels"][0]["name"])
a, b = start("alex", A, one), start("sam", B)
a.wait(600), b.wait(600)
oa, ob = out("alex"), out("sam")
NEW = (0, 96, 72)
na, nb = notes(oa), notes(ob)
check(len(na) == 3 and len(nb) == 3 and na[0] == TUNE == nb[0], "both start from the same notes", (na, nb))
views = lambda o: re.findall(r"score view .* clef (\d) key (.*)", o)
check(NEW in na[1] and len(na[1]) == 4, "written: Sam's note is in Alex's song", na)
H, how = heads(oa)
check((0, 72) in H, "written: and on Alex's staff", H)
check(views(oa)[0][0] != "3" and views(oa)[-1] == views(ob)[-1] and views(oa)[-1][0] == "3", "written: so are the clef and the instrument", (views(oa), views(ob)))
check(NEW in na[2] and (96, 96, 65) in na[2] and (96, 96, 64) not in na[2], "selected: Alex's key moves the note Alex had selected, not Sam's", na)
check(H[(96, 65)][2] == 1 and sum(v[2] for v in H.values()) == 1, "selected: it alone is still marked", H)
check(nb[2] == na[2], "selected: Sam has it too", (na, nb))

# --- an assistant (MCP)
MCP = "%d mcp call %s %s\n"
P2 = ("{'pattern': 1, 'channel': 1, 'notes': [{'start': 0, 'length': 1, 'pitch': 66}, {'start': 1, 'length': 2, 'pitch': 69}]}")
start("mcp", OPEN % (5, 7) + SHOW % (20, 22) + MCP % (24, "set_notes", P2) + SHOW % (28, 30) + MCP % (32, "chord_lane", "{'action': 'set_key', 'key': 'D major'}") + SHOW % (36, 38)
      + MCP % (40, "patch", "{'path': 'channel/1', 'set': {'score': {'clef': 'bass', 'written': 12}}}") + SHOW % (44, 46)
      + MCP % (48, "patch", "{'path': 'pattern/1', 'set': {'meterNum': 3, 'meterDen': 4}}") + SHOW % (52, 54) + "58 quit discard\n", one).wait(120)
o = out("mcp")
said = re.findall(r"mcp .*", o)
v, n = views(o), notes(o)
check(len(n) == 5 and [(t, q) for t, l, q in n[1]] == [(0, 66), (96, 69)] and (0, 66) in heads(o)[0], "assistant: its notes are on the staff", (n, said))
check(v[1][1] != v[2][1] and v[2][1].startswith("D maj"), "assistant: a new key is written at once", (v, said))
check(v[3][0] == "1", "assistant: so is a clef", (v, said))
check(places(o, 2) == places(o, 3) != places(o, 4), "assistant: so is a metre", (places(o, 3), places(o, 4)))

# --- a channel whose plugin is not on this computer
was = s["channels"][0]["plugin"]
s["channels"][0]["plugin"] = {"type": "vst3:0123456789ABCDEF0123456789ABCDEF", "name": "Not Here", "params": []}
start("gone", OPEN % (5, 7) + click(20, *at) + SHOW % (26, 28) + "30 sdlkey up down\n31 sdlkey up up\n" + SHOW % (36, 38) + "42 quit discard\n", song("gone", TUNE)).wait(120)
s["channels"][0]["plugin"] = was
o = out("gone")
n = notes(o)
check(len(n) == 2 and n[0] == TUNE and (96, 96, 65) in n[1] and (96, 65) in heads(o)[0], "missing plugin: its notes are shown and can be changed", n)

# --- many notes
BIG = [(i * 24, 24, 48 + i * 7 % 36) for i in range(5000)]
p = start("many", OPEN % (5, 7) + SHOW % (20, 22) + "24 sdlkey a down ctrl\n25 sdlkey a up ctrl\n28 sdlkey up down\n29 sdlkey up up\n34 notes\n36 sdlkey z down ctrl\n37 sdlkey z up ctrl\n42 notes\n46 quit discard\n", song("many", BIG))
p.wait(180)
n = notes(out("many"))
check(p.returncode == 0 and len(n) == 3 and n[0] == BIG and n[2] == BIG, "5,000 notes: shown, and one step back undoes the change of all", [len(x) for x in n])
check(len(n) == 3 and n[1] == [(t, l, q + 1) for t, l, q in BIG], "5,000 notes: all selected and moved up a semitone")

print("all checks passed" if not fails else "%d checks failed" % fails)
sys.exit(1 if fails else 0)
