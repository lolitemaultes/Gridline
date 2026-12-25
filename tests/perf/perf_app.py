#!/usr/bin/env python3
# Gridline - K-471 P0 (0.8.0): the app benchmarks as tests (B1 start, B2 open, B3 frames, B5 memory). Each
# runs its tool in tools/perf (short by default, the full matrix with GRIDLINE_PERF_FULL=1) and checks
# what can be counted: every report is complete, every start-up step is stamped in order, the opens are
# timed, the drag was measured, the memory snapshots are all there. Times are printed, never judged,
# unless GRIDLINE_PERF_GATE=1 asks (on the quiet reference machine): then compare.py --gate judges this
# run against tests/perf/baseline-<machine>.json when it has numbers for this machine.
#
#   perf_app.py <gridline-app> <gridline-cli> <tools/perf> <demo.json> <out-folder> startup|open|frames|memory
import json
import os
import re
import shutil
import subprocess
import sys

app, cli, tools, demo, out, which = sys.argv[1:7]
sys.path.insert(0, tools)
import perfcommon as pc  # noqa: E402

failures = 0
checks = 0


def expect(ok, name):
    global failures, checks
    checks += 1
    print("%s %d - %s" % ("ok" if ok else "not ok", checks, name))
    sys.stdout.flush()
    if not ok:
        failures += 1


