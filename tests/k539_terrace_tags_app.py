# Gridline - Terrace's split tags stand whole inside the crossover graph, none over another, with their digits in the middle.
# The splits stand where the sound has them.
# The tag of a split at 20 Hz hung over the card's edge, and every tag's number sat too high.
#   python3 k539_terrace_tags_app.py <gridline-app> <out dir>
import os, re, shutil, subprocess, sys
app, out = sys.argv[1], sys.argv[2]
shutil.rmtree(out, ignore_errors=True)
env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_EDITOR_GEO="1")
env.pop("GRIDLINE_PLUGIN_WINDOW_SIZE", None)

def run(name, lines):
    d = os.path.join(out, name)
    os.makedirs(d + "/home")
    env.update(GRIDLINE_CONFIG_HOME=d, HOME=d + "/home", GRIDLINE_CRASH_TEST_SENTINEL=d + "/sentinel")
    open(d + "/in.txt", "w").write("".join(l + "\n" for l in lines))
    r = subprocess.run([app, "--hidden", "--no-ui-sounds", "--no-update-check", "--size", "2560x1600", "--plugin", "gl.terrace",
                        "--frames", "70", "--dev-input", d + "/in.txt", "--screenshot", d + "/x.ppm"], env=env, capture_output=True, text=True, timeout=300)
    open(d + "/run.out", "w").write(r.stdout + r.stderr)
    if os.path.exists(d + "/x.ppm"):
        os.remove(d + "/x.ppm")
    tags = {}
    for m in re.finditer(r"terracetag (\d) (\S+) (\S+) (\S+) (\S+) graph (\S+) (\S+) line (\S+) ink (\S+) scale (\S+) hot (\d)", r.stderr):
        tags[int(m[1])] = [float(m[i]) for i in range(2, 12)]
    if r.returncode or len(tags) < 2:
        sys.exit(f"{name}: gridline-app failed ({r.returncode}) or drew no split tags")
    return tags

bad = 0
def expect(ok, what):
    global bad
    bad += not ok
    print(("ok: " if ok else "FAIL: ") + what)

t0 = run("start", [])
last = max(t0)
ends = {"left": (0, t0[0][4] - 40), "right": (last, t0[last][5] + 40)}
for end, (k, x) in ends.items():
    y = t0[k][1] - 25
    t = run(end, [f"10 move {t0[k][6]:.0f} {y:.0f}", "14 down 0", f"18 move {(t0[k][6] + x) / 2:.0f} {y:.0f}", f"22 move {x:.0f} {y:.0f}", "28 up 0",
                                     "32 move 5 5"])
    line = t[k][6]
    edge = t[k][4] if end == "left" else t[k][5]
    expect(abs(line - edge) <= 3, f"split {k + 1} dragged to the {end} end (line {line}, graph's end {edge})")
    prev = None
    for i in sorted(t):
        x0, y0, x1, y1, g0, g1, _, ink, s, _ = t[i]
        expect(x0 >= g0 + 3 * s and x1 <= g1 - 3 * s, f"{end}: tag {i + 1} inside the graph ({x0}..{x1} in {g0}..{g1})")
        expect(prev is None or x0 >= prev + s, f"{end}: tag {i + 1} clear of the one before")
        expect(abs(ink - (y0 + y1) / 2) <= 0.6, f"{end}: tag {i + 1}'s digits in the middle ({ink} of {y0}..{y1})")
        prev = x1
# Automation or a preset can set a split under the one before it. The sound then keeps it a third of an octave above
# (terrace_dsp.cpp), and so does the graph: the lines and tags stay in order.
put = lambda n, hz: "mcp call set_parameter {'mixer':1,'slot':10,'param':'Split %d','value':%d}" % (n, hz)
t = run("order", [f"{10 + n} {put(n, hz)}" for n, hz in ((1, 8000), (2, 2000), (3, 500))])
lines = [t[i][6] for i in sorted(t)]
expect(lines[0] > (t0[0][4] + t0[0][5]) / 2 and lines[0] < lines[1] < lines[2], f"splits set to 8000, 2000 and 500 Hz stand in order: {lines}")
for i in sorted(t):
    expect(i == 0 or t[i][0] > t[i - 1][2], f"out of order: tag {i + 1} clear of the one before")
    expect(abs((t[i][0] + t[i][2]) / 2 - lines[i]) <= 30, f"out of order: tag {i + 1} at its line")
# All splits at the top sound at one place: each tag takes its own split, the line the first one that can move.
top = [f"{10 + n} {put(n, 20000)}" for n in (1, 2, 3)]
t = run("top", top)
hot = lambda t: [i + 1 for i in sorted(t) if t[i][9]]
for i in sorted(t):
    r = run(f"tag{i + 1}", top + [f"20 move {(t[i][0] + t[i][2]) / 2:.0f} {(t[i][1] + t[i][3]) / 2:.0f}"])
    expect(hot(r) == [i + 1], f"splits at the top: the pointer on tag {i + 1} takes split {hot(r)}")
line, y = t[0][6], t[0][1] - 20
r = run("line", top + [f"20 move {line - 3:.0f} {y:.0f}", "24 down 0", f"28 move {line - 100:.0f} {y:.0f}", f"32 move {line - 200:.0f} {y:.0f}", "38 up 0", "42 move 5 5"])
expect(abs(r[0][6] - line + 200) <= 6 and r[1][6] >= line - 1 and r[2][6] >= line - 1, f"splits at the top: dragging the line moves split 1 alone ({[r[i][6] for i in sorted(r)]})")
sys.exit(1 if bad else 0)
