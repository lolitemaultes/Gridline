"""K-544: the Tracker's current row reads in both High contrast themes: every text on it at 4.5:1 and the dots of empty fields at
3:1, measured in the picture against the pixels beside them; every text in Light too, and in Dark the note in the cursor's box.
On a bar's, a beat's and a plain row, with and without Edit mode, the
cursor in each field, a selection over the row, past an imported pattern's end, and while playing. Dark and Light keep the row's ground.
argv: app, work dir, song."""
import json, os, re, shutil, subprocess, sys

app, work, song = sys.argv[1:4]
PICTURES = os.environ.get("K544_ROW_PICTURES")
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


def ppm(path):
    with open(path, "rb") as f:
        _, size, _, px = f.read().split(b"\n", 3)
    w = int(size.split()[0])
    return lambda x, y: tuple(px[3 * (y * w + x) : 3 * (y * w + x) + 3])


def texts(at, x0, x1, y0, y1):
    """The texts of a row as (left, right, height, best contrast to the pixel above them in their column)."""
    out, cur = [], None
    for x in range(x0, x1):
        ground = at(x, y0)
        ys = [y for y in range(y0, y1) if max(abs(a - b) for a, b in zip(at(x, y), ground)) > 6]
        if ys:
            best = max(ratio(at(x, y), ground) for y in ys)
            if cur and x - cur[1] <= 6:
                cur = [cur[0], x, min(cur[2], ys[0]), max(cur[3], ys[-1]), max(cur[4], best)]
            else:
                if cur:
                    out.append(cur)
                cur = [x, x, ys[0], ys[-1], best]
    if cur:
        out.append(cur)
    return [(a, b, d - c + 1, r) for a, b, c, d, r in out]


# Kick has notes on the rows 0, 10, 16 and 26, a beat is four rows, a bar sixteen; the song plays 24 of the pattern's 32 rows.
STATES = [("a bar's row", ["tracker cursor 0 0 0 0"]), ("a bar's row, the instrument", ["tracker cursor 0 16 0 1"]), ("a bar's row, the volume", ["tracker cursor 0 0 0 2"]),
          ("a bar's row, the pan", ["tracker cursor 0 0 0 3"]), ("a bar's row, the effect", ["tracker cursor 0 0 0 4"]), ("a beat's row", ["tracker cursor 1 4 0 0"]),
          ("a plain row", ["tracker cursor 0 10 0 0"]), ("a plain row, the instrument", ["tracker cursor 0 10 0 1"]), ("past the song's end", ["tracker cursor 0 26 0 0"]),
          ("a bar's row, selected", ["tracker cursor 0 0 0 0", "tracker select 0 0 2 6"]), ("a plain row, selected", ["tracker cursor 0 10 0 1", "tracker select 0 8 3 12"]),
          ("past the song's end, selected", ["tracker cursor 0 26 0 0", "tracker select 0 24 3 28"])]

