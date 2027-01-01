#!/usr/bin/env python3
# Gridline - K-471 P0 / K-474 M2 (0.8.0): one baseline run of every benchmark, into one folder, with the
# machine's load noted before each part. Parts (any subset, in this order):
#   core      `gridline bench` on S (the demo), M, L and FL (FL Studio's largest demo, read in place, when present)
#   startup   B1, warm and fresh starts
#   open      B2, S, M, L and FL
#   frames    B3, S and L in Studio and Tracker x Dark/Light x 100/200 %: idle, playing, a knob drag
#   memory    B5, L opened and closed 20 times
#   realtime  K-474 B-1, the engine sets and the demo, every buffer and thread count at 48 kHz; 44.1 and
#             96 kHz at 64 and 256 frames
#   micro     K-474 B-3
#
#   baseline.py <gridline-app> <gridline-cli> <demo.json> <out-folder> [--parts core,startup,...] [--passes N]
#               [--rt-seconds S] [--quiet-below L --quiet-wait S]
# Every part runs `passes` times (default 3; realtime 2) so the noise can be stated; the summary JSON
# (out/baseline.json) holds every pass.
import argparse
import json
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # run with -I: the folder is not on the path
import perfcommon as pc  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
FL = "/Applications/FL Studio 2026.app/Contents/Resources/FL/Data/Demo projects/Demo songs/Mehdi Ebrahiminejad - Never Out.flp"


def py(script, *args, env=None):
    e = dict(os.environ)
    if env:
        e.update(env)
    t0 = time.time()
    p = subprocess.run([sys.executable, "-I", os.path.join(HERE, script)] + list(args), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=e)
    text = p.stdout.decode("utf-8", "replace")
    print(text)
    print("# %s took %.0f s (rc %d)" % (script, time.time() - t0, p.returncode))
    sys.stdout.flush()
    return p.returncode


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("app")
    ap.add_argument("cli")
    ap.add_argument("demo")
    ap.add_argument("out")
    ap.add_argument("--parts", default="core,startup,open,frames,memory,realtime,micro")
    ap.add_argument("--passes", type=int, default=3)
    ap.add_argument("--rt-seconds", type=float, default=8)
    ap.add_argument("--quiet-below", type=float, default=2.0)
    ap.add_argument("--quiet-wait", type=float, default=0)
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    full = {"GRIDLINE_PERF_FULL": "1"}
    projects = os.path.join(a.out, "projects")
    os.makedirs(projects, exist_ok=True)
    paths = {"S": a.demo}
    for n in ("M", "L"):
        p = os.path.join(projects, "bench_%s.gridline" % n)
        if not os.path.exists(p):
            rc, so, se = pc.run_cli(a.cli, pc.fresh(os.path.join(a.out, "cli_make")), ["bench", "--make-project", n, p])
            if rc != 0:
                raise RuntimeError(se)
        paths[n] = p
    if os.path.exists(FL):
        paths["FL"] = FL
    log = {"machine": pc.machine(), "parts": {}}
    if os.path.exists(os.path.join(a.out, "baseline_log.json")):  # parts run at different times add up
        with open(os.path.join(a.out, "baseline_log.json")) as f:
            log["parts"] = json.load(f).get("parts", {})
    for part in a.parts.split(","):
        load, quiet = pc.wait_quiet(a.quiet_below, a.quiet_wait)
        entry = {"load_before": load, "quiet": quiet, "started": time.strftime("%Y-%m-%d %H:%M:%S")}
        print("== %s (load %.1f%s)" % (part, load, "" if quiet else ", noisy"))
        sys.stdout.flush()
        if part == "core":
            for name, path in paths.items():
                for k in range(a.passes):
                    out = os.path.join(a.out, "core_%s_%d.json" % (name, k))
                    if os.path.exists(out):
                        os.remove(out)
                    args = ["bench", path, "--repeat", "5", "--threads", "1,4", "--render-seconds", "30", "--json", out]
                    if name in ("L", "FL"):
                        args = ["bench", path, "--repeat", "3", "--no-render", "--json", out]
                    rc, so, se = pc.run_cli(a.cli, pc.fresh(os.path.join(a.out, "cli_core")), args, timeout=3600)
                    print("core %s pass %d rc %d: %s" % (name, k, rc, so.strip()[:400]))
        elif part == "startup":
            for k in range(a.passes):
                py("startup.py", a.app, os.path.join(a.out, "startup_warm_%d" % k), "--case", "warm", "--runs", "7")
            py("startup.py", a.app, os.path.join(a.out, "startup_fresh"), "--case", "fresh", "--runs", "5")
        elif part == "open":
            for k in range(a.passes):
                py("open.py", a.app, a.cli, os.path.join(a.out, "open_%d" % k), "--demo", a.demo, "--projects", ",".join(paths), "--runs", "3")
        elif part == "frames":
            for k in range(a.passes if a.passes < 2 else 1):
                py("frames.py", a.app, os.path.join(a.out, "frames_%d" % k), "--project", "S=" + paths["S"], "--project", "L=" + paths["L"], env=full)
            # the noise of one cell, repeated
            for k in range(a.passes):
                py("frames.py", a.app, os.path.join(a.out, "frames_noise_%d" % k), "--project", "L=" + paths["L"], "--layouts", "studio",
                   "--themes", "dark", "--scales", "1")
        elif part == "memory":
            py("memory.py", a.app, os.path.join(a.out, "memory_L"), "--project", paths["L"], "--demo", a.demo, "--cycles", "20")
        elif part == "realtime":
            for k in range(max(2, a.passes - 1)):
                out = os.path.join(a.out, "realtime_48k_%d.json" % k)
                if os.path.exists(out):
                    os.remove(out)
                rc, so, se = pc.run_cli(a.cli, pc.fresh(os.path.join(a.out, "cli_rt")),
                                        ["bench", "--realtime", "@light", "@wide", "@deep", "@bus", paths["S"], "--buffers", "32,64,128,256,512,1024",
                                         "--threads", "1,2,4,auto,max", "--rates", "48000", "--seconds", str(a.rt_seconds), "--warmup", "2",
                                         "--json", out], timeout=4 * 3600)
                print(se)
            out = os.path.join(a.out, "realtime_rates.json")
            if os.path.exists(out):
                os.remove(out)
            rc, so, se = pc.run_cli(a.cli, pc.fresh(os.path.join(a.out, "cli_rt")),
                                    ["bench", "--realtime", "@light", "@wide", "@deep", "@bus", "--buffers", "64,256", "--threads", "1,auto",
                                     "--rates", "44100,96000", "--seconds", str(a.rt_seconds), "--warmup", "2", "--json", out], timeout=4 * 3600)
            print(se)
        elif part == "micro":
            for k in range(a.passes):
                out = os.path.join(a.out, "micro_%d.json" % k)
                if os.path.exists(out):
                    os.remove(out)
                pc.run_cli(a.cli, pc.fresh(os.path.join(a.out, "cli_micro")), ["bench", "--micro", "--json", out])
        entry["load_after"] = pc.load_avg()
        entry["finished"] = time.strftime("%Y-%m-%d %H:%M:%S")
        log["parts"][part] = entry
        pc.save_json(os.path.join(a.out, "baseline_log.json"), log)
    return 0


if __name__ == "__main__":
    sys.exit(main())
