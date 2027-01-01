#!/usr/bin/env python3
# Gridline - K-471 P0 (0.8.0), benchmark B2: project open. For each project, N hidden runs each open it
# through the normal open path (dev-input "open") and report: the loader's time from the request to the
# loaded result, the frame that swaps the project in, the longest frame (wall and CPU) from the request
# to two frames after the swap, memory after the open, and the program builds so far.
#
#   open.py <gridline-app> <gridline-cli> <out-folder> --demo <demo.json> [--projects S,M,L,FL] [--runs N]
#     S   the demo song as it ships;  M, L  made by `gridline bench --make-project` into the out folder
#     FL  FL Studio's largest shipped demo, read in place on this Mac only (skipped where it is missing)
import argparse
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # run with -I: the folder is not on the path
import perfcommon as pc  # noqa: E402

FL_DEMO = "/Applications/FL Studio 2026.app/Contents/Resources/FL/Data/Demo projects/Demo songs/Mehdi Ebrahiminejad - Never Out.flp"


def project_paths(cli, out, demo, names):
    paths = {}
    for n in names:
        if n == "S":
            paths[n] = demo
        elif n == "FL":
            if os.path.exists(FL_DEMO):
                paths[n] = FL_DEMO
        else:
            p = os.path.join(out, "bench_%s.gridline" % n)
            if not os.path.exists(p):
                rc, so, se = pc.run_cli(cli, pc.fresh(os.path.join(out, "cli_" + n)), ["bench", "--make-project", n, p,
                                                                                         "--samples", os.path.join(out, "samples_" + n)])
                if rc != 0:
                    raise RuntimeError("make-project %s failed: %s %s" % (n, so, se))
            paths[n] = p
    return paths


def one_open(app, folder, path):
    pc.fresh(folder)
    rep = os.path.join(folder, "report.json")
    script = pc.write_dev_input(os.path.join(folder, "open.txt"), [
        (9, "builds"),
        (10, "frametimes"),
        (11, 'open "%s"' % path),
        (14, "frametimes"),
        (15, "mem open"),
        (16, "builds"),
        (18, "quit discard"),
    ])
    rc, log = pc.run_app(app, folder, ["--frames", "40", "--size", "1440x900", "--startup-report", rep, "--dev-input", script], timeout=900)
    m = re.search(r"perf open (.*): loader ([0-9.]+) ms, swap ([0-9.]+) ms", log)
    ft = re.search(r"frametimes frame 14: longest ([0-9.]+) ms second ([0-9.]+) ms average ([0-9.]+) ms frames ([0-9]+) "
                   r"longest cpu ([-0-9.]+) ms", log)
    mem = re.search(r"mem open: ([0-9.]+) MB \(heap ([0-9.]+), samples ([0-9.]+), undo ([0-9.]+)", log)
    b = re.search(r"builds frame 16: builds ([0-9]+)", log)
    b0 = re.search(r"builds frame 9: builds ([0-9]+)", log)  # K-471 P2: the builds the open itself made
    w = re.search(r"builds frame 16: .* fxwarm ([0-9]+)", log)  # K-471 P7: effects the builds warmed up themselves
    w0 = re.search(r"builds frame 9: .* fxwarm ([0-9]+)", log)
    if not m:
        raise RuntimeError("no open stamp (rc %d):\n%s" % (rc, log[-3000:]))
    return {
        "loader_ms": float(m.group(2)), "swap_ms": float(m.group(3)),
        "open_total_ms": float(m.group(2)) + float(m.group(3)),
        "longest_frame_ms": float(ft.group(1)) if ft else None,
        "second_frame_ms": float(ft.group(2)) if ft else None,
        "load_frames": int(ft.group(4)) if ft else None,
        "longest_frame_cpu_ms": float(ft.group(5)) if ft else None,
        "mem_mb": float(mem.group(1)) if mem else None,
        "heap_mb": float(mem.group(2)) if mem else None,
        "builds": int(b.group(1)) if b else None,
        "builds_open": int(b.group(1)) - int(b0.group(1)) if b and b0 else None,
        "fx_warmups_open": int(w.group(1)) - int(w0.group(1)) if w and w0 else None,
        "rc": rc,
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("app")
    ap.add_argument("cli")
    ap.add_argument("out")
    ap.add_argument("--demo", required=True)
    ap.add_argument("--projects", default="S,M,L,FL" if pc.full_mode() else "S,M")
    ap.add_argument("--runs", type=int, default=5 if pc.full_mode() else 2)
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    paths = project_paths(a.cli, a.out, a.demo, a.projects.split(","))
    res = {"machine": pc.machine(), "runs": a.runs, "projects": {}}
    for name, path in paths.items():
        rows, loads = [], []
        for i in range(a.runs):
            loads.append(pc.load_avg())
            rows.append(one_open(a.app, os.path.join(a.out, "open_%s_%d" % (name, i)), path))
        keys = [k for k in rows[0] if k != "rc"]
        res["projects"][name] = {"path": path if name != "FL" else "FL demo (read in place)", "load_avg": loads,
                                 "summary": {k: pc.spread([r[k] for r in rows]) for k in keys}, "runs": rows}
        s = res["projects"][name]["summary"]
        print("%-3s open total %8.1f ms (range %s%%)  loader %8.1f  swap %7.1f  longest frame %7.1f ms (cpu %7.1f)  mem %6.0f MB" % (
            name, s["open_total_ms"]["median"], s["open_total_ms"].get("range_pct", "-"), s["loader_ms"]["median"], s["swap_ms"]["median"],
            s["longest_frame_ms"].get("median", 0), s["longest_frame_cpu_ms"].get("median", 0), s["mem_mb"].get("median", 0)))
    pc.save_json(os.path.join(a.out, "open.json"), res)
    return 0


if __name__ == "__main__":
    sys.exit(main())
