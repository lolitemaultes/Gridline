#!/usr/bin/env python3
"""K-852: -DGRIDLINE_BUILD_TESTS=OFF (or CMake's -DBUILD_TESTING=OFF) leaves no test behind and changes nothing else.

  python3 -I tests/k852_no_tests.py <source> <this build> <work> <ninja>

Configures the source once more per switch, with this build's own settings, builds nothing, and compares with this build
(made with tests): no target has a source from tests/ or a test's name, ctest finds nothing, the install rules are the
same text, and every command that makes an installed target is the same. The same commands on the same sources give the
same files. Exit 77: this build is not Ninja's."""
import json
import os
import re
import shutil
import subprocess
import sys

PRODUCT = ("gridline", "gridline-app", "gridline_clap", "gridline_vst3")
fails = []


def check(ok, what):
    print("%s - %s" % ("ok" if ok else "not ok", what))
    if not ok:
        fails.append(what)


def run(args, **kw):
    return subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, **kw)


def settings(build):
    """This build's own choices, as -D arguments (found paths too, so both find the same)."""
    out = []
    with open(os.path.join(build, "CMakeCache.txt"), encoding="utf-8") as f:
        for line in f:
            m = re.match(r"([A-Za-z_][\w.+-]*):(\w+)=(.*)$", line.rstrip("\n"))
            if not m or m.group(2) in ("INTERNAL", "STATIC") or m.group(1) in ("GRIDLINE_BUILD_TESTS", "BUILD_TESTING"):
                continue
            if m.group(2) == "UNINITIALIZED" and not m.group(3):
                continue
            if m.group(1) == "FETCHCONTENT_BASE_DIR":  # (this build's own folder: the other one makes SDL2 in its own)
                continue
            out.append("-D%s:%s=%s" % m.groups())
    sdl = os.path.join(build, "_deps", "sdl2-src")
    if os.path.isdir(sdl):  # (nothing is downloaded again)
        out.append("-DFETCHCONTENT_SOURCE_DIR_SDL2=" + sdl)
    return out


def place(graph, node, source):
    """Where CMake was told so: "CMakeLists.txt:4293"."""
    if node is None:
        return "?"
    n = graph["nodes"][node]
    path = graph["files"][n["file"]]
    return "%s:%s" % (os.path.relpath(path, source) if os.path.isabs(path) else path, n.get("line", "?"))


def told(found):
    if not found:
        return ""
    return ". Put these inside an if(GL_TESTS) ... endif() block, so that packages are built without them: " + ", ".join(
        sorted(found)[:20]) + (" and %d more" % (len(found) - 20) if len(found) > 20 else "")


def plain(text, build, sdl):
    """The text with the build's folder as @BUILD@, in whichever slashes it is written (CMake's own files have / on Windows
    too, the compiler's commands \\). SDL2's sources lie in the first build and serve both (settings())."""
    return text.replace("\\", "/").replace(sdl.replace("\\", "/"), "@SDL2@").replace(build.replace("\\", "/"), "@BUILD@")


def commands(ninja, build, sdl, target):
    r = run([ninja, "-C", build, "-t", "commands", target])
    lines = [l for l in r.stdout.splitlines() if not l.startswith("ninja: Entering")]
    return r.returncode, sorted(plain(l, build, sdl) for l in lines)


def differs(a, b):
    """Where two lists of lines first part, with a little of both."""
    for x, y in zip(a + [""] * len(b), b + [""] * len(a)):
        if x != y:
            i = len(os.path.commonprefix([x, y]))
            return ": ...%s | here: %s | without tests: %s" % (x[max(0, i - 80):i], x[i:i + 200], y[i:i + 200])
    return ""


def main(source, build, work, ninja):
    source, build, work = (os.path.realpath(p) for p in (source, build, work))
    if not os.path.isfile(os.path.join(build, "build.ninja")):
        print("not a Ninja build: nothing to compare")
        return 77
    args = settings(build)
    sdl = os.path.join(build, "_deps", "sdl2-src")
    for switch in ("GRIDLINE_BUILD_TESTS", "BUILD_TESTING"):
        off = os.path.join(work, switch)
        shutil.rmtree(off, ignore_errors=True)
        os.makedirs(os.path.join(off, ".cmake", "api", "v1", "query"))
        open(os.path.join(off, ".cmake", "api", "v1", "query", "codemodel-v2"), "w").close()
        r = run(["cmake", "-S", source, "-B", off, "-G", "Ninja"] + args + ["-D%s=OFF" % switch])
        check(r.returncode == 0, "%s=OFF configures%s" % (switch, "" if r.returncode == 0 else ": " + r.stdout[-3000:]))
        if r.returncode != 0:
            continue
        reply = os.path.join(off, ".cmake", "api", "v1", "reply")
        tests, targets = [], 0
        for n in os.listdir(reply):
            if not n.startswith("target-"):
                continue
            with open(os.path.join(reply, n), encoding="utf-8") as f:
                t = json.load(f)
            targets += 1
            if re.match(r"gridline_(tests?_|tests?$)|.*(testplug|strictplug|heavyplug|netprobe|testui)", t["name"]) or \
                    any(s["path"].startswith(("tests/", "tools/ci/")) for s in t.get("sources", [])):
                tests.append("%s (%s)" % (t["name"], place(t.get("backtraceGraph", {}), t.get("backtrace"), source)))
        check(targets > 10 and not tests, "%s=OFF: none of %d targets is a test's%s" % (switch, targets, told(tests)))
        r = subprocess.run(["ctest", "--test-dir", off, "--show-only=json-v1"], stdout=subprocess.PIPE, text=True)
        info = json.loads(r.stdout)
        tests = ["%s (%s)" % (t["name"], place(info["backtraceGraph"], t.get("backtrace"), source)) for t in info["tests"]]
        check(not tests, "%s=OFF: no test is registered%s" % (switch, told(tests)))
        rules = []
        for b in (build, off):
            with open(os.path.join(b, "cmake_install.cmake"), encoding="utf-8") as f:
                rules.append(plain(f.read(), b, sdl).splitlines())
        check(rules[0] == rules[1], "%s=OFF: the install rules are the same%s" % (switch, differs(*rules)))
        for t in PRODUCT:
            (rc1, on), (rc2, no) = commands(ninja, build, sdl, t), commands(ninja, off, sdl, t)
            check(rc1 == rc2 == 0 and len(no) > 100 and on == no, "%s=OFF: %s is made by the same %d commands%s" % (
                switch, t, len(no), differs(on, no)))
        shutil.rmtree(off, ignore_errors=True)
    print("K-852: %s" % ("ok" if not fails else "%d failed" % len(fails)))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main(*sys.argv[1:5]))
