#!/usr/bin/env python3
# Gridline - K-581: every clip command and every clip menu row, on a locked playlist track, in the app.
#
# One song: a track with audio, pattern and automation clips that every tool has something to do on (silence at the
# ends, a loop start, two passes, a stretch, a warp marker). Each command the palette lists for the playlist and each
# row of the three clip menus runs once on the free track and once on the locked one, each in a run of its own, and
# the song is compared before and after:
#   guard     on the locked track no command and no row changes the track's clips
#   quiet     nothing else in the song changes either, except by the commands and rows named in ALLOWED
#   added     the ones in ADDS add clips on unlocked tracks and change nothing else
#   rows      a row that changes the clips while the track is free is off while it is locked
#   said      a command that would have changed the clips says that the track is locked
#   window    the Audio clip window's buttons do nothing to a locked clip
#   closed    a greyed submenu of a locked clip does not open, by pointing, clicking or the keyboard
#   clean     no run makes ImGui report an error (its red box shows in the user's window too)
# A new command or row is walked without being named here.
#   python3 k581_locked_walk_app.py <gridline-app> <out dir> [filter]
import concurrent.futures as cf, json, math, os, re, shutil, struct, subprocess, sys, wave

APP, OUT = sys.argv[1:3]
ARG = sys.argv[3] if len(sys.argv) > 3 else ""
PART = ARG[5:] if ARG.startswith("part:") else ""  # part:commands | audio | pattern | auto | window: one test each (some 630 starts of the app in all)
ONLY = "" if PART else ARG  # or only the steps with this in their name


def part(name):
    return PART in ("", name)

PPQ, BAR = 96, 384
AUDIO, AUDIO2, PATTERN, PATTERN2, AUTO, AUTO2 = 901, 902, 903, 904, 905, 906
fails = checks = 0
IMGUI = {}  # ImGui's own errors: the first run that made each


def check(ok, what, more=""):
    global fails, checks
    checks += 1
    print(("ok - " if ok else "FAIL: ") + what + ("" if ok else "\n   " + str(more)), flush=True)
    fails += 0 if ok else 1


# May change the song while the track is locked, and why.
ALLOWED = {
    "cmd:playlist.marker": "a marker, not a clip",
    "cmd:playlist.loopMarkers": "a marker",
    "cmd:playlist.meterChange": "a marker",
    "cmd:playlist.moveTrackUp": "the track moves with its clips",
    "cmd:playlist.moveTrackDown": "the track moves with its clips",
    "cmd:track.mute": "the track, not its clips",
    "cmd:track.solo": "the track, not its clips",
    "cmd:track.delete": "the track itself",
    "menu:Tools/Macros/Lock every playlist track": "the locks",
    "menu:Tools/Macros/Unlock every playlist track": "the locks",
    "cmd:track.newAudio": "a new track",
    "cmd:track.newMidi": "a new track",
    "menu:Tools/Clean up/Delete unused patterns": "patterns with no clip",
    "menu:Tools/Clean up/Trim unused mixer tracks": "mixer tracks with nothing in them",
    "Pattern colour": "the pattern, which stays free to edit",
    "Take its groove as the song's swing": "the song's swing",
}
# These add audio clips on tracks that are not locked, each with its own new audio channel, and nothing else (added_only).
ADDS = ("cmd:playlist.consolidateTime", "As an audio clip", "menu:Tools/Freeze and hibernate/Render selected channels to audio clips")
RENDERS = ADDS[1:]  # a background job each (the first renders at once)
LOCKED = 1  # the only locked track of the song (song())
# The track itself moves or goes, and its clips with it.
STRAIGHT = (828, 690)  # the Fades card's fade in shape in the Audio clip window
TRACK = ("cmd:playlist.moveTrackUp", "cmd:playlist.moveTrackDown", "cmd:track.delete", "menu:Tools/Macros/Unlock every playlist track")
# Never run: they open the system's own file dialog.
SKIP = ("menu:File/",)


