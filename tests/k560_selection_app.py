#!/usr/bin/env python3
# Gridline - K-560 S0: the Score and the piano roll share one selection, in the app with a real pointer and keys.
#
# The hat channel has eight rack steps (key 60) and two notes (72 at tick 24, 76 at tick 120). In the piano roll's
# list the notes are the 2nd and the 5th; among the notes alone they are the 1st and 2nd. Checked, each in a run:
#   undo      Delete in the piano roll, undo: the note is selected again, and a second Delete removes it again
#   delete    a note selected in the piano roll, Delete in the Score: only it goes, one undo step, undo puts all back
#   drag      a head dragged in the Score: only its note moves, one undo step; it stays selected
#   past      dragged past other notes: it stays the selected one (Delete then removes it)
#   back      dragged away and back in one drag: the notes and steps are as they were
#   several   two selected notes move together
#   draw      a note drawn before others is the selected one
#   shown     every step and note has a head; looking changes nothing
#   rack      a rack step taken out before the selected note, by another way than the piano roll: the note stays selected
#   render    the selected note rendered with the source muted or replaced: only it changes, one undo step
#   partner   a collaborator's note between the delete and its undo, and one after it: the note is the selected one
#   beside    a note of a channel edited beside the hat selected too, and that channel's list changed by the assistant:
#             Delete takes the two selected notes only, and after an undo the same two again
#   copy      copy and paste: a copy of the selected note, nothing else;  send: moved to another channel, nothing else
#   ref       a note's reference to a range of the pattern selects the notes in it
#   python3 k560_selection_app.py <gridline-app> <test_song.gridline.json> <out dir>
import json, os, re, shutil, subprocess, sys

APP, DEMO, OUT = sys.argv[1:4]
fails = 0
STEPS = [(48 * k, 60) for k in range(8)]
NOTES = [(24, 72), (120, 76)]
ALL = sorted(STEPS + NOTES)


def check(ok, what, more=""):
    global fails
    print(("ok - " if ok else "FAIL: ") + what + ("" if ok else "\n   " + str(more)))
    fails += 0 if ok else 1


def song(path):
    d = json.load(open(DEMO))
    s = d.get("song", d)
    s["patterns"][0]["notes"]["22"] = [dict(start=t, length=24, pitch=p, velocity=100) for t, p in NOTES]
    json.dump(d, open(path, "w"))


def run(tag, script, score=True, extra=(), settings=None):
    out = os.path.join(OUT, tag)
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(os.path.join(out, "cfg", "home"))
    path = os.path.join(out, "song.gridline.json")
    song(path)
    with open(os.path.join(out, "in.txt"), "w") as f:
        f.write("3 toasts clear\n4 typing off\n" + ("5 layout open Score\n6 parts score clef treble\n" if score else "") + script)
    if settings:
        os.makedirs(os.path.join(out, "cfg", "gridline"), exist_ok=True)
        json.dump({"format": "gridline-settings", "values": settings}, open(os.path.join(out, "cfg", "gridline", "settings.json"), "w"))
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=os.path.join(out, "cfg"), HOME=os.path.join(out, "cfg", "home"), SDL_AUDIODRIVER="dummy", GRIDLINE_DEV_SCORE="1",
               GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_QUIET_WINDOWS="1")
    r = subprocess.run([APP, path, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "1440x900", "--edit", "0", "2", "--hide", "rack",
                        "--dev-input", os.path.join(out, "in.txt"), *extra], env=env, capture_output=True, text=True, timeout=180)
    with open(os.path.join(out, "run.log"), "w") as f:
        f.write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    if r.returncode != 0:
        print("FAIL: %s: gridline-app ended with %d" % (tag, r.returncode))
        sys.exit(1)
    return r.stdout


def notes(out):  # every "notes" answer: the sorted (start, pitch) list
    res = []
    for m in re.finditer(r"^notes frame \d+: .*\n((?:  note .*\n)*)", out, re.M):
        res.append(sorted((int(a), int(b)) for a, b in re.findall(r"note \d+ start (-?\d+) len \d+ pitch (\d+)", m.group(1))))
    return res


def rows(out):  # every "rackrow" answer: (steps on, undo position)
    return [(int(a), int(b)) for a, b in re.findall(r"rackrow frame \d+: (\d+) steps, undo (\d+)", out)]


