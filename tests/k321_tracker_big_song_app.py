#!/usr/bin/env python3
"""Gridline: the Tracker's band with a big song and a long file name, in the real app (hidden, isolated config and HOME):
  - the sample list shows a long sample name with "..." inside its box, never cut at the edge, and the whole name as its hint;
  - with 150 channels the three-digit numbers of the scopes stand clear of their cell's edge, as the two-digit ones do;
  - a song of 99 channels keeps its narrow scopes, all of them in view;
  - from 99 to 100 channels and back (an added channel, its undo, another person's channel in a shared song, and its removal) with the last channel
    selected: the scopes hold every channel, and a click on the last cell mutes that very channel; on the last page too.
Dark and Light, 100 and 200 %.
    python3 k321_tracker_big_song_app.py <gridline-app> <song.gridline.json> <out dir>"""
import json
import os
import re
import shutil
import struct
import subprocess
import sys

APP, DEMO, OUT = (os.path.abspath(x) for x in sys.argv[1:4])
NAME = "ASampleWithQuiteALongNameForASmallBoxInTheBand.wav"  # (no spaces: the box's edge always falls on a letter)
shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
failed = 0


def check(cond, name):
    global failed
    failed += 0 if cond else 1
    print(("ok - " if cond else "FAIL - ") + name, flush=True)


with open(f"{OUT}/{NAME}", "wb") as f:
    data = b"\0\0" * 2205
    f.write(b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 1, 22050, 44100, 2, 16) + b"data" + struct.pack("<I", len(data)) + data)


def song(n):
    with open(DEMO, encoding="utf-8") as f:
        s = json.load(f)
    s["channels"] = [{"color": 5219296, "gain": 0.8, "id": 1000 + i, "mixerTrack": 0, "muted": False, "name": f"Take {i + 1}", "pan": 0, "pitch": 0,
                      "plugin": {"type": "gl.sampler", "data": f"{OUT}/{NAME}", "params": []}} for i in range(n)]
    s["nextId"] = 5000
    path = f"{OUT}/song{n}.gridline.json"
    with open(path, "w", encoding="utf-8") as f:
        json.dump(s, f)
    return path


