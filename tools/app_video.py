#!/usr/bin/env python3
"""Make a usage video of the real app, off screen: a story file moves the pointer and types, the app runs
frame by frame (--video-clock), and every frame goes straight into an H.264 + AAC file, with the engine's own
samples of that frame (--video-audio: song and browser preview). Never a screen capture.

  tools/app_video.py BUILD_DIR STORY.json OUT_DIR [--check]

OUT_DIR receives video.mp4, contact.png (one frame a second), captions.png (each caption as it is shown) and
report.txt. --check only checks the story. The app runs with settings, caches and a home of its own, made for the
film and deleted after it; if it did not use them, there is no film. "silent": true in the story: no sound is fine.

STORY.json:
  {"size": [1920, 1080], "strip": 80, "ui_scale": 1.5, "fps": 60, "rate": 44100, "seconds": 75,
   "app": ["song.gridline", "--fx", "3", "0"],
   "start": [100, 100],
   "steps": [
     {"at": 0.5, "caption": "The loop plays", "for": 4},
     {"at": 1.0, "move": [600, 300], "for": 1.2},      pointer, slow in and slow out
     {"at": 3.0, "drag": [700, 300], "for": 2.0},      the same with the left button held
     {"at": 6.0, "click": true},                        at the pointer ("double": true, "right": true)
     {"at": 7.0, "do": "key space"}                     any --dev-input command
   ]}
Places are logical pixels of the app (picture pixels / ui_scale). The caption strip lies below the app, so a
caption never covers a control. Needs ffmpeg and Pillow.
"""
import argparse
import json
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MAX_WORDS = 6
MIN_CAPTION = 1.5     # seconds a caption stays at least
MAX_SPEED = 1100.0    # logical pixels a second a pointer move averages at most


def ease(x):
    return x * x * x * (x * (x * 6 - 15) + 10)


def load(path):
    with open(path, encoding="utf-8") as f:
        s = json.load(f)
    for key, value in (("size", [1920, 1080]), ("strip", 80), ("ui_scale", 1.5), ("fps", 60), ("rate", 44100),
                       ("app", []), ("start", [40, 40]), ("steps", [])):
        s.setdefault(key, value)
    return s


def check(s):
    """What is wrong with a story, as sentences."""
    bad = []
    w, h = s["size"]
    if w % 2 or h % 2:
        bad.append("The picture's width and height must be even.")
    if s["rate"] % s["fps"]:
        bad.append("The sample rate must be a multiple of the frame rate.")
    lw, lh = w / s["ui_scale"], (h - s["strip"]) / s["ui_scale"]
    captions, busy, at = [], [], list(s["start"])
    last = 0.0
    for i, t in enumerate(s["steps"]):
        name = f"Step {i + 1} at {t.get('at')} s"
        kinds = [k for k in ("caption", "move", "drag", "click", "do") if k in t]
        if len(kinds) != 1 or not isinstance(t.get("at"), (int, float)):
            bad.append(f"{name}: needs a time and exactly one of caption, move, drag, click, do.")
            continue
        if t["at"] < last:
            bad.append(f"{name}: comes before the step above it.")
        last = t["at"]
        length = t.get("for", 0)
        if t["at"] < 0 or t["at"] + length > s["seconds"]:
            bad.append(f"{name}: ends after the video.")
        kind = kinds[0]
        if kind == "caption":
            if len(t["caption"].split()) > MAX_WORDS:
                bad.append(f"{name}: the caption has more than {MAX_WORDS} words.")
            if length < MIN_CAPTION:
                bad.append(f"{name}: a caption stays for {MIN_CAPTION} s at least.")
            if captions and captions[-1] > t["at"]:
                bad.append(f"{name}: the caption before it is still shown.")
            captions.append(t["at"] + length)
        elif kind in ("move", "drag"):
            x, y = t[kind]
            if not (0 <= x < lw and 0 <= y < lh):
                bad.append(f"{name}: ({x}, {y}) is outside the app's {lw:.0f} x {lh:.0f}.")
            way = ((x - at[0]) ** 2 + (y - at[1]) ** 2) ** 0.5
            if length <= 0 or way / length > MAX_SPEED:
                bad.append(f"{name}: too fast, it needs {way / MAX_SPEED:.1f} s or more.")
            at = [x, y]
        if kind in ("move", "drag", "click"):
            if busy and busy[-1] > t["at"]:
                bad.append(f"{name}: the pointer step before it is not finished.")
            busy.append(t["at"] + max(length, 0.2 if kind == "click" else 0))
    return bad


