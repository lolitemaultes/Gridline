#!/usr/bin/env python3
# Gridline - K-581: a command that chooses the track for its new clip passes over the locked ones, in the app.
#
# One song: a pattern clip and an audio clip on track 1, tracks 2 and 3 empty and locked. Each command of the table runs
# with the two tracks locked and then with them free:
#   placed    its new clip is there, on a track that is not locked, and no notice says that a track is locked
#   first     with no locks it goes where it always went, on track 2
#   stays     every clip of the song before is as it was
# "Replace the pattern's clips" leaves the clips of a locked track and says so. Split stems puts its new tracks under the
# clip's; a locked track further down moves with its clips, and in a song with every track in use the stems pass over it.
# A command that writes a clip is added to COMMANDS.
#   python3 k581_new_clip_app.py <gridline-app> <gridline_tests_stems> <gridline_tests_seltmann> <gridline_fake_media_tool> <out dir>
import json, os, re, shutil, struct, subprocess, sys, wave

APP, STEMS, SELTMANN, MEDIA, OUT = sys.argv[1:6]
BAR, TRACKS = 384, 500  # (kMaxPlaylistTracks)
fails = 0


def check(ok, what, more=""):
    global fails
    print(("ok - " if ok else "FAIL: ") + what + ("" if ok else "\n   " + str(more)), flush=True)
    fails += 0 if ok else 1


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
TONE, BREAK, TINY = (os.path.join(OUT, n) for n in ("Tone.wav", "Break 96.wav", "tiny.th"))
with wave.open(TONE, "wb") as w:  # 2 s of clicks
    w.setnchannels(1), w.setsampwidth(2), w.setframerate(44100)
    w.writeframes(b"".join(struct.pack("<h", 9000 if i % 11025 < 40 else 0) for i in range(88200)))
for cmd in ([STEMS, "--write-tiny", TINY], [SELTMANN, "writeloop", BREAK]):
    if subprocess.run(cmd, capture_output=True).returncode:
        print("FAIL: " + " ".join(cmd))
        sys.exit(1)


