#!/usr/bin/env python3
# Gridline - K-474 T-9 / K-471 P0 (0.8.0): the benchmark tools work (format checks, never timing).
#   1. `gridline bench --realtime @light` (a short paced run, silent): valid JSON, one row per buffer and
#      thread count, every field there, as many callbacks as the seconds ask for.
#   2. `gridline bench --make-project M` writes a project, and `gridline bench <it>` reports the K-471 stages.
#   3. `gridline bench --micro` reports its measures.
#   4. tools/perf/compare.py passes two equal runs and, with --gate, fails a run that got worse.
#   5. K-474 M1: the other reference projects play: @demo, @testsong, and with the CLAP test plugin @sandbox
#      and @sandbox-slow (its blocks slow, so they are late); @sandbox without the plugin says what it needs.
#   perf_bench_smoke.py <gridline-cli> <tools/perf> <out-folder> [<GridlineTest.clap>]
import json
import math
import os
import shutil
import subprocess
import sys

cli, tools, out = sys.argv[1], sys.argv[2], sys.argv[3]
clap = sys.argv[4] if len(sys.argv) > 4 else ""
sys.path.insert(0, tools)
import perfcommon as pc  # noqa: E402

failures = 0
checks = 0


def expect(ok, name):
    global failures, checks
    checks += 1
    print("%s %d - %s" % ("ok" if ok else "not ok", checks, name))
    if not ok:
        failures += 1


if os.path.isdir(out):
    shutil.rmtree(out)
os.makedirs(out)
work = os.path.join(out, "work")

# 1. realtime
rt = os.path.join(out, "rt.json")
rc, so, se = pc.run_cli(cli, pc.fresh(work), ["bench", "--realtime", "@light", "--buffers", "256", "--threads", "1,2", "--seconds", "2",
                                              "--warmup", "0.5", "--json", rt])
expect(rc == 0, "bench --realtime runs (rc %d)" % rc)
data = json.load(open(rt)) if os.path.exists(rt) else {}
rows = data.get("realtime", [])
expect(len(rows) == 2, "one row per buffer and thread count")
fields = ["project", "rate", "buffer", "threads", "period_ms", "callbacks", "misses", "near_misses", "engine_misses", "p50", "p99", "p999",
          "max", "mean", "wake_p50_us", "wake_p99_us", "wake_max_us", "serial_blocks", "parallel_blocks", "worker_wakeups", "blocks_per_callback",
          "workers", "realtime_workers", "driver_realtime", "audio_cpu_ms", "driver_cpu_ms", "process_cpu_ms", "other_cpu_ms", "wall_s", "stable", "hash", "histogram"]
for r in rows:
    missing = [f for f in fields if f not in r]
    expect(not missing, "row %s/%s threads: every field (missing %s)" % (r.get("buffer"), r.get("threads"), missing))
    expect(r.get("callbacks") == math.ceil(2.0 / (256 / 48000.0)), "row %s threads: 2 s of 256-frame buffers is 375 callbacks" % r.get("threads"))
    expect(sum(r.get("histogram", [])) == r.get("callbacks"), "row %s threads: every callback in the histogram" % r.get("threads"))
    expect(r.get("serial_blocks", 0) + r.get("parallel_blocks", 0) > 0, "row %s threads: the engine ran blocks" % r.get("threads"))
expect(data.get("hardware_threads", 0) > 0, "the machine's thread count is reported")

# 1b. K-474 M1: the other reference projects.
more = ["@demo", "@testsong"] + (["@sandbox", "@sandbox-slow"] if clap else [])
rt2 = os.path.join(out, "rt_more.json")
args = ["bench", "--realtime"] + more + ["--buffers", "256", "--threads", "2", "--seconds", "1", "--warmup", "0.2", "--slow-us", "8000", "--json", rt2]
if clap:
    args += ["--plugin", clap]
rc, so, se = pc.run_cli(cli, pc.fresh(work), args)
expect(rc == 0, "bench --realtime %s runs (rc %d)" % (" ".join(more), rc))
rows2 = json.load(open(rt2)).get("realtime", []) if os.path.exists(rt2) else []
expect([r.get("project") for r in rows2] == more, "one row per project (%s)" % [r.get("project") for r in rows2])
for r in rows2:
    expect(r.get("serial_blocks", 0) + r.get("parallel_blocks", 0) > 0 and r.get("callbacks", 0) > 0, "%s: the engine played" % r.get("project"))
