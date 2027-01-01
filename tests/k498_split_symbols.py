#!/usr/bin/env python3
# Gridline - K-498 (GitHub #95): tools/release/split-symbols.sh, on a build folder laid out as a release
# build's (gridline-app, the CLI, plugins/<name>.clap and plugins/<name>.vst3/Contents/<arch>-linux/<name>.so,
# with line tables, and every plugin's own file in plugins/singles/<CLAP|VST3>/<suite>/ without), moves the debug info of every shipped binary into the symbols folder:
#   - each shipped binary has no .debug_* section left and a .gnu_debuglink naming its <file>.debug;
#   - each <file>.debug holds the line tables, and addr2line on it resolves a function to its file:line
#     (what tools/crash_symbolize.py does for a crash code's frame);
#   - a test plugin elsewhere in the build folder is left alone;
#   - a second run on the same build changes nothing, also where readelf writes the end of its list late (K-883);
#   - a missing program fails the step.
# And the release workflow uses it: its Linux build runs split-symbols.sh on the build folder before any
# package is made, and zips every <file>.debug into the symbols zip.
#   python3 k498_split_symbols.py <source dir> <out dir>
import os
import re
import shutil
import subprocess
import sys

SRC, OUT = sys.argv[1], sys.argv[2]
failures = []
passed = 0


def ok(cond, msg):
    global passed
    if cond:
        passed += 1
        print("ok " + msg)
    else:
        failures.append(msg)
        print("FAIL: " + msg)


shutil.rmtree(OUT, ignore_errors=True)
b = os.path.join(OUT, "build")
os.makedirs(os.path.join(b, "plugins"))
c = os.path.join(OUT, "probe.c")
with open(c, "w") as f:
    f.write("int gl_probe_function(int x) {\n  return x * 3 + 1;\n}\nint main(void) { return gl_probe_function(2) == 7 ? 0 : 1; }\n")
lib = os.path.join(OUT, "probe_lib.c")
with open(lib, "w") as f:
    f.write("int gl_probe_function(int x) {\n  return x * 3 + 1;\n}\n")
cc = os.environ.get("CC", "cc")
progs = [os.path.join(b, "gridline-app"), os.path.join(b, "gridline")]
for p in progs:
    subprocess.run([cc, "-O1", "-g1", "-o", p, c], check=True)
plugins = []
own = []  # the plugins that are files of their own (linked without line tables, as the build does)
for name in ("Gridline", "Gridline Suite", "Gridline Suite Mini"):
    clap = os.path.join(b, "plugins", name + ".clap")
    so_dir = os.path.join(b, "plugins", name + ".vst3", "Contents", "x86_64-linux")
    os.makedirs(so_dir)
    so = os.path.join(so_dir, name + ".so")
    for t in (clap, so):
        subprocess.run([cc, "-O1", "-g1", "-shared", "-fPIC", "-o", t, lib], check=True)
        plugins.append(t)
# K-484: every plugin's own file, as the build puts it (plugins/singles/<format>/<suite>/...).
for suite, name in (("Gridline Suite", "Plasma"), ("Gridline Suite Mini", "Trim")):
    clap = os.path.join(b, "plugins", "singles", "CLAP", suite, name + ".clap")
    so_dir = os.path.join(b, "plugins", "singles", "VST3", suite, name + ".vst3", "Contents", "x86_64-linux")
    os.makedirs(os.path.dirname(clap), exist_ok=True)
    os.makedirs(so_dir)
    for t in (clap, os.path.join(so_dir, name + ".so")):
        subprocess.run([cc, "-O1", "-g1", "-shared", "-fPIC", "-Wl,-S", "-o", t, lib], check=True)
        own.append(t)
other = os.path.join(b, "test-vst3", "GridlineTest.vst3", "Contents", "x86_64-linux")
os.makedirs(other)
other_so = os.path.join(other, "GridlineTest.so")
subprocess.run([cc, "-O1", "-g1", "-shared", "-fPIC", "-o", other_so, lib], check=True)