def script(s):
    """The story as --dev-input lines."""
    fps = s["fps"]
    lines = []

    def put(frame, text):
        lines.append((frame, len(lines), text))

    # (frames are counted from 1)
    put(1, "move %.2f %.2f" % tuple(s["start"]))
    at = list(s["start"])
    for t in s["steps"]:
        f0 = 1 + round(t["at"] * fps)
        n = max(1, round(t.get("for", 0) * fps))
        if "do" in t:
            put(f0, t["do"])
        elif "click" in t:
            button = 1 if t.get("right") else 0
            for k in range(2 if t.get("double") else 1):
                put(f0 + 6 * k, f"down {button}")
                put(f0 + 6 * k + 3, f"up {button}")
        elif "move" in t or "drag" in t:
            to = t.get("move") or t.get("drag")
            if "drag" in t:
                put(f0, "down 0")
            for k in range(1, n + 1):
                e = ease(k / n)
                put(f0 + k, "move %.2f %.2f" % (at[0] + (to[0] - at[0]) * e, at[1] + (to[1] - at[1]) * e))
            if "drag" in t:
                put(f0 + n + 1, "up 0")
            at = list(to)
    put(1 + round(s["seconds"] * fps), "quit discard")
    return "".join(f"{f} {text}\n" for f, _, text in sorted(lines))


def strip_pictures(s, out):
    """One picture per caption for the strip (and an empty one); wrong widths are an error."""
    from PIL import Image, ImageDraw, ImageFont
    w, h = s["size"][0], s["strip"]
    font = ImageFont.truetype(os.path.join(ROOT, "assets", "fonts", s.get("font", "Inter-SemiBold.ttf")), round(h * 0.42))
    pictures = []
    for text in [""] + [t["caption"] for t in s["steps"] if "caption" in t]:
        im = Image.new("RGB", (w, h), "#14181a")
        d = ImageDraw.Draw(im)
        if d.textlength(text, font=font) > w - 2 * h:
            raise SystemExit(f"The caption \"{text}\" is too wide for the picture.")
        d.text((w / 2, h / 2), text, font=font, fill="#eceff1", anchor="mm")
        path = os.path.join(out, f"strip-{len(pictures)}.png")
        im.save(path)
        pictures.append(path)
    return pictures


def run(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, **kw)


def level(source):
    """Loudness (LUFS) and true peak (dB)."""
    t = run(["ffmpeg", "-hide_banner", "-nostats", *source, "-af", "ebur128=peak=true", "-f", "null", "-"]).stderr.split("Summary")[-1]
    return tuple(max(-99.0, float(re.search(what + r":\s+(\S+)", t)[1])) for what in ("I", "Peak"))