def song(kind, locked, path):
    """The song with the `kind` clip where the pointer goes (track 2, bar 3)."""
    wav = os.path.join(os.path.dirname(path), "tone.wav")
    with wave.open(wav, "wb") as w:  # 4 s: half a second of silence, plucks on the beat, half a second of silence
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(44100)
        v = []
        for i in range(4 * 44100):
            t = i / 44100
            on = 0.5 <= t < 3.5 and not 1.6 < t < 2.0
            u = (t - 0.5) % 0.5
            v.append(int(14000 * math.exp(-u * 7) * math.sin(2 * math.pi * 220 * t)) if on else 0)
        w.writeframes(struct.pack("<%dh" % len(v), *v))
    at = {"audio": 0, "pattern": 1, "auto": 2}[kind]
    slot = [(2 * BAR), (8 * BAR), (12 * BAR)]
    order = [slot[(k - at) % 3] for k in range(3)]
    clips = [
        dict(id=AUDIO, kind="audio", source=40, track=1, start=order[0], length=BAR * 3 // 2, stretch=1.25, gain=0.5, audioEnd=4.0, loop=True, offset=24),
        dict(id=AUDIO2, kind="audio", source=40, track=1, start=order[0] + 2 * BAR, length=BAR, audioEnd=4.0),
        dict(id=PATTERN, pattern=19, track=1, start=order[1], length=2 * BAR, loop=True, offset=48),
        dict(id=PATTERN2, pattern=19, track=1, start=order[1] + 2 * BAR, length=BAR),
        dict(id=AUTO, kind="automation", source=50, track=1, start=order[2], length=2 * BAR, loop=True, offset=48),
        dict(id=AUTO2, kind="automation", source=50, track=1, start=order[2] + 2 * BAR, length=BAR),
    ]
    base = json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "fixtures", "test_song.gridline.json")))
    s = dict(base, nextId=NEXT_ID, tempo=120, playlist=clips, markers=[dict(name="", pos=0, timeSigNum=3, timeSigDen=4), dict(name="", pos=288, timeSigNum=4, timeSigDen=4)])
    s["channels"] = base["channels"] + [dict(base["channels"][0], id=40, name="Tone", plugin={"type": "gl.sampler", "data": wav})]
    s["automations"] = [dict(id=50, name="Tone volume", owner=40, index=0, loop=0, points=[dict(pos=0, value=0.2), dict(pos=BAR, value=0.8, tension=0.4)])]
    s["tracks"][1]["locked"] = locked
    json.dump(s, open(path, "w"))


def run(tag, kind, locked, script, end):
    out = os.path.join(OUT, re.sub(r"\W+", "_", tag)[:90] + ("_locked" if locked else "_free"))
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(os.path.join(out, "gridline"))
    os.makedirs(os.path.join(out, "home"))
    path = os.path.join(out, "song.gridline.json")
    song(kind, locked, path)
    json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": "studio", "ui.menuStyle": "studio", "keys.profile": "studio"}},
              open(os.path.join(out, "gridline", "settings.json"), "w"))
    with open(os.path.join(out, "in.txt"), "w") as f:
        # The notices are read all along: they go by the clock, which on a loaded machine is over before the last frame.
        f.write("4 toasts clear\n10 songsum\n" + script + "".join("%d toasts list\n" % k for k in range(12, end, 2)) + "%d songsum\n%d toasts list\n%d quit discard\n" % (end, end, end + 2))
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=out, HOME=os.path.join(out, "home"), SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1",
               GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_QUIET_WINDOWS="1", CI="1")
    r = subprocess.run([APP, path, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x900", "--hide", "rack",
                        "--frames", str(end + 6), "--dev-input", os.path.join(out, "in.txt")], env=env, capture_output=True, text=True, timeout=180)
    open(os.path.join(out, "run.log"), "w").write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    for line in re.findall(r"\[imgui-error\] (In window.*)", r.stdout + r.stderr):
        IMGUI.setdefault(line, tag + (", locked" if locked else ", free"))
    return r.returncode, r.stdout


def sums(log):
    return re.findall(r"songsum frame \d+: locked (\d+) clips (\w+) song (\w+)", log)


def clip_state(log):
    """The track's own clips: every field, from the dumps before and after."""
    parts = re.split(r"dump frame \d+:", log)[1:]
    return [sorted(re.sub(r" sel \d", "", l) for l in p.splitlines() if re.match(r"  clip \d+ kind \d track 1 ", l)) for p in parts]