def run(tag, script, locked=(), clips=None, tracks=8, args=()):
    out = os.path.join(OUT, tag)
    os.makedirs(os.path.join(out, "gridline"))
    os.makedirs(os.path.join(out, "home"))
    d = json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "fixtures", "test_song.gridline.json")))
    s = d.get("song", d)
    s["nextId"] = 1000
    s["channels"].append(dict(s["channels"][0], id=40, name="Tone", plugin={"type": "gl.sampler", "data": TONE}))
    s["playlist"] = clips or [dict(id=901, pattern=19, track=0, start=0, length=BAR), dict(id=902, kind="audio", source=40, track=0, start=BAR, length=BAR)]
    s["tracks"] = [dict(s["tracks"][0], locked=t in locked) for t in range(tracks)]
    path = os.path.join(out, "song.gridline.json")
    json.dump(d, open(path, "w"))
    json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": "studio", "ui.menuStyle": "studio", "keys.profile": "studio"}},
              open(os.path.join(out, "gridline", "settings.json"), "w"))
    end = max(int(l.split()[0]) for l in script.strip().split("\n"))
    # The notices are read all along: they go by the clock, not by frames.
    toasts = "".join("%d toasts list\n" % k for k in range(12, end + 10, 2))
    open(os.path.join(out, "in.txt"), "w").write("4 toasts clear\n8 dump\n" + script.replace("@OUT@", out) + "%d dump\n" % (end + 10) + toasts + "%d quit discard\n" % (end + 12))
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=out, HOME=os.path.join(out, "home"), SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all",
               GRIDLINE_QUIET_WINDOWS="1", CI="1", GRIDLINE_YTDLP=MEDIA, GRIDLINE_FFMPEG=MEDIA, GL_FAKE_SCENARIO="ok", GRIDLINE_SELTMANN_DEMO=BREAK, GRIDLINE_SELTMANN_TRACE="1", GRIDLINE_STEMS_TEST_MODEL=TINY, GRIDLINE_STEMS_TRACE="1", GRIDLINE_STEM_MODELS=os.path.join(out, "models"))
    r = subprocess.run([APP, path, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x900", "--dev-input", os.path.join(out, "in.txt")] + list(args),
                       env=env, capture_output=True, text=True, timeout=300)
    open(os.path.join(out, "run.log"), "w").write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    dumps = [{int(m[0]): (int(m[1]), m[2]) for m in re.findall(r"^  clip (\d+) kind \d track (\d+) (.*?)(?: sel \d.*)?$", p, re.M)} for p in re.split(r"dump frame \d+:", r.stdout)[1:]]
    if r.returncode or len(dumps) < 2:
        print("FAIL: %s: gridline-app ended with %d" % (tag, r.returncode))
        sys.exit(1)
    return dumps[0], dumps[-1], r.stdout


SEL = ["--show", "playlist"]
COMMANDS = {  # name: (script, arguments)
    "audio import": ('12 newclip import "%s"\n' % TONE, SEL),
    "browser, add to the playlist": ('12 newclip playlist "%s"\n' % TONE, SEL),
    "import from a link": ("12 urlimport open\n13 urlimport url https://example.com/watch?v=k581\n14 urlimport fetch\n15 waitfor urlimport-preview 60\n"
                           "18 urlimport import\n19 waitfor urlimport-done 60\n", SEL),  # (a stand-in downloads: no network)
    "automation clip": ("12 newclip automation 20\n", SEL),
    "render to a clip": ("12 render pattern audioclip\n14 waitfor render-to-audio 60\n", SEL),
    "Loupe, send to the playlist": ("12 loupe sendclip 902\n40 loupe sendback\n", SEL),
    "drum pattern, send to the project": ("12 waitfor seltmann-ready 60\n14 newclip sequence\n", ["--plugin", "gl.seltmann"]),
}
for name, (script, args) in COMMANDS.items():
    tag = re.sub(r"\W+", "_", name)
    a, b, log = run(tag + "_locked", script, (1, 2), args=args)
    new = {k: v for k, v in b.items() if k not in a}
    check(new and all(t not in (1, 2) for t, _ in new.values()), name + ": its clip is there, on a track that is not locked", (new, re.findall(r"  toast .*", log)))
    check("rack is locked" not in log, name + ": and nothing was refused", re.findall(r"  toast .*", log))
    check(all(b.get(k) == v for k, v in a.items()), name + ": the clips before stay", (a, b))
    a, b, log = run(tag + "_free", script, args=args)
    new = [v[0] for k, v in b.items() if k not in a]
    check(new == [1], name + ": without locks on track 2, as before", new)

# --- the pattern's clips replaced by its render
three = [dict(id=901 + i, pattern=19, track=t, start=0, length=BAR) for i, t in enumerate((0, 1, 3))]
script = '12 newclip replace "@OUT@"\n14 waitfor render-finished 60\n'
a, b, log = run("replace_locked", script, (1,), three)
check(902 in b and 901 not in b and 903 not in b and b[902] == a[902], "replace: the clip on the locked track stays, the others are replaced", (a, b))
check(sorted(v[0] for k, v in b.items() if k not in a) == [0, 3], "replace: the render is where they were", b)
check("This track is locked: " in log, "replace: and the notice names the locked track")
a, b, log = run("replace_free", script, (), three)
check(not set(a) & set(b) and sorted(v[0] for v in b.values()) == [0, 1, 3], "replace: without locks all three", b)

# --- stems
one = dict(id=902, kind="audio", source=40, track=0, start=0, length=BAR)
at = re.findall(r"stems: split (\d+) (\d+)", run("stems_where", "12 stemsopen 902\n60 dump\n", clips=[one], args=SEL)[2])
check(at, "stems: the window has its Split button")
if at:
    split = "12 stemsopen 902\n60 move %s %s\n61 down 0\n63 up 0\n66 waitfor stems-done 180\n" % at[-1]
    a, b, log = run("stems_below", split, (1,), [one, dict(id=903, pattern=19, track=1, start=0, length=BAR)], args=SEL)
    new = sorted(v[0] for k, v in b.items() if k not in a)
    check(new == [1, 2, 3, 4] and b[903] == (5, a[903][1]), "stems: on new tracks under the clip; the locked track below moves with its clip", (new, a, b))
    a, b, log = run("stems_full", split, (1, 3), [one], TRACKS, args=SEL)
    new = sorted(v[0] for k, v in b.items() if k not in a)
    check(new == [2, 4, 5, 6], "stems: in a song with every track in use they pass over the locked ones", (new, re.findall(r"  toast .*", log)))

print("all checks passed" if not fails else "%d checks failed" % fails)
sys.exit(1 if fails else 0)