def run(tag, path, theme, k):
    cfg = f"{OUT}/cfg_{tag}"
    os.makedirs(cfg + "/gridline")
    with open(cfg + "/gridline/settings.json", "w", encoding="utf-8") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": "tracker", "theme.mode": theme, "ui.darkTheme": theme == "dark"}}, f)
    with open(cfg + "/in.txt", "w", encoding="utf-8") as f:
        f.write(f"5 toasts clear\n6 a11y tree on\n20 move 1290 41\n40 hint\n41 move 700 700\n44 a11y tree dump {cfg}/tree.tsv\n")
    env = dict(os.environ, HOME=cfg, GRIDLINE_CONFIG_HOME=cfg, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1")
    p = subprocess.run([APP, path, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--layout", "tracker", "--size", f"{1440 * k}x{900 * k}", "--ui-scale", str(k), "--frames", "60",
                        "--dev-input", cfg + "/in.txt", "--align-audit", cfg + "/audit.tsv", "--screenshot", cfg + "/a.ppm"], env=env, capture_output=True, text=True, timeout=300)
    with open(cfg + "/log.txt", "w", encoding="utf-8") as f:
        f.write(p.stdout + p.stderr)
    if p.returncode:
        sys.exit(f"FAIL - {tag}: gridline-app ended with {p.returncode}\n{p.stderr[-2000:]}")
    with open(cfg + "/tree.tsv", encoding="utf-8") as f:
        rows = [r.rstrip("\n").split("\t") for r in f]
    cells = [[float(v) for v in r[-1].split(",")] for r in rows if len(r) > 4 and "scope" in r[1].lower() and re.search(r"Take \d+ ", "\t".join(r))]
    with open(cfg + "/audit.tsv", encoding="utf-8", errors="replace") as f:
        cut = [r.strip() for r in f if "\tclip\t" in r and "ASampleWith" in r]
    with open(cfg + "/a.ppm", "rb") as f:
        px = f.read()
    m = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", px)
    w, at = int(m[1]), m.end()
    return cells, cut, p.stdout, lambda x, y: px[at + 3 * (y * w + x):at + 3 * (y * w + x) + 3]


big, small = song(150), song(99)
for theme in ("dark", "light"):
    for k in (1, 2):
        tag = f"{theme}_{100 * k}"
        cells, cut, text, at = run(tag, big, theme, k)
        check(not cut, f"{tag}: the sample's name is not cut at the box's edge ({cut[:1]})")
        m = re.search(r"^hint frame \d+: (.*)$", text, re.M)
        check(m is not None and m[1] == NAME, f"{tag}: its hint is the whole name ({m and m[1]})")
        check(len(cells) >= 100, f"{tag}: the scopes are there ({len(cells)})")
        # The last 3 px of a cell beside its number are the same in every cell: its edge alone, never a digit's part.
        def edge(c):
            return [at(int(c[2] * k) - 1 - d, int(c[1] * k) + 2 * k + y) for d in range(3 * k) for y in range(9 * k)]
        same = [i + 1 for i, c in enumerate(cells) if edge(c) != edge(cells[10])]
        check(bool(cells) and not same, f"{tag}: every number stands clear of its cell's edge (not: {same[:8]})")
cells, _, _, _ = run("ninetynine", small, "dark", 1)
check(len(cells) == 99, f"99 channels: every scope in view ({len(cells)})")


def process(tag, args, script, layout="tracker", frames=0):
    cfg = f"{OUT}/cfg_{tag}"
    os.makedirs(cfg + "/gridline")
    with open(cfg + "/gridline/settings.json", "w", encoding="utf-8") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layoutDev": True, "ui.layout": layout}}, f)
    with open(cfg + "/in.txt", "w", encoding="utf-8") as f:
        f.write(f"4 toasts clear\n5 a11y tree on\n{script}")
    env = dict(os.environ, HOME=cfg, GRIDLINE_CONFIG_HOME=cfg, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1")
    log = open(cfg + "/log.txt", "w", encoding="utf-8")
    return subprocess.Popen([APP, *args, "--hidden", "--no-ui-sounds", "--no-update-check", "--layout", layout, "--size", "1440x900", "--dev-input", cfg + "/in.txt"] + (["--fixed-dt", "16", "--frames", str(frames)] if frames else []), env=env, stdout=log, stderr=log)


def scopes(path):
    """The scopes of a dumped tree: (channel's name, box)."""
    if not os.path.exists(path):
        return []
    with open(path, encoding="utf-8") as f:
        rows = [r.rstrip("\n").split("\t") for r in f]
    return [(r[3], [float(v) for v in r[-1].split(",")]) for r in rows if len(r) > 4 and "scope" in r[1].lower() and "both buttons" in "\t".join(r)]


def muted(path):
    if not os.path.exists(path):
        return None
    with open(path, encoding="utf-8") as f:
        return [i + 1 for i, c in enumerate(json.load(f)["channels"]) if c.get("muted")]


# The last cell of the page, by a real click: first where it is, then the click.
def last_cell(tag, path, n, change):
    tree, out = f"{OUT}/{tag}.tsv", f"{OUT}/{tag}.gridline.json"
    first = f"10 tracker cursor {n - 1} 0 0\n20 a11y tree dump {OUT}/{tag}_0.tsv\n{change}"
    process(tag + "_where", [path], first + f"60 a11y tree dump {tree}\n", frames=66).wait(300)
    cells = scopes(tree)
    if not cells:
        return scopes(f"{OUT}/{tag}_0.tsv"), cells, None
    _, (x0, y0, x1, y1) = cells[-1]
    process(tag, [path], first + f"60 move {x1 - 3:.0f} {(y0 + y1) / 2:.0f}\n64 down 0\n67 up 0\n74 save \"{out}\"\n", frames=80).wait(300)
    return scopes(f"{OUT}/{tag}_0.tsv"), cells, muted(out)


was, now, hit = last_cell("added", small, 99, "30 collab edit New\n")
check(len(was) == 99 and len(now) == 100 and now[-1][0] == "New", f"a channel added to 99: {len(was)} scopes, then {len(now)}, the last one {now[-1:]}")
check(hit == [100], f"its cell, the last one, mutes channel 100 ({hit})")
was, now, hit = last_cell("undone", small, 99, "30 collab edit New\n40 undo\n")
check(len(now) == 99 and [c[1] for c in now] == [c[1] for c in was], f"undone: the 99 narrow scopes are back where they were ({len(now)})")
check(hit == [99], f"the last cell mutes channel 99 again ({hit})")
was, now, hit = last_cell("lastpage", big, 150, "")
check(len(now) == 42 and now[0][0] == "Take 109" and now[-1][0] == "Take 150", f"150 channels, the last one selected: its page shows 109 to 150 ({len(now)}, {now[:1]}, {now[-1:]})")
check(hit == [150], f"the last cell of the last page mutes channel 150 ({hit})")

# A shared song: Sam adds a channel to Alex's 99, then deletes it.
d = OUT + "/shared"
os.makedirs(d)
box = scopes(f"{OUT}/added.tsv")[-1:]
x, y = (box[0][1][2] - 3, (box[0][1][1] + box[0][1][3]) / 2) if box else (0, 0)
a = process("alex", [small], f"""10 collab profile Alex
11 tracker cursor 98 0 0
12 collab new "{d}/Alex/Song"
20 collab invite "{d}/invite.txt"
21 waitfor collab-invite-ready 60
22 waitfor collab-connected 120
23 waitfor collab-synced 90
24 a11y tree dump {d}/before.tsv
30 waitfor collab-channel:New 120
36 a11y tree dump {d}/more.tsv
40 move {x:.0f} {y:.0f}
44 down 0
47 up 0
54 save "{d}/clicked.gridline.json"
56 waitfor collab-synced 90
60 shot "{d}/go.ppm"
61 waitfor "file:{d}/undone.ppm" 120
62 waitfor never 4
66 a11y tree dump {d}/after.tsv
70 quit
""")
b = process("sam", [], f"""10 collab profile Sam
11 collab join "{d}/invite.txt" "{d}/Sam/Song"
12 waitfor collab-joined 120
13 waitfor collab-synced 90
14 waitfor never 3
20 collab edit New
24 waitfor "file:{d}/go.ppm" 180
26 rmchan 99
30 waitfor collab-synced 90
32 waitfor never 2
34 shot "{d}/undone.ppm"
40 waitfor never 6
44 quit
""", "studio")
codes = [p.wait(600) for p in (a, b)]
n0, n1, n2 = (scopes(f"{d}/{f}.tsv") for f in ("before", "more", "after"))
check(codes == [0, 0], f"a shared song: both ran ({codes})")
check(len(n0) == 99 and len(n1) == 100 and n1[-1][0] == "New", f"Sam adds a channel: {len(n0)} scopes, then {len(n1)}, the last one {n1[-1:]}")
check(muted(f"{d}/clicked.gridline.json") == [100], f"a click on the last cell mutes Sam's channel ({muted(f'{d}/clicked.gridline.json')})")
check(len(n2) == 99 and [c[1] for c in n2] == [c[1] for c in n0], f"Sam deletes it: 99 narrow scopes as before ({len(n2)})")
print(f"{failed} failed")
sys.exit(1 if failed else 0)
