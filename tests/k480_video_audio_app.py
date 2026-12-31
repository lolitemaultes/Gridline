# Gridline - K-480: --video-audio writes exactly the samples of the frames that --video-out writes: the song and the
# browser's preview, the same on every run.
#   python3 -I k480_video_audio_app.py <gridline-app> <song> <out dir>
import array, os, shutil, struct, subprocess, sys

APP, SONG, OUT = sys.argv[1], sys.argv[2], os.path.abspath(sys.argv[3])
W, H, FPS, RATE = 960, 600, 30, 44100
STEP = RATE // FPS
shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
failures = 0


def check(ok, what):
    global failures
    print(("ok - " if ok else "FAIL - ") + what)
    failures += 0 if ok else 1


def run(tag, args, script, frames):
    at = {k: os.path.join(OUT, tag + k) for k in (".txt", ".rgb", ".f32", ".cfg", ".home")}
    os.makedirs(at[".cfg"]), os.makedirs(at[".home"])
    with open(at[".txt"], "w") as f:
        f.write(script + "%d quit discard\n" % frames)
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=at[".cfg"], HOME=at[".home"], SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1",
               GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CHROMEOS="off", CI="1")
    p = subprocess.run([APP] + args + ["--hidden", "--no-ui-sounds", "--size", "%dx%d" % (W, H), "--video-clock", str(FPS), "--video-out", at[".rgb"],
                                       "--video-audio", at[".f32"], "--dev-input", at[".txt"]],
                       env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240, text=True, errors="replace")
    size = os.path.getsize(at[".rgb"]) if os.path.exists(at[".rgb"]) else 0
    pictures = size / (W * H * 3)
    sound = open(at[".f32"], "rb").read() if os.path.exists(at[".f32"]) else b""
    if os.path.exists(at[".rgb"]):
        os.remove(at[".rgb"])
    check(p.returncode == 0 and pictures == int(pictures) and pictures > 10, "%s: the app ran and drew %g frames (%d)" % (tag, pictures, p.returncode))
    check(len(sound) == int(pictures) * STEP * 8, "%s: %g frames of sound for %g pictures" % (tag, len(sound) / 8 / STEP, pictures))
    if p.returncode:
        print(p.stdout[-2000:])
    return sound


def levels(sound):  # the peak of each frame's samples
    v = array.array("f", sound)
    return [max(map(abs, v[i:i + 2 * STEP])) for i in range(0, len(v), 2 * STEP)]


tone = os.path.join(OUT, "tone.wav")
with open(tone, "wb") as f:
    data = b"".join(struct.pack("<h", 12000 if i // 50 % 2 else -12000) for i in range(RATE))
    f.write(b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 1, RATE, RATE * 2, 2, 16) + b"data" + struct.pack("<I", len(data)) + data)

one = run("song", [SONG, "--play"], "", 90)
check(max(levels(one) or [0]) > 0.01, "the song is in it")
two = run("again", [SONG, "--play"], "", 90)
check(len(one) > 0 and one == two, "a second run gives the same samples")
quiet = run("quiet", [SONG], "", 60)
check(max(levels(quiet) or [1]) < 1e-4, "nothing plays: silence (peak %g)" % max(levels(quiet) or [1]))
START = 40
heard = levels(run("preview", [SONG], "%d previewfile %s\n" % (START, tone), 110))
first = next((i for i, x in enumerate(heard) if x > 0.01), -1)
check(first >= START - 1, "the browser's preview is in it, from picture %d on (asked for at %d)" % (first + 1, START))
print("%d failed" % failures)
sys.exit(1 if failures else 0)