def added_only(what, log):
    """Every clip that was there is unchanged, each new one is on a track that is not locked, and only their channels came with them."""
    clips, counts = [], []
    for p in re.split(r"dump frame \d+:", log)[1:]:
        clips.append({m[1]: re.sub(r" sel \d", "", l) for l in p.splitlines() for m in [re.match(r"  clip (\d+) kind \d track \d+ ", l)] if m})
        counts.append(tuple(int(n) for n in re.search(r"tracks (\d+), channels (\d+), automations (\d+)", p).groups()))
    was, now = clips[0], clips[-1]
    new = [now[i] for i in now if i not in was]
    check(was and all(now.get(i) == was[i] for i in was), what + ": every clip that was there is unchanged", (was, now))
    check(new, what + ": adds a clip (%d)" % len(new), now)
    on = [re.match(r"  clip \d+ kind (\d) track (\d+) .* source (\d+) ", l).groups() for l in new]
    check(all(int(t) != LOCKED for _, t, _ in on), what + ": the new clip is on a track that is not locked (track %s)" % ", ".join(str(int(t) + 1) for _, t, _ in on), new)
    check(all(k == "1" and int(c) >= NEXT_ID for k, _, c in on) and len({c for _, _, c in on}) == len(on),
          what + ": the new clip plays a new audio channel of its own", new)
    check(counts[-1] == (counts[0][0], counts[0][1] + len(new), counts[0][2]), what + ": no other track, channel or automation comes or goes", counts)


NEXT_ID = 1000  # the song's first free id: anything new is this or more
POINT = {}
SEL = {"audio": (AUDIO, AUDIO2), "pattern": (PATTERN, PATTERN2), "auto": (AUTO, AUTO2)}


def menu(kind, path):
    s = "11 dump\n12 timerange 0 0 %d\n13 clipsel %d %d\n16 move %d %d\n20 down 1\n21 up 1\n" % ((2 * BAR + 200,) + SEL[kind] + POINT["xy"])
    f = 27
    for p in path:
        s += '%d atitem "%s"\n' % (f, p)
        f += 7
    return s, f


def rows(log, frame):
    v = []
    for f, state, label in re.findall(r'popuprow frame (\d+) (on|off) "(.*)"', log):
        if int(f) == frame:
            v.append((label, state == "on"))
    return v


def discover(kind, locked):
    """Every leaf row of the clip's menu: {(path): on}. A submenu is opened by pointing at it."""
    found, queue, seen = {}, [()], set()
    while queue:
        batch, queue = queue, []
        with cf.ThreadPoolExecutor(JOBS) as ex:
            jobs = []
            for path in batch:
                s, f = menu(kind, path)
                jobs.append((path, f, ex.submit(run, "find " + kind + " " + " ".join(path), kind, locked, s + "%d popuprows\n" % f, f + 2)))
            for path, f, j in jobs:
                rc, log = j.result()
                now = rows(log, f)
                above = seen_rows.get((kind, locked, path[:-1]), []) if path else []
                new = now[:] if not path else [r for r in now if r not in above]
                seen_rows[(kind, locked, path)] = now
                if path:
                    if new:
                        found.pop(path, None)
                for label, on in new:
                    p = path + (label,)
                    if p in seen:
                        continue
                    seen.add(p)
                    found[p] = on
                    if on and len(p) < 4:
                        queue.append(p)
    return found


seen_rows = {}
JOBS = max(2, min(4, (os.cpu_count() or 2) - 1))


def rendered(key, frame):
    """The rows that render in the background: the script goes on once the render is in the song, however busy the machine is."""
    return "%d waitfor render-to-audio 60\n" % frame if key in RENDERS else ""


def act(kind, locked, path):
    s, f = menu(kind, path)
    s += "%d down 0\n%d up 0\n%s%d dump\n" % (f - 1, f, rendered(path[-1], f + 2), f + 12)
    return run("row " + kind + " " + " ".join(path), kind, locked, s, f + 12)


def command(locked, cid):  # with every clip of the track selected, and a time selection over the first one
    s = "11 dump\n12 timerange %d %d %d\n13 clipsel %s\n18 palette run \"%s\"\n%s34 dump\n" % (
        2 * BAR + 96, 3 * BAR, 2 * BAR + 200, " ".join(str(c) for k in SEL for c in SEL[k]), cid, rendered(cid, 24))
    return run("cmd " + cid, "audio", locked, s, 34)


