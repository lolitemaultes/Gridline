#!/usr/bin/env python3
# Gridline - K-479 P5c: the Capture popover in the real app (hidden, an isolated config folder and HOME, SDL's dummy
# audio driver, a stand-in MIDI keyboard: GRIDLINE_TEST_MIDI=fake), Dark and Light, in its three cases: played while
# stopped (two inputs: From, Tempo and Starts on show), played over a loop (Passes shows), and the smallest (one input,
# playing, no loop):
#   - one grid ("capture layout", window px): every row label on one x (the headings too); every control on one left
#     edge; the full-width rows (the widest, the tempo field with Use, the footer) on one right edge, the column's;
#     one pitch between the rows of a section; one gap above every section's heading and one distance from it to its
#     first row; every row and the footer one height; the same padding on all four sides, and nothing outside it;
#   - every segmented control's frame is drawn all round: its bottom and top edges stand out from the popover's
#     background (Light drew no bottom edge: the shared ui::Segmented's styled inset had only a top shadow);
#   - every row label reads at AA (4.5:1) on the popover's background.
#   python3 k479_popover_app.py <gridline-app> <song.gridline.json> <out dir>
import os
import re
import shutil
import subprocess
import sys

APP, DEMO, OUT = sys.argv[1], sys.argv[2], sys.argv[3]
failures = []
passed = 0


def fail(msg):
    failures.append(msg)
    print("FAIL: " + msg)


def ok(cond, msg):
    global passed
    if cond:
        passed += 1
        print("ok " + msg)
    else:
        fail(msg)


def read_ppm(path):
    with open(path, "rb") as f:
        data = f.read()
    m = re.match(rb"P6\s+(\d+)\s+(\d+)\s+(\d+)\s", data)
    w, h = int(m.group(1)), int(m.group(2))
    return w, h, data[m.end():]


def px(img, x, y):
    w, _, d = img
    i = (y * w + x) * 3
    return d[i], d[i + 1], d[i + 2]


def lum(c):
    def ch(v):
        v = v / 255.0
        return v / 12.92 if v <= 0.03928 else ((v + 0.055) / 1.055) ** 2.4
    return 0.2126 * ch(c[0]) + 0.7152 * ch(c[1]) + 0.0722 * ch(c[2])


def contrast(a, b):
    la, lb = lum(a), lum(b)
    return (max(la, lb) + 0.05) / (min(la, lb) + 0.05)