def selected(out):
    return [int(n) for n in re.findall(r"^notes frame \d+: \d+ notes, (\d+) selected", out, re.M)]


def heads(out):  # (start, pitch, selected, x, y, staff space): a tied note's first head
    return [(int(a), int(b), int(c), float(d), float(e), float(sp)) for a, b, c, d, e, sp, at in
            re.findall(r"score head start (-?\d+) pitch (\d+) sel (\d) x ([-0-9.]+) y ([-0-9.]+) sp ([0-9.]+) at (-?\d+)", out) if a == at]


def places(out):  # tick -> x (the music is not spaced evenly)
    return {int(t): float(x) for t, x in re.findall(r"score place (\d+) x (\S+)", out)}


def place(tick):
    lo = max(t for t in PLACES if t <= max(0, tick))
    hi = min((t for t in PLACES if t > lo), default=lo)
    return PLACES[lo] + (PLACES[hi] - PLACES[lo]) * (max(0, tick) - lo) / max(1, hi - lo) if hi != lo else PLACES[lo]


os.makedirs(OUT, exist_ok=True)

out = run("shown", "12 parts score heads\n14 rackrow\n15 notes\n16 quit discard\n")
H = heads(out)
check(sorted((h[0], h[1]) for h in H) == ALL, "shown: the Score has a head for every rack step and note", [(h[0], h[1]) for h in H])
check(rows(out)[:1] and rows(out)[0][0] == 8 and notes(out)[0] == NOTES, "shown: looking at them changes nothing", out[-600:])
at = {(h[0], h[1]): h for h in H}
if any(n not in at for n in NOTES):
    print("FAIL: the two notes have no heads")
    sys.exit(1)
undo0 = rows(out)[0][1]
PLACES, sp = places(out), H[0][5]
step = sp / 2  # from a line to the next space


def pos(n, ticks=0, steps=0):
    h = at[n]
    return "%d %d" % (round(h[3] + place(n[0] + ticks) - place(n[0])), round(h[4] - steps * step))


def drag(n, ticks, steps, frame=20, stay=True):
    f = frame
    s = "%d move %s\n%d down 0\n" % (f, pos(n), f + 2)
    for k in (1, 2, 3, 4):
        s += "%d move %s\n" % (f + 2 + 2 * k, pos(n, ticks * k / 4, steps * k / 4))
    if not stay:
        s += "%d move %s\n%d move %s\n" % (f + 12, pos(n, ticks / 2, steps / 2), f + 14, pos(n))
    return s + "%d up 0\n" % (f + 16)


others = [n for n in ALL if n != (120, 76)]

# --- the piano roll and its undo
out = run("undo", "10 selnotes 4\n12 key delete\n15 notes\n17 undo\n20 rackrow\n21 notes\n23 key delete\n26 notes\n28 quit discard\n", score=False)
N, R = notes(out), rows(out)
check(N[0] == others, "undo: Delete in the piano roll removes the selected note", N[0])
check(R[0] == (8, undo0) and N[1] == NOTES, "undo: undo puts the steps and notes back", (R, N[1]))
check(selected(out)[1] == 1, "undo: and the note is selected again", selected(out))
check(N[2] == others, "undo: so Delete removes the same note again", N[2])

# --- the Score
out = run("delete", "10 selnotes 1\n12 move %s\n14 down 0\n15 up 0\n16 key delete\n19 notes\n20 rackrow\n22 undo\n24 rackrow\n25 notes\n27 quit discard\n" % pos((24, 72)))
N, R = notes(out), rows(out)
check(N[0] == [n for n in ALL if n != (24, 72)], "delete: Delete in the Score removes the selected note, nothing else", N[0])
check(R[0][1] == undo0 + 1, "delete: it is one undo step", R)
check(R[1] == (8, undo0) and N[1] == NOTES, "delete: undo puts the steps and notes back", (R, N[1]))

out = run("button", "10 selnotes 4\n12 focus Score\n14 key delete\n17 notes\n19 quit discard\n")
check(notes(out)[0] == others, "delete: a note selected in the piano roll and deleted in the Score is that note", notes(out)[0])