def judge(what, key, free, held):
    """free / held: (exit code, log) of the free and the locked run."""
    if free[0] or held[0]:
        return check(False, what + ": the app ends normally", (free[0], held[0]))
    a, b = clip_state(held[1])[:1], clip_state(held[1])[-1:]
    ha, hb = sums(held[1])[0], sums(held[1])[-1]
    fa, fb = clip_state(free[1])[0], clip_state(free[1])[-1]
    acts = fa != fb or sums(free[1])[0][2] != sums(free[1])[-1][2]
    own = ALLOWED.get(key)
    if key in TRACK:
        return check(True, what + ": allowed (" + own + ")")
    check(a == b and ha[:2] == hb[:2], what + ": a locked track's clips stay", held[1][-1500:])
    if key in ADDS:
        added_only(what, held[1])
    elif not own:
        check(ha[2] == hb[2], what + ": the rest of the song stays too", (ha, hb))
    return acts, fa != fb, "This track is locked: " in held[1]


def palette_commands():
    rc, log = run("palette", "audio", False, "11 clipsel %d\n12 timerange %d %d\n14 palette open\n20 palette dump\n" % (AUDIO, 2 * BAR, 3 * BAR), 24)
    cmds = []
    for kindname, rid, cid, on, label, _, path in re.findall(r"^ROW\t(\w+)\t([^\t]*)\t([^\t]*)\t(\d)\t([^\t]*)\t([^\t]*)\t([^\t]*)", log, re.M):
        if kindname != "command" or on != "1" or rid.startswith(SKIP):
            continue
        if rid.startswith(("cmd:playlist.", "cmd:track.")) or path.startswith(("Edit", "Playlist", "Tools > Clean up", "Tools > Macros")) or "clip" in label.lower():
            cmds.append(rid)
    cmds = sorted(set(c for c in cmds if ONLY in c))
    check(ONLY or len(cmds) > 60, "the palette lists the playlist's commands (%d)" % len(cmds), log[-500:])
    return cmds


WANT = {"": 60, "commands": 15, "audio": 20, "pattern": 5, "auto": 3, "window": 6}  # a walk that finds nothing to press proves nothing


