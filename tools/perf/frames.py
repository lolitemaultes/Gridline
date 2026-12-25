#!/usr/bin/env python3
# Gridline - K-471 P0 (0.8.0), benchmark B3: interface frame time on a project, per layout, theme and
# scale. Scenarios:
#   idle   the project open, nothing happening: --profile-frames (UI-thread CPU per frame: median, p95, max)
#   play   the same while the song plays
#   fader  the same with the first mixer fader (K-471 P9: a fader drag builds no program either)
#   knob   a knob dragged 60 px over 60 frames (dev-input atknob/down/up): the longest frame and the
#          average (wall and CPU) of the drag, and the program builds per drag frame (a counting number:
#          the parameter fast path, K-471 P5, is to bring it to 0)
#
#   frames.py <gridline-app> <out-folder> --project NAME=PATH [--project ...] [--layouts studio,tracker]
#             [--themes dark,light] [--scales 1,2] [--scenarios idle,play,knob] [--frames N] [--size 1920x1080]
import argparse
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # run with -I: the folder is not on the path
import perfcommon as pc  # noqa: E402

KNOB = re.compile(r'^  knob [0-9]+ ([a-z]+) item ([0-9a-f]+) win "([^"]*)" id "([^"]*)"', re.M)


def base_args(layout, theme, scale, size):
    a = ["--layout", layout, "--size", size, "--ui-scale", str(scale)]
    if theme == "light":
        a.append("--light")
    return a


def profiled(app, folder, project, args, frames, play):
    pc.fresh(folder)
    out = os.path.join(folder, "profile.json")
    extra = ["--play"] if play else []
    rc, log = pc.run_app(app, folder, [project] + args + extra + ["--profile-frames", out, "--profile-warmup", "30", "--frames", str(frames)],
                         timeout=600)
    if not os.path.exists(out):
        raise RuntimeError("no profile (rc %d):\n%s" % (rc, log[-3000:]))
    with open(out) as f:
        p = json.load(f)
    fr = p.get("windows", {}).get("frame", {})
    return {"cpu_ms_median": fr.get("cpu_ms_median"), "cpu_ms_p95": fr.get("cpu_ms_p95"), "cpu_ms_max": fr.get("cpu_ms_max"),
            "wall_ms_median": fr.get("wall_ms_median"), "allocs_median": fr.get("allocs_median"), "frames": p.get("frames")}


def knob_drag(app, folder, project, args, kind="knob"):
    """A 60-frame drag of the first knob on screen, or (kind "fader") the first mixer fader."""
    pc.fresh(folder)
    probe = pc.write_dev_input(os.path.join(folder, "probe.txt"), [(40, "knobs"), (42, "quit discard")])
    rc, log = pc.run_app(app, folder, [project] + args + ["--dev-input", probe, "--frames", "60"], timeout=600)
    knobs = [m for m in KNOB.finditer(log) if (m.group(1) == "fader") == (kind == "fader")]
    if not knobs:
        return {"error": "no %s on screen" % kind}
    k = knobs[0]
    item = k.group(2)
    lines = [(50, "atknob " + item), (51, "frametimes"), (52, "builds"), (53, "down 0")]
    for i in range(60):
        lines.append((54 + i, "atknob %s 0 %d" % (item, -(i + 1))))
    lines += [(114, "up 0"), (115, "frametimes"), (116, "builds"), (118, "quit discard")]
    script = pc.write_dev_input(os.path.join(folder, "drag.txt"), lines)
    rc, log = pc.run_app(app, folder, [project] + args + ["--dev-input", script, "--frames", "130"], timeout=600)
    ft = re.search(r"frametimes frame 115: longest ([0-9.]+) ms second ([0-9.]+) ms average ([0-9.]+) ms frames ([0-9]+) "
                   r"longest cpu ([-0-9.]+) ms second cpu ([-0-9.]+) ms", log)
    b0 = re.search(r"builds frame 52: builds ([0-9]+) patches ([0-9]+)", log)
    b1 = re.search(r"builds frame 116: builds ([0-9]+) patches ([0-9]+)", log)
    if not (ft and b0 and b1):
        return {"error": "drag did not report (rc %d)" % rc}
    return {"knob": "%s / %s" % (k.group(3), k.group(4)), "longest_ms": float(ft.group(1)), "second_ms": float(ft.group(2)),
            "average_ms": float(ft.group(3)), "frames": int(ft.group(4)), "longest_cpu_ms": float(ft.group(5)),
            "second_cpu_ms": float(ft.group(6)), "builds": int(b1.group(1)) - int(b0.group(1)),
            "builds_per_drag_frame": (int(b1.group(1)) - int(b0.group(1))) / 60.0}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("app")
    ap.add_argument("out")
    ap.add_argument("--project", action="append", required=True, help="NAME=PATH")
    full = pc.full_mode()
    ap.add_argument("--layouts", default="studio,tracker" if full else "studio")
    ap.add_argument("--themes", default="dark,light" if full else "dark")
    ap.add_argument("--scales", default="1,2" if full else "1")
    ap.add_argument("--scenarios", default="idle,play,knob")
    ap.add_argument("--frames", type=int, default=120)
    ap.add_argument("--size", default="1920x1080")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    res = {"machine": pc.machine(), "size": a.size, "rows": []}
    for spec in a.project:
        name, path = spec.split("=", 1)
        for layout in a.layouts.split(","):
            for theme in a.themes.split(","):
                for scale in a.scales.split(","):
                    args = base_args(layout, theme, scale, a.size)
                    tag = "%s_%s_%s_%sx" % (name, layout, theme, scale)
                    for sc in a.scenarios.split(","):
                        load = pc.load_avg()
                        folder = os.path.join(a.out, tag + "_" + sc)
                        if sc in ("idle", "play"):
                            r = profiled(a.app, folder, path, args, a.frames, sc == "play")
                        else:
                            r = knob_drag(a.app, folder, path, args, "fader" if sc == "fader" else "knob")
                        row = {"project": name, "layout": layout, "theme": theme, "scale": scale, "scenario": sc, "load_avg": load}
                        row.update(r)
                        res["rows"].append(row)
                        if "error" in r:
                            print("%-28s %-5s %s" % (tag, sc, r["error"]))
                        elif sc in ("knob", "fader"):
                            print("%-28s %-5s longest %6.1f ms  average %5.1f ms  cpu longest %6.1f ms  builds/frame %.2f" % (
                                tag, sc, r["longest_ms"], r["average_ms"], r["longest_cpu_ms"], r["builds_per_drag_frame"]))
                        else:
                            print("%-28s %-5s cpu median %6.2f ms  p95 %6.2f  max %6.2f  (load %.1f)" % (
                                tag, sc, r["cpu_ms_median"] or 0, r["cpu_ms_p95"] or 0, r["cpu_ms_max"] or 0, load))
    pc.save_json(os.path.join(a.out, "frames.json"), res)
    return 0


if __name__ == "__main__":
    sys.exit(main())