def sections(path):
    out = subprocess.run(["readelf", "-S", "-W", path], capture_output=True, text=True, errors="replace").stdout
    return set(re.findall(r"\]\s+(\.\S+)", out))


ok(all(".debug_line" in sections(p) for p in progs + plugins), "before: every binary carries line tables")
sym = os.path.join(OUT, "symbols")
shipped = [open(p, "rb").read() for p in own]
script = os.path.join(SRC, "tools", "release", "split-symbols.sh")
r = subprocess.run(["bash", script, b, sym], capture_output=True, text=True, errors="replace")
print(r.stdout + r.stderr)
ok(r.returncode == 0, "the script runs (%d)" % r.returncode)
# K-798: every plugin's own file would bring as much debug info as the whole suite in one file (21 GB together).
# They have none, keep their function names, and the script leaves them alone.
ok(sorted(os.listdir(sym)) == sorted(os.path.basename(p) + ".debug" for p in progs + plugins),
   "the symbols are those of the programs and the plugins of plugins/ (%s)" % ", ".join(sorted(os.listdir(sym))))
ok(shipped == [open(p, "rb").read() for p in own], "the plugins' own files stay as they were linked")
for p in own:
    m = os.path.basename(p)
    nm = subprocess.run(["nm", p], capture_output=True, text=True, errors="replace").stdout
    mm = re.search(r"^([0-9a-f]+) T gl_probe_function$", nm, re.M)
    line = subprocess.run(["addr2line", "-f", "-e", p, mm.group(1)], capture_output=True, text=True, errors="replace").stdout if mm else ""
    ok("gl_probe_function" in line, "%s: a frame in the shipped file resolves to its function (%s)" % (m, line.strip().replace("\n", " ")))
for p in progs + plugins:
    m = os.path.basename(p)
    s = sections(p)
    ok(not any(x.startswith(".debug_") for x in s) and ".gnu_debuglink" in s, "%s: no debug info left, linked to its .debug" % m)
    dbg = os.path.join(sym, m + ".debug")
    ok(os.path.isfile(dbg) and ".debug_line" in sections(dbg), "%s: %s.debug holds the line tables" % (m, m))
    link = subprocess.run(["readelf", "--string-dump=.gnu_debuglink", p], capture_output=True, text=True, errors="replace").stdout
    ok((m + ".debug") in link, "%s: the link names %s.debug" % (m, m))
    nm = subprocess.run(["nm", dbg], capture_output=True, text=True, errors="replace").stdout
    mm = re.search(r"^([0-9a-f]+) T gl_probe_function$", nm, re.M)
    line = subprocess.run(["addr2line", "-f", "-e", dbg, mm.group(1)], capture_output=True, text=True, errors="replace").stdout if mm else ""
    ok("gl_probe_function" in line and re.search(r"probe(_lib)?\.c:[0-9]+", line) is not None, "%s: a frame resolves to its function and line (%s)" % (m, line.strip().replace("\n", " ")))
sizes = {m: os.path.getsize(os.path.join(sym, m)) for m in os.listdir(sym)}
# K-883: a readelf that writes the lines after the one looked for a moment later, as on a busy computer. Every later run
# of the script goes through it: it read `readelf | grep -q` under pipefail, and took a found section for a missing one.
late = os.path.join(OUT, "late")
os.makedirs(late)
with open(os.path.join(late, "readelf"), "w") as f:
    f.write("""#!/bin/bash
o="$('%s' "$@")" || exit
n="$(grep -n -m1 'gnu_debuglink\\| \\.debug_' <<< "$o" | cut -d: -f1)"
head -n "${n:-1}" <<< "$o"; sleep 0.05
tail -n "+$((${n:-1} + 1))" <<< "$o" || exit 141
""" % shutil.which("readelf"))
os.chmod(os.path.join(late, "readelf"), 0o755)
env = dict(os.environ, PATH=late + os.pathsep + os.environ["PATH"])
r1 = subprocess.run(["bash", script, b, sym], capture_output=True, text=True, errors="replace", env=env)
print(r1.stdout + r1.stderr)
ok(r1.returncode == 0 and "already split" in r1.stdout and sizes == {m: os.path.getsize(os.path.join(sym, m)) for m in os.listdir(sym)},
   "a second run leaves the split binaries and their .debug files as they are")