def main():
    # where the clip under test is: the first clip's own place on the canvas
    POINT["xy"] = (592, 226)  # (the arrow in its title)
    acted = 0
    # ---- commands
    cmds = []
    if part("commands"):
        cmds = palette_commands()
    with cf.ThreadPoolExecutor(JOBS) as ex:
        jobs = [(c, ex.submit(command, False, c), ex.submit(command, True, c)) for c in cmds]
        for c, f, h in jobs:
            r = judge("command " + c, c, f.result(), h.result())
            if isinstance(r, tuple) and r[1]:
                acted += 1
                check(r[2], "command %s: says that the track is locked" % c)
    # ---- menu rows
    for kind in filter(part, ("audio", "pattern", "auto")):
        free, held = discover(kind, False), discover(kind, True)
        want = 30 if kind == "audio" else 15 if kind == "pattern" else 6
        check(len(free) >= want, "the %s clip's menu has its rows (%d)" % (kind, len(free)), list(free))
        subs = sorted({p[:k] for p in free for k in range(1, len(p))} & {p for p, on in held.items() if not on})
        with cf.ThreadPoolExecutor(JOBS) as ex:
            jobs = []
            for p in subs if not ONLY else []:
                s, f = menu(kind, p)
                s += "%d popuprows\n%d down 0\n%d up 0\n%d popuprows\n%d key right\n%d key enter\n%d popuprows\n" % tuple(f + k for k in (0, 1, 2, 8, 9, 13, 19))
                jobs.append((p, f, ex.submit(run, "sub " + kind + " " + " ".join(p), kind, True, s, f + 21)))
            for p, f, j in jobs:
                rc, log = j.result()
                above = {r[0] for r in seen_rows[(kind, True, p[:-1])]}
                got = [[r[0] for r in rows(log, f + k) if r[0] not in above] for k in (0, 8, 19)]
                check(rc == 0 and rows(log, f) and not any(got), "%s menu, %s: a greyed submenu stays shut (pointed at, clicked, keys)" % (kind, " > ".join(p)), got)
        paths = [p for p, on in free.items() if on and ONLY in " > ".join(p)]
        with cf.ThreadPoolExecutor(JOBS) as ex:
            jobs = [(p, ex.submit(act, kind, False, p), ex.submit(act, kind, True, p) if held.get(p) else None) for p in paths]
            for p, f, h in jobs:
                name = "%s menu, %s" % (kind, " > ".join(p))
                rc, log = f.result()
                st = clip_state(log)
                if h is None:
                    if len(st) > 1 and st[0] != st[-1]:
                        acted += 1
                    continue
                r = judge(name, p[0] if p[0] in ALLOWED else p[-1], (rc, log), h.result())
                if isinstance(r, tuple) and r[1]:
                    check(False, name + ": off while the track is locked")
    # ---- the Audio clip window's buttons
    for label in ("Normalize gain", "Reverse", "Mute", "Loop", "Straight", "Auto crossfade", "Follow tempo", "Fit to tempo", "Half", "Twice", "Original", "Add at transients", "Clear"):
        if ONLY not in label or not part("window"):
            continue
        got = []
        for locked in (False, True):
            tab = 1 if label in ("Follow tempo", "Fit to tempo", "Half", "Twice", "Original", "Add at transients", "Clear") else 0
            s = '11 dump\n12 clipeditor open %d\n18 clipeditor tab %d\n26 atitem "%s"\n30 down 0\n31 up 0\n42 dump\n' % (AUDIO, tab, label)
            if label == "Straight":  # (a segment has no name of its own: the fade in's)
                s = s.replace('atitem "Straight"', "move %d %d" % STRAIGHT)
            got.append(run("win " + label, "audio", locked, s, 42))
        check("not shown" not in got[0][1] + got[1][1], "window, %s: is there" % label)
        r = judge("window, " + label, label, *got)
        acted += 1 if isinstance(r, tuple) and r[1] else 0
    # ---- its Edit audio menu: greyed groups stay shut
    if part("window") and not ONLY:
        s = "11 dump\n12 clipeditor open %d\n18 clipeditor tab 0\n24 clipeditor editmenu\n32 popuprows\n" % AUDIO
        groups = [r[0] for r in rows(run("edit audio", "audio", True, s, 36)[1], 32)]
        for g in ("Cut and silence", "Level and fades", "Repair", "Time and pitch", "Effects", "Stereo"):
            rc, log = run("edit audio " + g, "audio", True, s + '34 atitem "%s"\n42 popuprows\n44 down 0\n45 up 0\n52 popuprows\n' % g, 56)
            got = [r[0] for k in (42, 52) for r in rows(log, k) if r[0] not in groups]
            check(rc == 0 and g in groups and rows(log, 42) and rows(log, 52) and not got, "Edit audio, %s: a greyed submenu stays shut" % g, (groups, got))
    # ---- the tools on its large waveform: (tool, from, to)
    for label, tool, frm, to in (("gain line", 0, (500, 307), (500, 350)), ("clip end", 0, (1109, 420), (1000, 420)), ("warp tool", 1, (500, 420), (540, 420)), ("slip tool", 2, (500, 420), (420, 420)),
                                 ("fade tool", 3, (300, 420), (100, 420)), ("slice tool", 4, (500, 420), (500, 420)), ("pencil tool", 5, (500, 420), (500, 380))):
        if ONLY not in label or not part("window"):
            continue
        got = []
        for locked in (False, True):
            s = '11 dump\n12 clipeditor open %d\n18 clipeditor tab 0\n19 clipeditor tool %d\n26 move %d %d\n30 down 0\n34 move %d %d\n38 up 0\n46 dump\n' % ((AUDIO, tool) + frm + to)
            got.append(run("wave " + label, "audio", locked, s, 46))
        r = judge("waveform, " + label, label, *got)
        check(isinstance(r, tuple) and r[0], "waveform, %s: changes a free track's clip" % label)
        acted += 1 if isinstance(r, tuple) and r[1] else 0
    check(ONLY or acted >= WANT[PART], "the walk has something to do: %d of its steps change the clips of a free track" % acted)
    check(not IMGUI, "no ImGui error in any run", "\n   ".join("%s (%s)" % e for e in IMGUI.items()))
    print("%d checks, %d failed" % (checks, fails))
    sys.exit(1 if fails else 0)


main()
