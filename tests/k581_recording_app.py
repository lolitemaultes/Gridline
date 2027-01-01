#!/usr/bin/env python3
# Gridline - K-581: recording for a locked playlist track, in the app: the take is on a free track, the locked track
# as it was, one undo step, and the notice names the locked track and the one the take is on:
#   midi      Song mode, typed keys, the channel's own track locked; and a take that runs into a clip further on
#   audio     two armed inputs, both for locked tracks (never a microphone: a file stands in for the device)
#   pad       notes and an input recorded over a pad whose clip is on a locked track
#   slot      an input recorded into a clip slot of a locked track
#   python3 k581_recording_app.py <gridline-app> <out dir> [case]
import json, math, os, re, shutil, struct, subprocess, sys, wave

APP, OUT = sys.argv[1:3]
ONLY = sys.argv[3] if len(sys.argv) > 3 else ""
HERE = os.path.dirname(os.path.abspath(__file__))
BAR = 384
fails = checks = 0


def check(ok, what, more=""):
    global fails, checks
    checks += 1
    print(("ok - " if ok else "FAIL: ") + what + ("" if ok else "\n   " + str(more)), flush=True)
    fails += 0 if ok else 1


def run(tag, edit, script, frames):
    out = os.path.join(OUT, tag)
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(os.path.join(out, "cfg", "gridline"))
    os.makedirs(os.path.join(out, "home"))
    s = json.load(open(os.path.join(HERE, "fixtures", "test_song.gridline.json")))
    edit(s)
    song = os.path.join(out, "song.gridline.json")
    json.dump(s, open(song, "w"))
    wav = os.path.join(out, "in.wav")
    with wave.open(wav, "wb") as w:
        w.setnchannels(2), w.setsampwidth(2), w.setframerate(44100)
        w.writeframes(b"".join(struct.pack("<hh", v, v) for v in (int(9000 * math.sin(i * 0.03)) for i in range(44100 * 3))))
    json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": "studio", "ui.menuStyle": "studio", "keys.profile": "studio"}},
              open(os.path.join(out, "cfg", "gridline", "settings.json"), "w"))
    with open(os.path.join(out, "in.txt"), "w") as f:
        f.write(script + "%d quit discard\n" % frames)
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=os.path.join(out, "cfg"), HOME=os.path.join(out, "home"), SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1",
               GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_TEST_INPUT=wav, CI="1")
    r = subprocess.run([APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x900", "--dev-input", os.path.join(out, "in.txt")],
                       env=env, capture_output=True, text=True, timeout=240)
    open(os.path.join(out, "run.log"), "w").write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    check(r.returncode == 0, tag + ": the app ends normally", r.stderr[-600:])
    return r.stdout


def dumps(log):
    v = []
    for p in re.split(r"dump frame \d+:", log)[1:]:
        undo = int(re.search(r"undo (\d+)", p).group(1))
        v.append((undo, {int(m[0]): (int(m[1]), m[2]) for m in re.findall(r"^  clip (\d+) kind \d track (\d+) (start \d+ len \d+ offset \d+ audioStart \S+ muted \d)", p, re.M)}))
    return v


def judge(tag, log, locked, says, new=1, passes=1):
    d = dumps(log)
    (u0, was), (u1, now) = d[0], d[1]
    made = {c: t for c, t in now.items() if c not in was}
    check(len(made) == new, "%s: %d new clip(s)" % (tag, new), made)
    check(all(now.get(c) == t for c, t in was.items()), tag + ": every clip that was there stays as it was", (was, now))
    tracks = [t for t, _ in made.values()]
    check(tracks and not set(tracks) & set(locked) and len(set(tracks)) == len(tracks), tag + ": on free tracks, one each", made)
    check(u1 == u0 + passes, tag + (": one undo step" if passes == 1 else ": one undo step for each pass"), (u0, u1))
    if len(d) > 2:
        check(d[2][1] == was, tag + ": one undo takes it back", d[2])
    toast = re.findall(r"^  toast (\w+): (.*)$", log, re.M)
    want = [says % (t + 1) if "%d" in says else says for t in tracks]
    check(want and any(all(w in text for w in want) for _, text in toast) or want and all(any(w in text for _, text in toast) for w in want), tag + ": the notice names both tracks", (want, toast))
    return made


def lock(s, *tracks):
    for t in tracks:
        s["tracks"][t]["locked"] = True


def midi_song(s):  # the selected channel's own track is track 1 ("Drums" here), locked
    s["tempo"] = 240
    s["tracks"][0].update(mode=2, channel=s["channels"][0]["id"], name="Lead", locked=True)


def main():
    os.makedirs(OUT, exist_ok=True)
    play = "6 dump\n8 playmode song\n9 typing on\n10 recopt arm 1\n12 recopt play\n"
    every = "".join("%d toasts list\n" % f for f in range(71, 100))  # (each frame after the stop: a slow machine's frames outlive a notice)
    if ONLY in "midi":
        log = run("midi", midi_song, play + "30 sdlkey z down\n40 sdlkey z up\n60 recopt stop\n" + "".join("%d toasts list\n" % f for f in range(61, 71)) + "70 dump\n72 toasts list\n74 palette run cmd:edit.undo\n80 dump\n", 82)
        judge("midi", log, [0], "Lead is locked: the recording went to ")
    if ONLY in "audio":
        def two(s):
            lock(s, 0, 1)
            s["tracks"][0]["name"], s["tracks"][1]["name"] = "Vocals", "Guitar"
            for m in s["mixer"][1:3]:
                m.update(input=0, inputStereo=True, armed=True)
        log = run("audio", two, play + "70 recopt stop\n" + every + "100 dump\n102 toasts list\n", 106)
        made = judge("audio", log, [0, 1], " is locked: the recording went to ", 2)
    if ONLY in "pad":
        def grid(s):
            s.update(live=dict(areaEnd=3072, view="grid"))
            s["version"] = 10
            s["tempo"] = 240
            lock(s, 0)
            s["tracks"][0]["name"] = "Drums"
        first = json.load(open(os.path.join(HERE, "fixtures", "test_song.gridline.json")))["playlist"][0]["id"]
        waits = "".join("%d waitfor never 0.3\n%d toasts list\n%d toasts list\n%d toasts list\n" % tuple(40 + 4 * k + j for j in range(4)) for k in range(8))  # (every frame: a slow machine's wait outlives a notice)
        log = run("pad", grid, "6 dump\n8 openwin Live pads\n10 playmode song\n26 pads rec %d\n28 toasts list\n29 pads dump\n30 waitfor never 0.6\n31 pads note on 72 100\n31 pads dump\n32 stall 2600\n33 waitfor pads-held-round 30\n33 toasts list\n34 pads note off 72\n34 pads dump\n35 toasts list\n36 toasts list\n%s"
                  "72 pads dump\n74 pads rec %d\n75 toasts list\n78 dump\n" % (first, waits, first), 82)
        # the note is held for more than two rounds of the one-second loop while the screen stands still (stall), then until a round
        # has ended: the first makes the clip, each of the next is a layer of it, as many as the pass counter says
        layers = re.findall(r"^  layers clip (\d+) count (\d+)", log, re.M)
        n = int(layers[-1][1]) if layers else 0
        check(n > 0, "pad: the next passes are layers of the new clip", layers)
        passes = [int(p) for p in re.findall(r"^pads rec frame (?:31|34): .* pass (-?\d+) held", log, re.M)]
        check(len(passes) == 2 and n == passes[1] - passes[0], "pad: a layer for every round the note was held in", (n, passes))
        made = judge("pad", log, [0], "Drums is locked: the recording went to ", 1, n + 1)
        check(set(int(c) for c, _ in layers) == set(made), "pad: of that clip alone", (layers, made))
        check(len(set(re.findall(r"^  toast info: (Drums is locked.*)$", log, re.M))) == 1, "pad: one notice for all passes")
        rec = re.findall(r"origin (-?\d+) len (\d+) .* into (\d+) from (-?\d+)", log)[-1]
        check(int(rec[2]) in made and int(rec[3]) >= 0 and (int(rec[3]) - int(rec[0])) % int(rec[1]) == 0, "pad: the new clip plays along, in time with the pad", rec)
        marks = re.findall(r" mark (-?\d+)\.(-?\d+)", log)
        check(marks == [("1", "0")] * 4, "pad: the red mark is on the free slot from the start, then on the new clip there", marks)
        check("becomes a layer" not in log, "pad: does not promise layers on a locked track")
    if ONLY in "slot":
        def slot(s):
            s.update(live=dict(areaEnd=3072, view="grid"))
            s["version"] = 10
            s["mixer"][9].update(input=0, inputStereo=True, armed=True, name="Vocals")
            s["tracks"][3].update(name="Vocals", mode=1, mixer=s["mixer"][9]["id"], locked=True)
        log = run("slot", slot, "6 dump\n8 openwin Live pads\n10 playmode song\n26 pads rec 3 1\n70 pads rec 3 stop\n" + every + "100 dump\n102 toasts list\n", 106)
        made = judge("slot", log, [3], "Vocals is locked: the recording went to ")
        check(all(int(re.match(r"start (\d+)", c).group(1)) == 4 * BAR for _, c in made.values()),
              "slot: in the same scene's slot of that track", made)
    if ONLY in "slotmidi":
        def slotmidi(s):
            s.update(live=dict(areaEnd=3072, view="grid"))
            s["version"] = 10
            s["tracks"][4].update(name="Lead", mode=2, channel=s["channels"][0]["id"], locked=True)
        log = run("slotmidi", slotmidi, "6 dump\n8 openwin Live pads\n10 playmode song\n14 pads arm 4\n26 pads rec 4 2\n" + "".join("%d toasts list\n" % f for f in range(26, 43)) + "43 dump\n", 46)  # (every frame: a slow machine's frames outlive a notice)
        d = dumps(log)
        check(d[0] == d[1], "slotmidi: not started, nothing changed", d)
        check("toast warning: This track is locked: Lead" in log, "slotmidi: says that the track is locked", re.findall(r"^  toast .*$", log, re.M))
    print("%d checks, %d failed" % (checks, fails))
    sys.exit(1 if fails else 0)


main()
