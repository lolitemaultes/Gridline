"""K-544: the names on the Playlist's clips read in both High contrast themes: at least 4.5:1 on each title bar as it shows, whatever
the clip's colour: pattern clips, muted ones, audio and automation clips, and all of them selected. argv: app, work dir, song."""
import json, math, os, shutil, struct, subprocess, sys, wave

app, work, song = sys.argv[1:4]
WELL = {"high-light": (255, 255, 255), "high-dark": (0, 0, 0)}
PICTURES = os.environ.get("K544_CLIP_PICTURES")
bad = 0


def ok(cond, what):
    global bad
    print("[%s] %s" % ("ok" if cond else "FAIL", what))
    bad += 0 if cond else 1


def lum(c):
    v = [x / 255 / 12.92 if x / 255 <= 0.03928 else ((x / 255 + 0.055) / 1.055) ** 2.4 for x in c]
    return 0.2126 * v[0] + 0.7152 * v[1] + 0.0722 * v[2]


def ratio(a, b):
    a, b = sorted((lum(a), lum(b)), reverse=True)
    return (a + 0.05) / (b + 0.05)


# A track a colour: greys and the middle tones where white and black are closest.
COLOURS = [0x7C8BA0, 0x5890BC, 0xB87850, 0x808080, 0x5A9A8B, 0xC04848, 0xD2A060, 0x7050B0, 0x9AA0A8, 0x8E6CC8, 0xE07FA2, 0x101010, 0xF0F0F0]
for mode in ("high-light", "high-dark"):
    d = os.path.join(work, mode)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d + "/gridline")
    os.makedirs(d + "/home")
    with open(song, encoding="utf-8") as f:
        j = json.load(f)
    with wave.open(d + "/Take.wav", "wb") as f:  # a loud take, its wave as tall as the clip
        f.setnchannels(1), f.setsampwidth(2), f.setframerate(44100)
        f.writeframes(b"".join(struct.pack("<h", int(32000 * math.sin(i * 0.11))) for i in range(44100 * 3)))
    pat = next(p for p in j["patterns"] if p["name"] == "Break A")
    auto = j["automations"][0]
    j["playlist"], j["patterns"], j["automations"], j["markers"], j["modLinks"] = [], [pat], [], [], []
    j["tracks"] = [{"color": 0x404040, "muted": False, "name": "T%d" % i} for i in range(len(COLOURS))]
    for i, c in enumerate(COLOURS):
        clip = lambda k, **more: j["playlist"].append(dict({"id": 990000 + 10 * i + k, "length": 768, "pattern": 0, "start": 768 * k, "track": i}, **more))
        j["patterns"].append(dict(pat, id=900000 + i, name="MMMMMM", color=c))
        j["channels"].append({"color": c, "gain": 0.8, "id": 910000 + i, "mixerTrack": 0, "muted": False, "name": "MMMMMM", "pan": 0, "pitch": 0,
                              "plugin": {"type": "gl.sampler", "data": d + "/Take.wav", "params": []}})
        j["automations"].append(dict(auto, id=920000 + i, index=1001 + i, name="MMMMMM", color=c))
        clip(0, pattern=900000 + i)
        clip(1, pattern=900000 + i, muted=True)
        clip(2, kind="audio", source=910000 + i, gain=1.0)
        clip(3, kind="automation", source=920000 + i)
    j["nextId"] = 999999
    with open(d + "/song.gridline.json", "w", encoding="utf-8") as f:
        json.dump(j, f)
    with open(d + "/gridline/settings.json", "w", encoding="utf-8") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": "studio", "theme.mode": mode, "ui.darkTheme": "dark" in mode}}, f)
    with open(d + "/in.txt", "w", encoding="utf-8") as f:
        f.write("6 toasts clear\n14 move 20 880\n16 layout close Channel rack\n22 shot \"%s/x0.ppm\"\n24 move 479 94\n26 down 0\n28 up 0\n31 move 1080 790\n35 down 0\n37 move 900 600\n39 move 470 170\n41 move 460 162\n43 up 0\n46 move 20 880\n50 shot \"%s/x1.ppm\"\n" % (d, d))
    env = dict(os.environ, CI="1", SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_NO_NETWORK="1", GRIDLINE_CONFIG_HOME=d, HOME=d + "/home")
    r = subprocess.run([app, d + "/song.gridline.json", "--hidden", "--no-ui-sounds", "--no-update-check", "--size", "2880x1800", "--ui-scale", "2", "--fixed-dt", "16", "--frames", "56",
                        "--dev-input", d + "/in.txt"], env=env, capture_output=True, text=True, timeout=300)
    pics = []
    for name in ("x0.ppm", "x1.ppm"):
        if os.path.exists(d + "/" + name):
            with open(d + "/" + name, "rb") as f:
                _, size, _, px = f.read().split(b"\n", 3)
            pics.append((int(size.split()[0]), int(size.split()[1]), px))
            if not PICTURES:
                os.remove(d + "/" + name)
    ok(r.returncode == 0 and len(pics) == 2, "%s: the app ran" % mode)
    if len(pics) == 2:  # the lit outline: each clip's left edge changes when it is selected
        edge = lambda p, k, i: [p[2][3 * ((372 + round(91.8 * i)) * p[0] + x) : 3 * ((372 + round(91.8 * i)) * p[0] + x) + 3] for x in range(904 + 261 * k, 916 + 261 * k)]
        lit = sum(edge(pics[0], k, i) != edge(pics[1], k, i) for i in range(len(COLOURS)) for k in range(4))
        ok(lit == 4 * len(COLOURS), "%s: %d of %d clips are selected" % (mode, lit, 4 * len(COLOURS)))
    mix = lambda a, b, t: tuple(p + (q - p) * t for p, q in zip(a, b))
    for sel, (w, h, px) in zip(("", ", selected"), pics):
        at = lambda x, y: tuple(px[3 * (y * w + x) : 3 * (y * w + x) + 3])
        for c in COLOURS:
            rgb = ((c >> 16) & 255, (c >> 8) & 255, c & 255)
            for k, what in enumerate(("pattern clip", "muted clip", "audio clip", "automation clip")):
                x, y = 912 + 261 * k, 330 + round(91.8 * COLOURS.index(c))  # the title bar's middle, a track 92 pixels high
                head = mix(WELL[mode], mix(rgb, WELL[mode], 0.56), 0.8) if k == 1 else mix(WELL[mode], rgb, 0.9)
                area = [at(xx, yy) for yy in range(y - 7, y + 8) for xx in range(x + 32, x + 130)]
                face = max(set(area), key=area.count)
                there = max(abs(a - b) for a, b in zip(face, head)) <= 24
                best = max(ratio(p, face) for p in area)
                ok(there and best >= 4.45, "%s, #%06X, %s%s: the name reads (%.2f:1%s)" % (mode, c, what, sel, best, "" if there else ", no title bar there: %s, not %s" % (face, head)))
print("%d failed" % bad)
sys.exit(1 if bad else 0)