out = run("drag", drag((120, 76), 0, 3) + "40 notes\n41 rackrow\n43 undo\n45 rackrow\n46 notes\n48 quit discard\n")
N, R = notes(out), rows(out)
check(N[0] == sorted(others + [(120, 81)]), "drag: only the dragged note moves", N[0])
check(R[0][1] == undo0 + 1 and selected(out)[0] == 1, "drag: one undo step, the note stays selected", (R, selected(out)))
check(R[1] == (8, undo0) and N[1] == NOTES, "drag: undo puts the steps and notes back", (R, N[1]))

out = run("past", drag((24, 72), 192, 0) + "40 notes\n42 focus Score\n43 key delete\n46 notes\n48 quit discard\n")
N = notes(out)
left = [n for n in ALL if n != (24, 72)]
check(N[0] == sorted(left + [(216, 72)]), "past: dragged past other notes, only it moves", N[0])
check(N[1] == left, "past: and it is still the selected one: Delete removes it", N[1])

out = run("back", drag((120, 76), 96, 4, stay=False) + "40 notes\n41 rackrow\n43 quit discard\n")
check(notes(out)[0] == NOTES and rows(out)[0][0] == 8, "back: dragged away and back, the notes and steps are as they were", (notes(out)[0], rows(out)))

out = run("several", "10 selnotes 1,4\n" + drag((120, 76), 48, 2) + "40 notes\n42 quit discard\n")
check(notes(out)[0] == sorted(STEPS + [(72, 76), (168, 79)]), "several: the selected notes move together", notes(out)[0])

# (a sixteenth later than the first step's head, on the line of 72; with Alt, as a plain click lands on the beat)
h72 = at[(24, 72)]
h0 = at.get((0, 60), h72)
out = run("draw", "10 parts score tool draw\n11 mod alt 1\n12 move %d %d\n14 down 0\n15 up 0\n17 mod alt 0\n18 notes\n20 focus Score\n21 key delete\n24 notes\n26 quit discard\n" %
          (round(h0[3] + place(72) - place(0)), round(h72[4])))
N = notes(out)
check(N[0] == sorted(ALL + [(72, 72)]), "draw: a note is added between the others", N[0])
check(N[1] == ALL, "draw: and is the selected one: Delete removes it", N[1])

# --- the list changes under the selection: the rack's 1st step goes, by the assistant's tool (as a click in the rack does)
gone = "[0,0" + ",70,0" * 7 + "]"
out = run("rack", "10 selnotes 4\n13 mcp call set_steps {'pattern':1,'channel':3,'steps':%s}\n17 rackrow\n18 key delete\n21 notes\n23 quit discard\n" % gone, score=False)
check(rows(out)[0][0] == 7, "rack: a step is taken out of the rack", rows(out))
check(notes(out)[0] == [n for n in others if n != (0, 60)], "rack: the note stays the selected one: Delete removes it", notes(out)[0])

# --- render the selected note
for dest in ("oneshot", "replace"):
    out = run("render_" + dest, "10 selnotes 4\n12 rackrow\n13 render notes %s\n" % dest + "".join("%d render state\n" % f for f in range(60, 301, 60)) +
              "302 dump\n303 save \"%s\"\n305 undo\n309 save \"%s\"\n312 quit discard\n" % (os.path.join(OUT, dest + "_1.json"), os.path.join(OUT, dest + "_2.json")),
              score=False, settings={"render.lastOptions": "mute=1"})
    check(re.search(r"finished 1 last done", out), "render %s: the render lands" % dest, out[-800:])

    def hat(k):
        d = json.load(open(os.path.join(OUT, "%s_%d.json" % (dest, k))))
        p = d.get("song", d)["patterns"][0]
        return p["notes"].get("22", []), [v for v in p["steps"].get("22", []) if v]

    ns, st = hat(1)
    loud = sorted((n["start"], n.get("pitch", 60)) for n in ns if not n.get("muted"))
    check((loud if not st else sorted(loud + STEPS)) == others, "render %s: only the selected note leaves the source" % dest, (loud, st))
    ns, st = hat(2)
    check(sorted((n["start"], n["pitch"]) for n in ns) == NOTES and len(st) == 8, "render %s: one undo puts the notes and steps back" % dest, (ns, st))