def run(tag, theme, case):
    d = os.path.join(OUT, tag)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, "cfg", "gridline"))
    os.makedirs(os.path.join(d, "home"))
    dark = "true" if theme == "dark" else "false"
    with open(os.path.join(d, "cfg", "gridline", "settings.json"), "w") as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "theme.mode": "%s", "ui.darkTheme": %s}}\n' % (theme, dark))
    with open(os.path.join(d, "cfg", "gridline", "midi.json"), "w") as f:
        f.write('{"inputs": [{"name": "K479 Keys", "enabled": 1, "port": 0, "controller": "", "notes": 1},'
                ' {"name": "K479 Pads", "enabled": 1, "port": 0, "controller": "", "notes": 1}]}\n')
    shutil.copy(DEMO, os.path.join(d, "song.gridline.json"))
    sends = ""
    for i in range(16):  # 16 8ths at 92 BPM, accented on the beats, while stopped: the tempo row shows
        on = 1000 + i * 326
        sends += '10 midifake later %d "K479 Keys" 0x90 60 %d\n10 midifake later %d "K479 Keys" 0x80 60 0\n' % (on, 110 if i % 2 == 0 else 60, on + 120)
    extra = ""
    if case == "undone":  # P6: a recording takes three notes and is undone: the "Undone recordings" row; capturing
        # without it takes nothing, with it takes the three
        sends = ""
        inputs = '6 midifake in add "K479 Keys"\n7 waitfor "midi-open:K479 Keys" 10\n'
        play = "8 recopt arm 1\n9 sdlkey space down\n10 sdlkey space up\n"
        for i, f in enumerate((12, 14, 16)):
            play += '%d midifake send "K479 Keys" 0x90 %d 100\n%d midifake send "K479 Keys" 0x80 %d 0\n' % (f, 60 + i * 4, f + 1, 60 + i * 4)
        play += "13 waitfor never 0.3\n15 waitfor never 0.3\n17 waitfor never 0.3\n19 sdlkey space down\n20 sdlkey space up\n21 recopt arm 0\n22 recopt list\n23 undo\n24 capture\n"
        extra = "32 capture recorded\n33 recopt list\n"
    elif case == "stop":  # a second input plays a note in the phrase: the From row
        sends += '10 midifake later 2304 "K479 Pads" 0x90 67 90\n10 midifake later 2424 "K479 Pads" 0x80 67 0\n'
        inputs = '6 midifake in add "K479 Keys"\n6 midifake in add "K479 Pads"\n7 waitfor "midi-open:K479 Keys|K479 Pads" 10\n'
        play = ""
    else:
        inputs = '6 midifake in add "K479 Keys"\n7 waitfor "midi-open:K479 Keys" 10\n'
        play = ("8 sdlkey l down\n9 sdlkey l up\n" if case == "loop" else "") + "11 sdlkey space down\n12 sdlkey space up\n"  # L: pattern mode
    shot = os.path.join(d, "pop.ppm")
    if case == "undone":
        script = ('4 waitfor midi-settled 5\n5 toasts clear\n' + inputs + play +
                  '26 sdlat capture\n27 sdldown 1\n28 sdlup 1\n30 shot "%s"\n31 capture layout\n' % shot + extra + '34 quit discard\n')
    else:
        script = ('4 waitfor midi-settled 5\n5 toasts clear\n' + inputs + play + sends + '14 waitfor never 7.5\n'
                  '18 sdlat capture\n20 sdldown 1\n21 sdlup 1\n30 shot "%s"\n31 capture layout\n34 quit discard\n' % shot)
    with open(os.path.join(d, "input.txt"), "w") as f:
        f.write(script)
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=os.path.join(d, "cfg"), HOME=os.path.join(d, "home"), GRIDLINE_TEST_MIDI="fake")
    p = subprocess.run([APP, os.path.join(d, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--no-update-check", "--size", "1440x900",
                        "--dev-input", os.path.join(d, "input.txt")], env=env, capture_output=True, text=True, timeout=240)
    with open(os.path.join(d, "run.log"), "w") as f:
        f.write(p.stdout + "\n---- stderr ----\n" + p.stderr)
    m = re.search(r"capture layout frame \d+: pad (-?\d+) (-?\d+) (-?\d+) (-?\d+) win (-?\d+) (-?\d+) (\d+) (\d+)", p.stdout)
    order = [(r[0], [int(v) for v in r[1:]]) for r in re.findall(r"capture row (\S+) label (-?\d+) x (-?\d+)\.\.(-?\d+) y (-?\d+)\.\.(-?\d+)", p.stdout)]
    if p.returncode != 0 or not m or not os.path.exists(shot) or not order:
        fail("%s %s: the popover was drawn and dumped (rc %d)" % (case, theme, p.returncode))
        return None
    v = [int(x) for x in m.groups()]
    if case == "undone":
        rec = re.search(r"recnotes frame 22: [^\n]*", p.stdout)
        plain = re.search(r"capture frame 24: notes (-?\d+)", p.stdout)
        asked = re.search(r"capture frame 32: notes (-?\d+)[^\n]*undo \"([^\"]*)\"", p.stdout)
        ok(rec is not None and "notes 3" in rec.group(0), "undone %s: the recording took three notes (%s)" % (theme, rec.group(0) if rec else "none"))
        ok(plain is not None and plain.group(1) == "0", "undone %s: undone, a plain capture still takes none of them" % theme)
        ok(asked is not None and asked.group(1) == "3" and asked.group(2) == "Capture 3 notes",
           "undone %s: with Undone recordings on, the capture takes the three, one undo step (%s)" % (theme, asked.group(0) if asked else "none"))
    return read_ppm(shot), v[4:], v[:4], order


EXPECT = {"stop": ["take", "from", "tempo", "starts", "quant", "listen", "keep"],
          "loop": ["take", "passes", "quant", "listen", "keep"],
          "small": ["take", "quant", "listen", "keep"],
          "undone": ["take", "undone", "quant", "listen", "keep"]}

for case in ("stop", "loop", "small", "undone"):
    for theme in ("dark", "light"):
        r = run("pop_%s_%s" % (case, theme), theme, case)
        if not r:
            continue
        img, (wx, wy, ww, wh), pad, order = r
        tag = "%s %s" % (case, theme)
        rows = dict(order)
        controls = [(n, v) for n, v in order if not n.startswith("heading:") and n != "footer"]
        headings = [(n, v) for n, v in order if n.startswith("heading:")]
        ok([n for n, _ in controls] == EXPECT[case], "%s: the rows the case shows (%s)" % (tag, " ".join(n for n, _ in controls)))
        # ---- the grid ----
        ok(pad[0] == pad[1] == pad[2] == pad[3] and pad[0] > 0, "%s: the same padding on all four sides (%s)" % (tag, pad))
        lx = {v[0] for _, v in controls} | {v[1] for _, v in headings} | {rows["footer"][1]}
        ok(len(lx) == 1 and lx == {pad[0]}, "%s: every label, heading and the footer on the padding's edge (x %s)" % (tag, sorted(lx)))
        cx = {v[1] for _, v in controls}
        ok(len(cx) == 1, "%s: every control on one left edge (x %s)" % (tag, sorted(cx)))
        right = ww - pad[2]
        full = [v[2] for n, v in controls if n == "tempo"] + [rows["footer"][2], max(v[2] for _, v in controls)]
        full += [v[2] for _, v in headings]
        ok(set(full) == {right}, "%s: the full-width rows, the rules and the footer end on the column's right edge (%s, edge %d)" % (tag, full, right))
        inside = all(pad[0] <= v[1] and v[2] <= ww - pad[2] and pad[1] <= v[3] and v[4] <= wh - pad[3] for _, v in order)
        ok(inside, "%s: nothing outside the padding" % tag)
        pitches, gaps, firsts, prev, sec = set(), set(), set(), None, None
        for n, v in order:
            if n.startswith("heading:"):
                if prev is not None:
                    gaps.add(v[3] - prev[4])
                sec, prev = n, v
                continue
            if n == "footer":
                break
            if prev is not None and not order[order.index((n, v)) - 1][0].startswith("heading:"):
                pitches.add(v[3] - prev[3])
            elif prev is not None:
                firsts.add(v[3] - prev[3])  # a section's first row under its heading
            prev = v
        ok(len(pitches) <= 1, "%s: one pitch between the rows of a section (%s)" % (tag, sorted(pitches)))
        ok(len(gaps) == 1, "%s: one gap above every section's heading (%s)" % (tag, sorted(gaps)))
        ok(len(firsts) == 1, "%s: every section's first row the same distance under its heading (%s)" % (tag, sorted(firsts)))
        heights = {v[4] - v[3] for _, v in controls} | {rows["footer"][4] - rows["footer"][3]}
        ok(len(heights) == 1, "%s: every row and the footer one height (%s)" % (tag, sorted(heights)))
        # ---- the frames and the labels' contrast ----
        bg = px(img, wx + 3, wy + wh // 2)  # the popover's background, inside its left padding
        for name, (_, x0, x1, y0, y1) in controls:
            if name == "tempo":
                continue
            x = wx + x1 - 6  # inside the last segment, away from the chosen one and the rounded corners
            bottom, below = px(img, x, wy + y1 - 1), px(img, x, wy + y1 + 1)
            top, above = px(img, x, wy + y0), px(img, x, wy + y0 - 2)
            ok(contrast(bottom, below) >= 1.25, "%s: %s: the frame's bottom edge shows (%s on %s: %.2f:1)" % (tag, name, bottom, below, contrast(bottom, below)))
            ok(contrast(top, above) >= 1.25, "%s: %s: the frame's top edge shows (%s on %s: %.2f:1)" % (tag, name, top, above, contrast(top, above)))
        for name, (lx0, x0, x1, y0, y1) in controls:
            best = 1.0
            for yy in range(wy + y0 + 2, wy + y1 - 2):
                for xx in range(wx + lx0, wx + x0 - 8):
                    best = max(best, contrast(px(img, xx, yy), bg))
            ok(best >= 4.5, "%s: the %s label reads at AA (%.2f:1 on %s)" % (tag, name, best, bg))

print("%d passed, %d failed" % (passed, len(failures)))
sys.exit(1 if failures else 0)