for mode in ("high-light", "high-dark", "light", "dark"):
    d = os.path.join(work, mode)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d + "/gridline")
    os.makedirs(d + "/home")
    with open(song, encoding="utf-8") as f:
        j = json.load(f)
    pat = next(p for p in j["patterns"] if p["name"] == "Break A")
    kick, snare = sorted(pat["notes"], key=int)[:2]
    pat["notes"][kick][0]["trk"] = "00"  # an imported pattern, longer than the song plays it
    pat["notes"][kick][0]["pan"] = 0.25
    pat["notes"][snare][0]["pan"] = -0.25
    for c in j["playlist"]:
        if c.get("pattern") == pat["id"]:
            c["length"] = 24 * 24
    with open(d + "/song.gridline.json", "w", encoding="utf-8") as f:
        json.dump(j, f)
    with open(d + "/gridline/settings.json", "w", encoding="utf-8") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": "tracker", "theme.mode": mode, "ui.darkTheme": "dark" in mode}}, f)
    lines, shots, t = ["6 toasts clear", "20 move 95 103", "22 down 0", "24 up 0", "30 move 700 880", "34 tracker focus"], [], 40
    high, full = mode.startswith("high"), mode != "dark"  # (full: every text of the row is measured)
    for edit in ("off", "on"):
        lines.append("%d tracker edit %s" % (t, edit))
        for name, cmds in STATES if full else STATES[:1]:
            lines += ["%d %s" % (t + 1 + k, c) for k, c in enumerate(cmds)]
            shots.append((name + (", Edit mode" if edit == "on" else ""), "%s/s%d.ppm" % (d, len(shots))))
            lines += ["%d shot \"%s\"" % (t + 6, shots[-1][1]), "%d tracker geometry" % (t + 6)]
            t += 9
    if full:  # playing: the current row follows the song, then stands while the song goes on
        for name, follow in (("playing, on the row", "on"), ("playing, beside the row", "off")):
            lines += ["%d tracker edit off" % t, "%d tracker follow %s" % (t, follow), "%d tracker cursor 0 0 0 0" % (t + 1), "%d playvia button" % (t + 2)]
            shots.append((name, "%s/s%d.ppm" % (d, len(shots))))
            lines += ["%d shot \"%s\"" % (t + 20, shots[-1][1]), "%d tracker geometry" % (t + 20), "%d playvia button" % (t + 22)]
            t += 30
    with open(d + "/in.txt", "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    env = dict(os.environ, CI="1", SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_NO_NETWORK="1", GRIDLINE_CONFIG_HOME=d, HOME=d + "/home")
    r = subprocess.run([app, d + "/song.gridline.json", "--hidden", "--no-ui-sounds", "--no-update-check", "--size", "2880x1800", "--ui-scale", "2", "--fixed-dt", "16",
                        "--frames", str(t + 10), "--dev-input", d + "/in.txt"], env=env, capture_output=True, text=True, timeout=400)
    geo = re.findall(r"tracker geometry frame \d+: area (\S+) (\S+) (\S+) (\S+) row (\S+) cursor (\S+) (\S+) (\S+) (\S+)", r.stdout)
    ok(r.returncode == 0 and len(geo) == len(shots) and all(os.path.exists(p) for _, p in shots), "%s: the app ran and drew %d of %d pictures" % (mode, sum(os.path.exists(p) for _, p in shots), len(shots)))
    for (name, path), g in zip(shots, geo):
        if not os.path.exists(path):
            continue
        at = ppm(path)
        x0, x1, rh, cy = 2 * float(g[0]), 2 * float(g[2]), 2 * float(g[4]), 2 * float(g[6])
        row = texts(at, int(x0) + 4, int(x1) - 4, int(cy) + 5, int(cy + rh) - 4)
        words, dots = [t for t in row if t[2] > 6], [t for t in row if t[2] <= 6]
        if full:
            ok(len(words) >= 2 and len(dots) >= 20, "%s, %s: its texts and dots are there (%d, %d)" % (mode, name, len(words), len(dots)))
            for what, them, need in (("text", words, 4.5), ("dot", dots, 3.0))[: 2 if high else 1]:
                low = min(them, key=lambda t: t[3], default=(0, 0, 0, 0))
                ok(low[3] >= need - 0.05, "%s, %s: every %s reads (the weakest %.2f:1, at %d)" % (mode, name, what, low[3], low[0]))
        if high:
            edge, mid, near = at(int(x0) + 6, int(cy)), at(int(x0) + 6, int(cy) + 6), at(int(x0) + 6, int(cy) - 4)
            ok(ratio(edge, near) >= 1.5 or ratio(edge, mid) >= 1.5, "%s, %s: the row has its edge line" % (mode, name))
        elif name == "a bar's row":
            ground, want = at(int(x0) + 8, int(cy) + 6), {"dark": (81, 64, 44), "light": (180, 156, 129)}[mode]
            ok(max(abs(a - b) for a, b in zip(ground, want)) <= 2, "%s: the bar's row keeps its ground (%s)" % (mode, ground))
        if mode == "dark":  # the note in the cursor's box
            bx0, bx1 = 2 * float(g[5]) + 4, 2 * float(g[7]) - 4
            box = texts(at, int(bx0), int(bx1), int(cy) + 5, int(cy + rh) - 4)
            low = min((t[3] for t in box if t[2] > 6), default=0)
            ok(low >= 4.45, "dark, %s: the note in the cursor's box reads (%.2f:1)" % (name, low))
        if not PICTURES:
            os.remove(path)
print("%d failed" % bad)
sys.exit(1 if bad else 0)