ok(".debug_line" in sections(other_so) and not os.path.exists(os.path.join(sym, "GridlineTest.so.debug")), "a test plugin elsewhere is left alone")
# A plugin's own file that still carries its line tables (230 MB instead of 20) stops the step.
subprocess.run([cc, "-O1", "-g1", "-shared", "-fPIC", "-o", own[0], lib], check=True)
r3 = subprocess.run(["bash", script, b, sym], capture_output=True, text=True, errors="replace", env=env)
ok(r3.returncode != 0 and "Plasma.clap" in r3.stderr, "a plugin's own file with line tables is refused by name: " + r3.stderr.strip())
singles = open(os.path.join(SRC, "cmake", "GridlineSingles.cmake"), encoding="utf-8").read()
ok(re.search(r"if\(GRIDLINE_RELEASE_SYMBOLS\).*?target_link_options\(\$\{t\} PRIVATE \"LINKER:-S\"\)", singles[singles.index("-Bsymbolic"):], re.S) is not None and
   "split-symbols" not in singles, "a release build links the plugins' own files without line tables")

os.remove(progs[1])
r2 = subprocess.run(["bash", script, b, os.path.join(OUT, "symbols2")], capture_output=True, text=True, errors="replace")
ok(r2.returncode != 0 and "missing" in r2.stderr, "a missing program fails the step")

# The release workflow uses it for the Linux packages, before anything is packed.
wf = open(os.path.join(SRC, ".github", "workflows", "release.yml"), encoding="utf-8").read()
linux = wf[wf.index("\n  linux:"):wf.index("\n  linux-plugins:")]
build = linux[linux.index("- name: Build"):linux.index("- name: Packages")]
ok("tools/release/split-symbols.sh build symbols\n" in build, "release.yml: the Linux build splits every binary's symbols")
ok("--target gridline_singles" in build and build.index("--target gridline_singles") < build.index("split-symbols.sh"),
   "release.yml: the plugins' own files are built before their symbols are split")
# Under `set -e` a negated pipeline never ends the step, nor does the first half of `test ... && test ...`:
# a release check written that way passes whatever it finds.
silent = [l.strip() for l in wf.splitlines() if re.match(r"\s*! ", l) or re.match(r"\s*test .* && test ", l)]
ok(not silent, "release.yml: every check can fail its step" + "".join("\n    cannot fail: " + l[:110] for l in silent))
# (K-889) actions/download-artifact stopped inside the 10 GB of BSD plugin files and still ended green: the files
# that go out are fetched with gh, which checks every file of an artifact and fails when one is not whole.
release = wf[wf.index("\n  release:\n"):]
collect = release[:release.index("- name: Collect and checksum")]
ok("uses: actions/download-artifact" not in collect and "gh run download" in collect, "release.yml: a download that stops early fails the release job")
ok("actions: read" in collect and "contents: write" in collect, "release.yml: the release job may read the run's files and write the release")
ok("--only-keep-debug build/gridline-app" not in build, "release.yml: not only gridline-app any more")
ok(re.search(r"zipfile -c \"Gridline-\$VER-symbols-linux-\$\{\{ matrix.arch \}\}.zip\" \*\.debug", build) is not None, "release.yml: the symbols zip holds every .debug")

print("%d passed, %d failed" % (passed, len(failures)))
sys.exit(1 if failures else 0)
