#!/usr/bin/env python3
# Gridline - audio dropped on the channel rack becomes a Sampler channel, in the real app (hidden,
# isolated config folder and HOME, SDL's dummy audio driver, fixed frame time). Real pointer drags
# (SDL mouse events through ImGui's drag and drop) and the window system's file drops:
#   1. Studio: a browser file dragged with the mouse below the last row (a new channel at the end),
#      between two rows (inserted there), onto a sampler row (its sample replaced), onto a synth row
#      (kept; a new channel right below), onto a Scribe row (0.8.0: the audio loads into it); undo restores each exactly;
#   2. three files from the file manager dropped below the rows: three channels, in order;
#   3. a trimmed audio clip moved out of the playlist onto the rack: the clip stays where it was, a
#      new Sampler holds the part of the file it plays; a note on it sounds; undo;
#   4. the rack showing one display group: the new channel joins it;
#   5. the Tracker (its Steps page): a file manager drop and a browser drag;
#   6. the hover state (insertion line, kept row) in Dark and Light at 100 and 200 percent, as
#      screenshots for review.
#   python3 rack_audio_drop_app.py <gridline-app> <song> <out dir>
import json
import math
import os
import re
import shutil
import struct
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
failures = []
passed = 0


def ok(cond, msg):
    global passed
    if cond:
        passed += 1
        print("ok - " + msg, flush=True)
    else:
        failures.append(msg)
        print("FAIL: " + msg, flush=True)
    return cond


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
MEDIA = os.path.join(OUT, "media")
os.makedirs(MEDIA)