def main():
    p = argparse.ArgumentParser()
    p.add_argument("build"), p.add_argument("story"), p.add_argument("out")
    p.add_argument("--check", action="store_true")
    a = p.parse_args()
    s = load(a.story)
    bad = check(s)
    if bad:
        print("\n".join(bad))
        return 1
    if a.check:
        print("The story is fine.")
        return 0
    os.makedirs(a.out, exist_ok=True)
    out = os.path.abspath(a.out)
    w, h = s["size"]
    ah, fps = h - s["strip"], s["fps"]
    frames = round(s["seconds"] * fps)
    with tempfile.TemporaryDirectory(prefix="app_video_") as tmp:
        fifo, dev, sound = os.path.join(tmp, "frames"), os.path.join(tmp, "input.txt"), os.path.join(tmp, "sound.f32")
        os.mkfifo(fifo)
        with open(dev, "w", encoding="utf-8") as f:
            f.write(script(s))
        pictures = strip_pictures(s, tmp)
        # The app's own settings, caches and home: nothing personal shows and every machine films the same.
        env = dict(os.environ, CI="1", SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all",
                   GRIDLINE_NO_UPDATE_CHECK="1", GRIDLINE_CONFIG_HOME=os.path.join(tmp, "config"),
                   GRIDLINE_CACHE_DIR=os.path.join(tmp, "cache"), HOME=os.path.join(tmp, "home"),
                   GRIDLINE_FL_DATA=os.path.join(tmp, "none"), GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(tmp, "sentinel"))
        for d in ("config", "cache", "home", "none"):
            os.makedirs(os.path.join(tmp, d))
        here = os.path.dirname(os.path.abspath(a.story))
        extra = [os.path.join(here, x) if x.endswith((".gridline", ".json")) and not os.path.isabs(x) else x for x in s["app"]]
        cmd = [os.path.join(os.path.abspath(a.build), "gridline-app"), *extra, "--hidden", "--no-ui-sounds", "--size", f"{w}x{ah}",
               "--ui-scale", str(s["ui_scale"]), "--video-clock", str(fps), "--video-cursor", "--video-out", fifo, "--video-audio", sound, "--dev-input", dev]
        ff = ["ffmpeg", "-hide_banner", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{w}x{ah}", "-r", str(fps), "-i", fifo]
        for q in pictures:
            ff += ["-loop", "1", "-r", str(fps), "-i", q]
        graph = [f"[0:v]pad={w}:{h}:0:0:color=0x14181a[v0]", f"[v0][1:v]overlay=0:{ah}:shortest=1[c0]"]
        for i, t in enumerate(x for x in s["steps"] if "caption" in x):
            graph.append(f"[c{i}][{i + 2}:v]overlay=0:{ah}:enable='between(t,{t['at']},{t['at'] + t['for']})'[c{i + 1}]")
        video = os.path.join(out, "video.mp4")
        ff += ["-filter_complex", ";".join(graph), "-map", f"[c{len(pictures) - 1}]", "-frames:v", str(frames), "-c:v", "libx264",
               "-preset", "medium", "-crf", "17", "-pix_fmt", "yuv420p", "-movflags", "+faststart", os.path.join(tmp, "silent.mp4")]
        with open(os.path.join(out, "app.log"), "w") as al, open(os.path.join(out, "ffmpeg.log"), "w") as fl:
            enc = subprocess.Popen(ff, stdin=subprocess.DEVNULL, stdout=fl, stderr=fl)
            app = subprocess.Popen(cmd, env=env, stdout=al, stderr=al, cwd=ROOT)
            app.wait()
            if not os.path.exists(os.path.join(tmp, "silent.mp4")):  # the app ended before its first frame
                enc.kill()
            enc.wait()
        if app.returncode or enc.returncode:
            print(f"Failed: app {app.returncode}, ffmpeg {enc.returncode}; see app.log and ffmpeg.log in {out}.")
            return 1
        if not any(files for _, _, files in os.walk(os.path.join(tmp, "config"))):
            print("Refused: the app did not keep to the film's own settings folder, so a person's own may be in the picture.")
            return 1
        report, ok = [], True
        silent = os.path.join(tmp, "silent.mp4")
        have = os.path.getsize(sound) / 8 / s["rate"] * fps
        report.append(f"sound: {have:.2f} frames for {frames} frames of picture")
        ok &= frames <= have <= frames + 6  # (the app draws a few more before it is gone; the film ends with the story)
        raw = ["-f", "f32le", "-ar", str(s["rate"]), "-ac", "2", "-i", sound]
        gain = min(0.0, -1.5 - level(raw)[1])  # one gain for the whole film, so that AAC does not clip
        report.append(f"turned down by {-gain:.1f} dB")
        r = run(["ffmpeg", "-hide_banner", "-y", "-i", silent, *raw, "-af", f"volume={gain:.2f}dB",
                 "-c:v", "copy", "-c:a", "aac", "-b:a", "256k", "-shortest", "-movflags", "+faststart", video])
        ok &= r.returncode == 0
        loud, peak = level(["-i", video])
        report.append(f"level: {loud:.1f} LUFS, true peak {peak:.1f} dB")
        ok &= bool(s.get("silent")) or (peak <= -1 and loud > -30)
        n = run(["ffprobe", "-v", "error", "-count_frames", "-select_streams", "v", "-show_entries", "stream=nb_read_frames,width,height",
                 "-of", "csv=p=0", video]).stdout.strip()
        report.append(f"picture: {n} (width, height, frames), {frames} asked for")
        ok &= n == f"{w},{h},{frames}"
        cols = 5
        rows = -(-int(s["seconds"]) // cols)
        run(["ffmpeg", "-y", "-i", video, "-vf", f"fps=1,scale=640:-2,tile={cols}x{rows}", "-frames:v", "1", os.path.join(out, "contact.png")])
        from PIL import Image
        shown = []
        for i, t in enumerate(x for x in s["steps"] if "caption" in x):
            f = os.path.join(tmp, f"cap{i}.png")
            run(["ffmpeg", "-y", "-ss", str(t["at"] + t["for"] / 2), "-i", video, "-frames:v", "1", f])
            shown.append(Image.open(f).crop((0, ah - 120, w, h)))
        if shown:
            sheet = Image.new("RGB", (w, len(shown) * (s["strip"] + 128)), "#808080")
            for i, im in enumerate(shown):
                sheet.paste(im, (0, i * (s["strip"] + 128)))
            sheet.save(os.path.join(out, "captions.png"))
        report.append("result: " + ("fine" if ok else "NOT fine"))
        with open(os.path.join(out, "report.txt"), "w") as f:
            f.write("\n".join(report) + "\n")
        print("\n".join(report))
        return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