slow = [r for r in rows2 if r.get("project") == "@sandbox-slow"]
if slow:
    expect(slow[0].get("misses", 0) > 0 and not slow[0].get("stable", True), "@sandbox-slow: a plugin slower than the buffer makes callbacks late")
rc, so, se = pc.run_cli(cli, pc.fresh(work), ["bench", "--realtime", "@sandbox", "--seconds", "0.2", "--warmup", "0"])
expect(rc != 0 and "--plugin" in se, "@sandbox without the test plugin says it needs --plugin")

# 2. make-project and the K-471 stages
proj = os.path.join(out, "bench_M.gridline")
rc, so, se = pc.run_cli(cli, pc.fresh(work), ["bench", "--make-project", "M", proj])
expect(rc == 0 and os.path.exists(proj), "bench --make-project M writes a project")
made = json.loads(so) if rc == 0 else {}
expect(made.get("channels") == 60 and made.get("notes") == 20000, "the project is M's size")
core = os.path.join(out, "core.json")
rc, so, se = pc.run_cli(cli, pc.fresh(work), ["bench", proj, "--no-render", "--repeat", "1", "--json", core])
expect(rc == 0, "bench <project> runs on it")
c = json.load(open(core)) if os.path.exists(core) else {}
for k in ("song_copy_ms", "edit_song_ms", "edit_channel_ms", "program_build_first_ms", "program_build_again_ms", "undo_100_ms", "redo_100_ms",
          "save_serialize_ms", "undo_100_song_edits_history_bytes", "notes"):
    expect(k in c, "bench reports %s" % k)

# 3. micro
mi = os.path.join(out, "micro.json")
rc, so, se = pc.run_cli(cli, pc.fresh(work), ["bench", "--micro", "--json", mi] + (["--plugin", clap] if clap else []))
m = json.load(open(mi)).get("micro", {}) if os.path.exists(mi) else {}
expect(rc == 0 and "pool_wake_us" in m and "claim_ns" in m and "pdc_run_ns_256" in m, "bench --micro reports wake, claim and delay-line costs")
if clap:
    rt3 = m.get("sandbox_round_trip") or {}
    expect(rt3.get("median_us", 0) > 0 and rt3.get("p99_us", 0) >= rt3.get("median_us", 0), "bench --micro --plugin: the sandbox round trip (%s)" % rt3)
expect(m.get("pool_wake_us", {}).get("n", 0) > 1000, "the pool wake was measured over its runs")

# 4. compare
cmp_py = os.path.join(tools, "compare.py")
same = subprocess.run([sys.executable, "-I", cmp_py, core, core, "--gate"], stdout=subprocess.PIPE)
expect(same.returncode == 0, "compare: a run against itself is not worse")
worse = dict(c)
worse["edit_song_ms"] = c.get("edit_song_ms", 1.0) * 3 + 10
worse["undo_100_song_edits_history_bytes"] = c.get("undo_100_song_edits_history_bytes", 1000) * 2 + 10000
wp = os.path.join(out, "worse.json")
json.dump(worse, open(wp, "w"))
bad = subprocess.run([sys.executable, "-I", cmp_py, core, wp, "--gate"], stdout=subprocess.PIPE)
text = bad.stdout.decode()
expect(bad.returncode == 1 and "edit_song_ms" in text and "WORSE" in text, "compare --gate: a slower edit and more undo bytes fail")
report = subprocess.run([sys.executable, "-I", cmp_py, core, wp], stdout=subprocess.PIPE, env={k: v for k, v in os.environ.items() if k != "GRIDLINE_PERF_GATE"})
expect(report.returncode == 0, "compare without --gate only reports")

print("1..%d" % checks)
if failures:
    print("FAILED: %d/%d" % (failures, checks))
else:
    shutil.rmtree(out, ignore_errors=True)
sys.exit(1 if failures else 0)