def wav(name, seconds, freq):
    """A 16-bit stereo 44.1 kHz tone (rising, so a part of it is recognisable)."""
    p = os.path.join(MEDIA, name)
    n = int(44100 * seconds)
    data = bytearray()
    ph = 0.0
    for i in range(n):
        ph += 2 * math.pi * (freq + freq * i / n) / 44100
        v = int(math.sin(ph) * 12000)
        data += struct.pack("<hh", v, v)
    with open(p, "wb") as f:
        f.write(b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVE")
        f.write(b"fmt " + struct.pack("<IHHIIHH", 16, 1, 2, 44100, 44100 * 4, 4, 16))
        f.write(b"data" + struct.pack("<I", len(data)) + data)
    return p


LOOP = wav("loop.wav", 2.0, 220)
for nm, fr in (("kick.wav", 110), ("snare.wav", 330), ("hat.wav", 880), ("piano.wav", 440)):
    wav(nm, 0.5, fr)

# The project: the test song with a sampler channel playing loop.wav from a trimmed audio clip on
# track 4 at bar 10 (it starts half a second into the file and plays one second), a pitch editor
# channel, and a display group "Drums" holding the drum channels.
song = json.load(open(SONG))
nid = max(int(song.get("nextId", 100)), 400)
BUS = int(song["mixer"][1]["id"])  # the clip's channel plays through a mixer track, not the Master
song["channels"].append({"id": 401, "name": "Loop", "color": 5219296, "gain": 0.78, "pan": 0, "pitch": 0, "muted": False, "mixerTrack": BUS,
                         "plugin": {"type": "gl.sampler", "data": LOOP, "params": []}})
song["channels"].append({"id": 402, "name": "Vocal line", "color": 9083816, "gain": 0.78, "pan": 0, "pitch": 0, "muted": False, "mixerTrack": 0,
                         "plugin": {"type": "gl.scribe", "params": []}})
ppq = int(song.get("ppq", 96))
tempo = float(song.get("tempo", 120))
beat = 60.0 / tempo
clip_len = int(round(1.0 / beat * ppq))  # one second
song["playlist"].append({"id": 403, "kind": "audio", "source": 401, "track": 3, "start": ppq * 36, "length": clip_len, "audioStart": 0.5,
                         "gain": 0.5, "pan": -0.25, "fadeIn": 0.1, "fadeOut": 0.2})  # (it plays one second)
for c in song["channels"]:
    if c["name"] in ("Kick", "Clap", "Hat", "Open hat", "Snare"):
        c["group"] = 0
song["channelGroups"] = ["Drums"]
song["nextId"] = nid + 10
SONGFILE = os.path.join(OUT, "rack.gridline.json")
json.dump(song, open(SONGFILE, "w"), indent=1)
N0 = len(song["channels"])


def run(tag, lines, frames=60, layout="studio", theme="dark", scale=1, extra=()):
    d = os.path.join(OUT, tag)
    cfg = os.path.join(d, "cfg")
    os.makedirs(os.path.join(cfg, "gridline"))
    os.makedirs(os.path.join(cfg, "home"))
    values = {"ui.layoutChosen": True, "ui.layoutDev": True, "ui.layout": layout}
    with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": values}, f)
    script = os.path.join(d, "input.txt")
    with open(script, "w") as f:
        f.write("\n".join(lines) + "\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=cfg,
               HOME=os.path.join(cfg, "home"), GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(d, "crash"))
    args = [APP, SONGFILE, "--hidden", "--layout-dev", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size",
            "%dx%d" % (1440 * scale, 900 * scale), "--ui-scale", str(scale), "--dev-input", script, "--frames", str(frames)]
    args += ["--light"] if theme == "light" else []
    args += list(extra)
    r = subprocess.run(args, env=env, capture_output=True, text=True, timeout=300, stdin=subprocess.DEVNULL)
    with open(os.path.join(d, "run.log"), "w") as f:
        f.write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    if r.returncode != 0:
        ok(False, "%s: the app finished (exit %d)" % (tag, r.returncode))
    return r.stdout


def block(out, marker):
    """The report starting with `marker` (its first line and the indented lines after it)."""
    i = out.find(marker)
    if i < 0:
        return ""
    m = re.match(r"[^\n]*\n(?:  [^\n]*\n)*", out[i:])
    return m.group(0) if m else ""


def chans(out, frame):
    """rackdrop report at `frame`: header dict and a list of channel dicts in rack order."""
    b = block(out, "rackdrop frame %d:" % frame)
    rows = []
    for m in re.finditer(r"  rdchan (\d+) id (\d+) type (\S+) group (-?\d+) start ([\d.]+) end ([\d.]+) reverse (\d) pitch (-?[\d.]+) "
                         r"stretch ([\d.]+) mode ([\d.]+) fit ([\d.]+) levels ([\d.]+ -?[\d.]+ [\d.]+ [\d.]+) mixer (\d+) file (.*?) name (.*)\n", b):
        rows.append(dict(i=int(m.group(1)), id=int(m.group(2)), type=m.group(3), group=int(m.group(4)), start=float(m.group(5)),
                         end=float(m.group(6)), reverse=int(m.group(7)), pitch=float(m.group(8)), mixer=int(m.group(13)), file=m.group(14), name=m.group(15),
                         levels=[float(v) for v in m.group(12).split()]))
    h = re.match(r"rackdrop frame \d+: channels (\d+) undo (\d+) filter (-?\d+) carried (\d+) drag (\S+) hover \"(.*?)\" lastrow ([\d.-]+) ([\d.-]+) ([\d.-]+)",
                 b)
    fr = re.search(r"\n  free ([\d.-]+) ([\d.-]+) ([\d.-]+) ([\d.-]+)\n", b)
    head = dict(n=int(h.group(1)), undo=int(h.group(2)), filter=int(h.group(3)), carried=int(h.group(4)), drag=h.group(5), hover=h.group(6),
                lastx=float(h.group(7)), lasty=float(h.group(8)), lastw=float(h.group(9)),
                free=tuple(float(fr.group(k)) for k in range(1, 5)) if fr else (0, 0, 0, 0)) if h else None
    return head, rows


def rowgeoms(out, frame):
    """The rack's rows as drawn (rack dump at `frame`): index -> (x0, y0, x1, y1) of the name button."""
    b = block(out, "rack frame %d:" % frame)
    g = {}
    for m in re.finditer(r"  rowgeom (\d+) [^\n]* name ([\d.]+) ([\d.]+) ([\d.]+) ([\d.]+) ", b):
        g[int(m.group(1))] = tuple(float(m.group(k)) for k in range(2, 6))
    return g


def browser_rows(out, frame):
    b = block(out, "browserrows frame %d:" % frame)
    return {os.path.basename(m.group(5)): (float(m.group(1)), float(m.group(3)), float(m.group(2)), float(m.group(4)))  # (x0, y0, x1, y1)
            for m in re.finditer(r"  row \"[^\"]*\" x ([\d.]+) ([\d.]+) y ([\d.]+) ([\d.]+) path (.*)\n", b)}


def drag(x0, y0, x1, y1, f, hold_shot=None, steps=6, px=1):
    """(`px`: pointer events are in window pixels: the UI scale times the dumps' logical coordinates.)"""
    x0, y0, x1, y1 = x0 * px, y0 * px, x1 * px, y1 * px
    """Script lines: press at (x0, y0) on frame f, move in steps to (x1, y1), release. Returns (lines, last frame)."""
    # (the drag starts with a short move inside the pressed item, as a hand does: the source is that item)
    L = ["%d sdlmove %d %d" % (f, x0, y0), "%d sdldown 0" % (f + 1), "%d sdlmove %d %d" % (f + 2, x0 + 8, y0), "%d sdlmove %d %d" % (f + 3, x0 + 16, y0)]
    f += 3
    for k in range(1, steps + 1):
        L.append("%d sdlmove %d %d" % (f + 1 + k * 2, x0 + 16 + (x1 - x0 - 16) * k / steps, y0 + (y1 - y0) * k / steps))
    e = f + 1 + steps * 2
    L.append("%d sdlmove %d %d" % (e + 2, x1, y1))
    L.append("%d rackdrop" % (e + 4))
    if hold_shot:
        L.append("%d shot \"%s\"" % (e + 5, hold_shot))
    L.append("%d sdlup 0" % (e + 8))
    return L, e + 8


def setup(layout):
    """Script lines that show the media folder in the browser and the rack in `layout`."""
    L = ["3 browser rows on", "4 browser addtab %s" % MEDIA]
    if layout == "tracker":
        L.append("6 tracker page Steps")
    elif layout != "studio":
        L.append("6 layout open Channel rack")
    return L


def clip_rect(out, frame, cid):
    b = block(out, "plgeom frame %d:" % frame)
    m = re.search(r"  clip %d x ([\d.]+) ([\d.]+) y ([\d.]+) ([\d.]+) " % cid, b)
    return tuple(float(m.group(k)) for k in range(1, 5)) if m else None


def geometry(tag, layout="studio", theme="dark", scale=1, extra=()):
    o = run(tag, setup(layout) + ["30 browser rows", "31 rack", "32 rackdrop", "33 plgeom"], frames=40, layout=layout, theme=theme, scale=scale,
            extra=extra)
    head, _ = chans(o, 32)
    return dict(browser=browser_rows(o, 30), rows=rowgeoms(o, 31), head=head, clip=clip_rect(o, 33, 403))


def after(out, f):
    head, rows = chans(out, f)
    return head or dict(n=-1, undo=-1, hover="", drag="-", carried=0), rows


def mid(r):
    return (r[0] + r[2]) / 2, (r[1] + r[3]) / 2


if os.environ.get("RDROP_PROBE"):
    print(json.dumps(geometry("probe", os.environ["RDROP_PROBE"]), indent=1, default=str))
    sys.exit(0)

# ---- 1. Studio: browser files dragged with the mouse ----
G = geometry("geo_studio")
ok(G["head"] is not None and G["head"]["n"] == N0, "the project opens with its %d channels" % N0)
ok(all(k in G["browser"] for k in ("kick.wav", "snare.wav", "piano.wav")), "the browser shows the media folder")
ok(len(G["rows"]) == N0, "the rack draws every row")
kx, ky = mid(G["browser"]["kick.wav"])
rows = G["rows"]
fr = G["head"]["free"]
lastx, lasty = (fr[0] + fr[2]) / 2 + 60, fr[1] + 8  # the free space: the add bar under the last row (beside its button)
names = [r["name"] for r in chans(run("names", ["10 rackdrop"], frames=14), 10)[1]]
iBass, iLoop, iVocal = names.index("Bass"), names.index("Loop"), names.index("Vocal line")
shots = os.path.join(OUT, "shots")
os.makedirs(shots)


def browser_drop(tag, file, tx, ty, shot=None):
    bx, by = mid(G["browser"][file])
    L, e = drag(bx, by, tx, ty, 30, hold_shot=shot)
    L += ["%d rackdrop" % (e + 6), "%d undo" % (e + 10), "%d rackdrop" % (e + 14), "%d redo" % (e + 16), "%d rackdrop" % (e + 20)]
    return run(tag, setup("studio") + L, frames=e + 24), e


o, e = browser_drop("free", "kick.wav", lastx, lasty, shot=os.path.join(shots, "studio_free_dark.ppm"))
hov, _ = after(o, e - 4)
ok(hov["drag"] == "GL_FILE" and "add a sampler channel" in hov["hover"], "free space hover: %s / \"%s\"" % (hov["drag"], hov["hover"]))
h, r = after(o, e + 6)
ok(h["n"] == N0 + 1 and r[-1]["name"] == "kick" and r[-1]["type"] == "gl.sampler" and r[-1]["file"] == "kick.wav",
   "free space: a Sampler with kick.wav after the last channel (%s)" % [(x["name"], x["type"]) for x in r[-2:]])
h2, r2 = after(o, e + 14)
ok(h2["n"] == N0 and [x["id"] for x in r2] == [x["id"] for x in r[:-1]], "undo: the rack as before")
ok(h2["undo"] == h["undo"] - 1, "the drop was one undo step (%d -> %d)" % (h["undo"], h2["undo"]))
h3, r3 = after(o, e + 20)
ok(h3["n"] == N0 + 1 and r3[-1]["name"] == "kick", "redo brings it back")

# between Clap (1) and Hat (2)
gy = (rows[1][3] + rows[2][1]) / 2
o, e = browser_drop("between", "snare.wav", 400, gy, shot=os.path.join(shots, "studio_between_dark.ppm"))
h, r = after(o, e + 6)
ok(h["n"] == N0 + 1 and r[2]["name"] == "snare" and r[2]["type"] == "gl.sampler", "between rows: inserted as the third channel (%s)" % [x["name"] for x in r[:4]])
ok(after(o, e + 14)[0]["n"] == N0, "undo removes it")

# onto the sampler row Loop: its sample replaced, the channel kept
o, e = browser_drop("replace", "piano.wav", 400, mid(rows[iLoop])[1], shot=os.path.join(shots, "studio_replace_dark.ppm"))
h, r = after(o, e + 6)
lp = [x for x in r if x["id"] == 401]
ok(h["n"] == N0 and lp and lp[0]["file"] == "piano.wav", "a sampler row: its sample replaced (%s)" % (lp[0]["file"] if lp else "-"))
lp = [x for x in after(o, e + 14)[1] if x["id"] == 401]
ok(lp and lp[0]["file"] == "loop.wav", "undo: its own sample back")

# onto the synth row: kept, a new Sampler right below
for nm, idx in (("Bass", iBass),):
    tag = "below_" + nm.split()[0].lower()
    o, e = browser_drop(tag, "hat.wav", 400, mid(rows[idx])[1], shot=os.path.join(shots, "studio_%s_dark.ppm" % tag))
    hov, _ = after(o, e - 4)
    ok("below %s" % nm in hov["hover"], "%s row hover says the row stays: \"%s\"" % (nm, hov["hover"]))
    h, r = after(o, e + 6)
    kept = [x for x in r if x["name"] == nm]
    ok(h["n"] == N0 + 1 and kept and r[idx + 1]["name"] == "hat",
       "%s row: it stays, a Sampler with hat.wav right below it (%s)" % (nm, [x["name"] for x in r[idx:idx + 2]]))
    ok(kept and kept[0]["type"] != "gl.sampler", "%s keeps its instrument (%s)" % (nm, kept[0]["type"] if kept else "-"))

# onto the Scribe row (Scribe public in 0.8.0): the audio loads into that Scribe (one undo step), no new channel
o, e = browser_drop("into_scribe", "hat.wav", 400, mid(rows[iVocal])[1], shot=os.path.join(shots, "studio_into_scribe_dark.ppm"))
hov, _ = after(o, e - 4)
ok("into Vocal line" in hov["hover"] and "hat.wav" in hov["hover"], "Scribe row hover says the audio loads into it: \"%s\"" % hov["hover"])
h, r = after(o, e + 6)
vl = [x for x in r if x["id"] == 402]
ok(h["n"] == N0 and vl and vl[0]["type"] == "gl.scribe" and vl[0]["file"] == "hat.wav",
   "Scribe row: hat.wav loads into it, no new channel (%s)" % ([(x["name"], x["type"], x["file"]) for x in vl]))
h2, r2 = after(o, e + 14)
vl2 = [x for x in r2 if x["id"] == 402]
ok(h2["n"] == N0 and vl2 and vl2[0]["file"] in ("", "-", None) and h2["undo"] == h["undo"] - 1,
   "undo: the Scribe without audio again, one step (%s)" % ([x["file"] for x in vl2]))

# ---- 2. Three files from the file manager, below the rows ----
L = ["10 dragenter %d %d %s %s %s" % (lastx, lasty, os.path.join(MEDIA, "kick.wav"), os.path.join(MEDIA, "snare.wav"), os.path.join(MEDIA, "hat.wav")),
     "12 dragmove %d %d" % (lastx + 2, lasty), "14 dragmove %d %d" % (lastx + 4, lasty), "16 rackdrop", "17 drop %d %d" % (lastx + 4, lasty),
     "24 rackdrop", "26 undo", "30 rackdrop"]
o = run("os_three", setup("studio") + L, frames=34)
h, r = after(o, 24)
ok(h["n"] == N0 + 3 and [x["name"] for x in r[-3:]] == ["kick", "snare", "hat"], "three files: three Samplers at the end, in order (%s)" % [x["name"] for x in r[-3:]])
ok(after(o, 30)[0]["n"] == N0, "one undo takes all three away")

# ---- 3. An audio clip moved out of the playlist onto the rack ----
cr = G["clip"]
ok(cr is not None, "the trimmed audio clip is drawn on the playlist")
if cr:
    cx, cy = (cr[0] + cr[1]) / 2, (cr[2] + cr[3]) / 2 + 6
    L, e = drag(cx, cy, lastx, lasty, 30, hold_shot=os.path.join(shots, "studio_clip_dark.ppm"), steps=8)
    L += ["%d rackdrop" % (e + 6), "%d dump" % (e + 7), "%d plgeom" % (e + 8), "%d sound" % (e + 9), "%d noteon %d 60" % (e + 10, N0),
          "%d sound" % (e + 30), "%d noteoff %d 60" % (e + 31, N0), "%d undo" % (e + 34), "%d rackdrop" % (e + 38)]
    o = run("clip", setup("studio") + L, frames=e + 42)
    hov, _ = after(o, e - 4)
    ok(hov["drag"] == "GL_AUDIOCLIP" and hov["carried"] == 1, "the clip over the rack is carried as a drop (%s, %d)" % (hov["drag"], hov["carried"]))
    h, r = after(o, e + 6)
    new = r[-1] if r else {}
    ok(h["n"] == N0 + 1 and new.get("type") == "gl.sampler" and new.get("file") == "loop.wav" and new.get("name") == "Loop",
       "a Sampler with the clip's file at the end (%s)" % new)
    ok(abs(new.get("start", 0) - 0.25) < 0.01 and abs(new.get("end", 0) - 0.75) < 0.02,
       "it starts and ends where the clip does: 0.25..0.75 of the file (%.4f..%.4f)" % (new.get("start", -1), new.get("end", -1)))
    want = [0.39, -0.25, 0.1, 0.2]  # K-563: the clip's gain (on a new channel's 0.78) and pan on the channel, its fades in the sampler
    ok(all(abs(x - y) < 0.002 for x, y in zip(new.get("levels", [9] * 4), want)), "it keeps the clip's gain, pan and fades (%s)" % new.get("levels"))
    ok(new.get("mixer") == BUS, "it plays through the clip's mixer track (%s, want %s)" % (new.get("mixer"), BUS))
    after_clip = clip_rect(o, e + 8, 403)
    ok(after_clip is not None and abs(after_clip[0] - cr[0]) < 2.5 and abs(after_clip[2] - cr[2]) < 1, "the clip stays where it was (%s / %s)" % (cr, after_clip))
    m = re.search(r"sound frame %d: peak ([\d.]+)" % (e + 30), o)
    ok(m and float(m.group(1)) > 0.01, "a note on the new Sampler sounds (peak %s)" % (m.group(1) if m else "-"))
    ok(after(o, e + 38)[0]["n"] == N0, "undo removes the new channel")

# ---- 4. The rack showing the Drums group: the new channel joins it ----
gg = geometry("geo_group", extra=("--rack", "group0"))
gfr = gg["head"]["free"]
L, e = drag(kx, ky, (gfr[0] + gfr[2]) / 2 + 60, gfr[1] + 8, 30)
L += ["%d rackdrop" % (e + 6)]
o = run("group", setup("studio") + L, frames=e + 10, extra=("--rack", "group0"))
h, r = after(o, e + 6)
ok(h["filter"] == 0 and r and r[-1]["name"] == "kick" and r[-1]["group"] == 0, "shown group Drums: the new channel joins it (%s)" % (r[-1] if r else "-"))

# ---- 5. The Tracker ----
for lay in ("tracker",):
    g = geometry("geo_" + lay, lay)
    if not ok(g["head"] is not None and g["head"]["lasty"] > 0, "%s: the rack (or its Steps page) is drawn" % lay):
        continue
    gf = g["head"]["free"]
    fx, fy = (gf[0] + gf[2]) / 2 + 60, gf[1] + 8
    L = ["20 dragenter %d %d %s" % (fx, fy, os.path.join(MEDIA, "snare.wav")), "22 dragmove %d %d" % (fx + 2, fy), "24 dragmove %d %d" % (fx + 3, fy),
         "26 rackdrop", "27 shot \"%s\"" % os.path.join(shots, "%s_os_dark.ppm" % lay), "28 drop %d %d" % (fx + 3, fy), "34 rackdrop", "36 undo", "40 rackdrop"]
    o = run(lay + "_os", setup(lay) + L, frames=44, layout=lay)
    h, r = after(o, 34)
    ok(h["n"] == N0 + 1 and r[-1]["name"] == "snare" and r[-1]["type"] == "gl.sampler", "%s: a file dropped below the rows makes a Sampler at the end (%s)" %
       (lay, r[-1] if r else "-"))
    ok(after(o, 40)[0]["n"] == N0, "%s: undo" % lay)
    if "kick.wav" in g["browser"]:
        bx, by = mid(g["browser"]["kick.wav"])
        L, e = drag(bx, by, fx, fy, 30)
        L += ["%d rackdrop" % (e + 6)]
        o = run(lay + "_browser", setup(lay) + L, frames=e + 10, layout=lay)
        h, r = after(o, e + 6)
        ok(h["n"] == N0 + 1 and r[-1]["name"] == "kick", "%s: a browser file dragged onto the rack makes a Sampler (%s)" % (lay, r[-1] if r else "-"))

# ---- 6. The hover state in Light, and at 200 percent ----
for theme, scale in (("light", 1), ("dark", 2), ("light", 2)):
    g = geometry("geo_%s%d" % (theme, scale), theme=theme, scale=scale)
    if not g["browser"] or not g["rows"] or g["head"] is None:
        ok(False, "%s %d00%%: geometry" % (theme, scale))
        continue
    bx, by = mid(g["browser"]["hat.wav"])
    for what, (tx, ty) in (("below", (400, mid(g["rows"][iBass])[1])), ("free", ((g["head"]["free"][0] + g["head"]["free"][2]) / 2 + 60, g["head"]["free"][1] + 8))):
        L, e = drag(bx, by, tx, ty, 30, hold_shot=os.path.join(shots, "studio_%s_%s_%d00.ppm" % (what, theme, scale)), px=scale)
        o = run("hover_%s_%s%d" % (what, theme, scale), setup("studio") + L, frames=e + 4, theme=theme, scale=scale)
        ok(after(o, e - 4)[0]["hover"] != "", "%s %d00%%: %s hover shown" % (theme, scale, what))

print("passed %d, failed %d" % (passed, len(failures)))
sys.exit(1 if failures else 0)