def tool(script, *args):
    p = subprocess.run([sys.executable, "-I", os.path.join(tools, script)] + list(args), stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    text = p.stdout.decode("utf-8", "replace")
    print(text)
    return p.returncode, text


def machine_slug():
    m = pc.machine()
    s = "%s-%s-%s" % (m["system"], m["arch"], m["cpu"])
    return re.sub(r"[^a-z0-9]+", "-", s.lower()).strip("-")


def gate(section, result_path):
    if not pc.gate_mode():
        return
    base = os.path.join(os.path.dirname(os.path.abspath(__file__)), "baseline-%s.json" % machine_slug())
    if not os.path.exists(base):
        print("# no baseline for this machine (%s): nothing to judge" % os.path.basename(base))
        return
    with open(base) as f:
        b = json.load(f).get(section)
    if not b:
        print("# the baseline has no %s numbers" % section)
        return
    bp = os.path.join(out, "baseline_%s.json" % section)
    pc.save_json(bp, b)
    rc, _ = tool("compare.py", bp, result_path, "--gate")
    expect(rc == 0, "%s: nothing got worse than the baseline (time gate on)" % section)


if os.path.isdir(out):
    shutil.rmtree(out)
os.makedirs(out)
print("# load average %.1f%s" % (pc.load_avg(), " (full matrix)" if pc.full_mode() else ""))

if which == "startup":
    rc, text = tool("startup.py", app, os.path.join(out, "warm"), "--case", "warm")
    expect(rc == 0, "startup.py ran")
    res = json.load(open(os.path.join(out, "warm", "startup.json"))) if rc == 0 else {}
    steps = ["main", "sdl_ready", "window_gl_ready", "fonts_ready", "Loading interface", "Reading settings", "Starting audio engine",
             "Scanning MIDI devices", "Loading the plugin list", "Preparing instruments and effects", "Opening project", "Ready", "first_frame"]
    for r in res.get("reports", []):
        names = [m["name"] for m in r["marks"]]
        expect(names == steps, "every start-up step stamped once, in order (%s)" % ", ".join(n for n in names if n not in steps))
        ts = [m["t_ms"] for m in r["marks"]]
        expect(all(b >= a for a, b in zip(ts, ts[1:])) and ts[0] > 0, "the stamps run forward from the process start")
        # K-471 P6 (counting gate): the splash draws one frame per step; it no longer renders until its bar
        # has caught up (~790 ms of the start in the baseline).
        sf = r.get("notes", {}).get("splash_frames")
        expect(sf is not None and sf <= 8, "the splash draws one frame per step, at most 8 (%s)" % sf)
        # K-471 P6 (counting gate): an English start reads none of the CJK fallback font into memory (the
        # file is mapped: only the parts a CJK glyph look-up touches are ever read).
        cjk = r.get("notes", {}).get("cjk_font_bytes")
        expect(cjk is not None and cjk == 0, "an English start reads no CJK font bytes (%s)" % cjk)
    expect(res.get("steps", {}).get("total_to_first_frame", {}).get("median", 0) > 0, "the start to the first frame is measured")
    gate("startup", os.path.join(out, "warm", "startup.json"))
elif which == "open":
    rc, text = tool("open.py", app, cli, out, "--demo", demo)
    expect(rc == 0, "open.py ran")
    res = json.load(open(os.path.join(out, "open.json"))) if rc == 0 else {}
    for name in ("S", "M"):
        p = res.get("projects", {}).get(name, {})
        s = p.get("summary", {})
        expect(s.get("loader_ms", {}).get("median", 0) > 0 and s.get("swap_ms", {}).get("median", 0) > 0,
               "%s: the loader's time and the swap frame are stamped" % name)
        runs = p.get("runs", [])
        expect(len(runs) > 0 and s.get("longest_frame_ms", {}).get("n", 0) == len(runs), "%s: the frames of the open are measured" % name)
        expect(len(runs) > 0 and all(r.get("builds") is not None for r in runs), "%s: the program builds are counted" % name)
        # K-471 P2 (counting gate): an open builds the program once (the swap), not again for nothing.
        expect(len(runs) > 0 and all(r.get("builds_open") == 1 for r in runs),
               "%s: the open builds the program once (%s)" % (name, [r.get("builds_open") for r in runs]))
        # K-471 P7 (counting gate): the swap's build warms up no effect: the loader did, a unit per slice,
        # so their first-block allocations (a delay's lines: megabytes zeroed) never land in the swap frame.
        expect(len(runs) > 0 and all(r.get("fx_warmups_open") == 0 for r in runs),
               "%s: the swap warms up no effect (%s)" % (name, [r.get("fx_warmups_open") for r in runs]))
    gate("open", os.path.join(out, "open.json"))
elif which == "frames":
    proj = demo
    rc, text = tool("frames.py", app, out, "--project", "S=" + proj, "--scenarios", "idle,play,knob,fader")
    expect(rc == 0, "frames.py ran")
    res = json.load(open(os.path.join(out, "frames.json"))) if rc == 0 else {}
    rows = res.get("rows", [])
    for r in rows:
        if r["scenario"] in ("idle", "play"):
            expect(r.get("frames") == 120 and r.get("cpu_ms_median", 0) > 0, "%s %s %s: 120 profiled frames" % (r["layout"], r["theme"], r["scenario"]))
        else:
            what = "fader" if r["scenario"] == "fader" else "knob"
            expect("error" not in r and r.get("frames", 0) >= 60, "%s %s: the %s drag was measured (%s)" % (r["layout"], r["theme"], what, r.get("error", "")))
            # K-471 P2 (counting gate): a knob drag patches the playing program, it never builds one.
            # K-471 P9: a mixer fader drag likewise (the plan's P5 gap check).
            expect("error" not in r and r.get("builds_per_drag_frame", 1) == 0,
                   "%s %s: the %s drag builds no program (builds per drag frame %s)" % (r["layout"], r["theme"], what, r.get("builds_per_drag_frame")))
    expect(len(rows) >= 4, "every scenario ran")
    gate("frames", os.path.join(out, "frames.json"))
elif which == "memory":
    rc, so, se = pc.run_cli(cli, pc.fresh(os.path.join(out, "cli")), ["bench", "--make-project", "M", os.path.join(out, "bench_M.gridline")])
    expect(rc == 0, "the M project is made")
    rc, text = tool("memory.py", app, os.path.join(out, "mem"), "--project", os.path.join(out, "bench_M.gridline"), "--demo", demo)
    expect(rc == 0, "memory.py ran")
    res = json.load(open(os.path.join(out, "mem", "memory.json"))) if rc == 0 else {}
    labels = [s["label"] for s in res.get("snapshots", [])]
    want = ["first_frame", "start", "open", "edits"] + ["close_%d" % c for c in range(res.get("cycles", 0))]
    expect(all(w in labels for w in want) and labels[-1] == "exit", "every memory snapshot taken (%s)" % ", ".join(labels))
    snaps = {s["label"]: s for s in res.get("snapshots", [])}
    expect(snaps.get("open", {}).get("channels") == 60, "the project was open at the 'open' snapshot")
    expect(snaps.get("edits", {}).get("undo_steps", 0) > snaps.get("open", {}).get("undo_steps", 0), "the edits made undo steps")
    expect(snaps.get("close_0", {}).get("channels", -1) == 0, "the empty project replaced it at the close")
    expect("growth_first_to_last_close_mb" in res, "the growth over the cycles is reported")
    gate("memory", os.path.join(out, "mem", "memory.json"))
else:
    expect(False, "unknown benchmark " + which)

print("1..%d" % checks)
if failures:
    print("FAILED: %d/%d" % (failures, checks))
else:
    shutil.rmtree(out, ignore_errors=True)
sys.exit(1 if failures else 0)
