#!/usr/bin/env python3
# Gridline - K-471 P0 (0.8.0): what the speed benchmark scripts share: quiet isolated runs of the app and
# the CLI (scratch config, HOME, caches, dummy audio, no plugin scan, crash sentinel; nothing plays and
# nothing of the user's is read or written), the machine's load, and medians with their spread.
import json
import os
import platform
import shutil
import statistics
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "cpu"))
import cpurun  # noqa: E402  (tools/cpu: the scratch environment of a quiet run)

LAYOUTS = cpurun.LAYOUTS  # (id the app reads, name users see)


def env_for(folder):
    env = cpurun.scratch_env(folder)
    env["GRIDLINE_CRASH_TEST_SENTINEL"] = os.path.join(folder, "sentinel")
    env["GRIDLINE_NO_UI_SOUNDS"] = "1"
    return env


def fresh(folder):
    if os.path.isdir(folder):
        shutil.rmtree(folder)
    os.makedirs(folder, exist_ok=True)
    return folder


def load_avg():
    try:
        return os.getloadavg()[0]
    except OSError:
        return -1.0


def wait_quiet(limit=2.0, max_wait=0, step=15):
    """Waits up to max_wait seconds for the 1-minute load average to drop below `limit`. Returns
    (load, quiet)."""
    t0 = time.time()
    load = load_avg()
    while load >= limit and time.time() - t0 < max_wait:
        time.sleep(step)
        load = load_avg()
    return load, 0 <= load < limit


def run_app(app, folder, args, timeout=600, env_extra=None):
    """One hidden run of gridline-app in `folder` (its own config). Returns (returncode, output)."""
    env = env_for(folder)
    if env_extra:
        env.update(env_extra)
    cmd = [app, "--hidden", "--no-ui-sounds", "--no-update-check"] + list(args)
    p = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)
    log = p.stdout.decode("utf-8", "replace")
    with open(os.path.join(folder, "run.log"), "a") as f:
        f.write("$ " + " ".join(cmd) + "\n" + log + "\n")
    return p.returncode, log


def run_cli(cli, folder, args, timeout=900):
    env = env_for(folder)
    p = subprocess.run([cli] + list(args), env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=timeout)
    return p.returncode, p.stdout.decode("utf-8", "replace"), p.stderr.decode("utf-8", "replace")


def write_dev_input(path, lines):
    with open(path, "w") as f:
        for frame, cmd in lines:
            f.write("%d %s\n" % (frame, cmd))
    return path


def spread(values):
    """Median, min, max, and the noise: (max - min) / median, and the relative standard deviation."""
    v = [float(x) for x in values if x is not None]
    if not v:
        return {"n": 0}
    med = statistics.median(v)
    out = {"n": len(v), "median": round(med, 3), "min": round(min(v), 3), "max": round(max(v), 3)}
    if med > 0:
        out["range_pct"] = round(100.0 * (max(v) - min(v)) / med, 1)
        if len(v) > 1:
            out["rsd_pct"] = round(100.0 * statistics.stdev(v) / statistics.mean(v), 1)
    return out


def machine():
    name = platform.machine()
    brand = ""
    if sys.platform == "darwin":
        try:
            brand = subprocess.run(["sysctl", "-n", "machdep.cpu.brand_string"], stdout=subprocess.PIPE, timeout=10).stdout.decode().strip()
        except Exception:  # noqa: BLE001
            brand = ""
    elif sys.platform.startswith("linux"):
        try:
            with open("/proc/cpuinfo") as f:
                for line in f:
                    if line.startswith("model name"):
                        brand = line.split(":", 1)[1].strip()
                        break
        except OSError:
            pass
    return {"system": sys.platform, "arch": name, "cpu": brand, "threads": os.cpu_count()}


def full_mode():
    return os.environ.get("GRIDLINE_PERF_FULL", "") not in ("", "0")


def gate_mode():
    return os.environ.get("GRIDLINE_PERF_GATE", "") not in ("", "0")


def save_json(path, data):
    with open(path, "w") as f:
        json.dump(data, f, indent=1, sort_keys=True)