# --- with a collaborator
demo = ("--show", "collab-cursors")
out = run("partner", "198 focus \"Piano roll\"\n200 selnotes 4\n203 key delete\n206 notes\n208 collab demo-note Hat 12 6 50\n225 undo\n230 notes\n232 collab demo-note Hat 18 6 50\n"
          "250 notes\n252 key delete\n256 notes\n258 quit discard\n", score=False, extra=demo)
N = notes(out)
check(N[0] == others, "partner: Delete removes the selected note", N[0])
check((120, 76) in N[1] and (12, 50) in N[1], "partner: undo brings it back beside the collaborator's note", N[1])
check(selected(out)[1] == 1 and selected(out)[2] == 1, "partner: it is selected again", selected(out))
check(N[3] == sorted(others + [(12, 50), (18, 50)]), "partner: Delete then removes it, not the collaborator's", N[3])



def saved(name, ch):  # the pattern's notes of a channel in a file the run saved
    d = json.load(open(os.path.join(OUT, name)))
    return sorted((n["start"], n.get("pitch", 60)) for n in d.get("song", d)["patterns"][0]["notes"].get(str(ch), []))


# --- a channel edited beside: Perc (row 7, id 27) with notes at 48 and 96; its note at 96 selected, then one put before them
two, one = os.path.join(OUT, "beside_1.json"), os.path.join(OUT, "beside_2.json")
out = run("beside", "8 mcp call set_notes {'pattern':1,'channel':8,'notes':[{'start':0.5,'length':0.25,'pitch':52},{'start':1,'length':0.25,'pitch':55}]}\n"
          "11 selnotes 4\n11 beside 7 1\n14 mcp call set_notes {'pattern':1,'channel':8,'mode':'add','notes':[{'start':0,'length':0.25,'pitch':50}]}\n"
          "18 key delete\n21 save \"%s\"\n23 undo\n26 key delete\n29 save \"%s\"\n32 quit discard\n" % (two, one), score=False)
for name, what in (("beside_1.json", "Delete takes the selected notes of both channels"), ("beside_2.json", "after an undo Delete takes the same two again")):
    check((saved(name, 22), saved(name, 27)) == (others, [(0, 50), (48, 52)]), "beside: " + what, (saved(name, 22), saved(name, 27)))

# --- copy and paste, and to another channel
f = os.path.join(OUT, "copy.json")
out = run("copy", "10 selnotes 4\n12 mod ctrl 1\n13 key c\n15 key v\n17 mod ctrl 0\n20 save \"%s\"\n22 undo\n25 rackrow\n26 notes\n28 quit discard\n" % f, score=False)
got = saved("copy.json", 22)
new = [n for n in got if n not in ALL]
check(len(got) == 11 and len(new) == 1 and new[0][1] == 76 and new[0][0] > 120, "copy: the paste adds a copy of the selected note, nothing else", got)
check(rows(out)[0] == (8, undo0) and notes(out)[0] == NOTES, "copy: one undo takes it away, the steps are steps again", (rows(out), notes(out)))
f = os.path.join(OUT, "send.json")
out = run("send", "10 selnotes 4\n12 move 241 94\n14 down 0\n15 up 0\n20 atitem \"Edit\"\n26 atitem \"Move notes to channel\"\n33 atitem \"Perc\"\n"
          "36 down 0\n37 up 0\n42 save \"%s\"\n44 undo\n47 rackrow\n48 notes\n50 quit discard\n" % f, score=False)
perc = saved("send.json", 27)
was = sorted((n["start"], n.get("pitch", 60)) for n in json.load(open(DEMO)).get("song", json.load(open(DEMO)))["patterns"][0]["notes"]["27"])
check((saved("send.json", 22), perc) == (others, sorted(was + [(120, 76)])), "send: only the selected note goes to the other channel", (saved("send.json", 22), perc))
check(rows(out)[0] == (8, undo0) and notes(out)[0] == NOTES, "send: one undo brings it back", (rows(out), notes(out)))

out = run("ref", "10 noteregion 100 140\n14 key delete\n17 notes\n19 quit discard\n", score=False)
check(notes(out)[0] == others, "ref: a reference to a range selects the notes in it", notes(out)[0])

print("%s" % ("all checks passed" if not fails else "%d checks failed" % fails))
sys.exit(1 if fails else 0)
