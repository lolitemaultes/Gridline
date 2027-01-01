#!/usr/bin/env python3
# Gridline - K-475 A7: the screen-reader bridge (rust/a11y_bridge) and its caller (src/host/a11y) are the app's
# alone: no plugin, single (K-484) or other target is built from them.
#  * --report: cmake/GridlineA11y.cmake's list of every target's closure (sources, object libraries, linked
#    libraries, deep): none but gridline-app reaches gl_a11y_bridge, host/a11y or rust/a11y_bridge;
#  * --files: every plugin file the build made (MODULE and SHARED targets) holds no bridge or AccessKit symbol
#    or text (nm, then the bytes: Rust keeps its crate paths in panic messages); at least one is checked;
#  * --app with --bridge 1: the app does hold them (so the scan finds what it looks for); --bridge 0: it holds none.
#  * --self-test: the rules on made-up reports and symbol lists.
#   python3 k475_a7_plugins.py --report <tsv> --files <list> --app <gridline-app> --bridge <0|1>
import argparse
import os
import re
import shutil
import subprocess
import sys

MARK = re.compile(r"gl_a11y_bridge|accesskit|host/a11y/ScreenReader")
REACH = re.compile(r"(^|\s)gl_a11y_bridge(\s|$)|host/a11y/|rust/a11y_bridge")


def report_bad(text):
    bad = []
    for line in text.splitlines():
        if not line.strip() or "\t" not in line:
            continue
        target, closure = line.split("\t", 1)
        if target != "gridline-app" and REACH.search(closure):
            bad.append(target)
    return bad


def file_marks(path):
    """Bridge or AccessKit names in a binary: its symbols (nm, both tables), then its bytes."""
    found = set()
    nm = shutil.which("nm")
    if nm:
        for args in (["-a"], ["-D"]):
            r = subprocess.run([nm, *args, path], capture_output=True, text=True, errors="replace")
            for line in r.stdout.splitlines():
                m = MARK.search(line)
                if m:
                    found.add(line.split()[-1])
    with open(path, "rb") as f:
        data = f.read()
    for word in (b"gl_a11y_bridge", b"accesskit"):
        if word in data:
            found.add("bytes:" + word.decode())
    return found


def self_test():
    fails = 0
    good = "gridline-app\tgridline-app gl_a11y_bridge src/host/a11y/ScreenReader.cpp\ngridline_single_x_clap\tgridline_ui_archive src/app/A11yTree.cpp\n"
    bad = good + "gridline_single_y_vst3\tgridline_core gl_a11y_bridge\nGridline_clap\tsrc/host/a11y/ScreenReader.cpp\n"
    for name, text, want in (("clean report", good, []), ("bridge linked", bad, ["gridline_single_y_vst3", "Gridline_clap"])):
        got = report_bad(text)
        ok = got == want
        fails += not ok
        print(("ok - " if ok else "FAIL: ") + "self-test %s: %s" % (name, got))
    for line, want in (("0000000000001234 T gl_a11y_bridge_create", True), ("U accesskit_unix::Adapter::new", True),
                       ("0000000000001234 T gl::a11ytree::latest()", False), ("T _ZN2gl4a11y8platform6hashIdE", False)):
        ok = bool(MARK.search(line)) == want
        fails += not ok
        print(("ok - " if ok else "FAIL: ") + "self-test symbol %r" % line)
    return 1 if fails else 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--report")
    ap.add_argument("--files")
    ap.add_argument("--app")
    ap.add_argument("--bridge", default="0")
    ap.add_argument("--self-test", action="store_true")
    a = ap.parse_args()
    if a.self_test:
        return self_test()
    failures = []

    def ok(cond, msg):
        print(("ok - " if cond else "FAIL: ") + msg, flush=True)
        if not cond:
            failures.append(msg)

    with open(a.report, encoding="utf-8") as f:
        text = f.read()
    targets = [l.split("\t", 1)[0] for l in text.splitlines() if "\t" in l]
    bad = report_bad(text)
    ok(len(targets) > 100, "the link report lists every target (%d)" % len(targets))
    ok(any(t.startswith("gridline_single_") for t in targets), "the K-484 singles are in it")
    ok(not bad, "no target but the app reaches the bridge or host/a11y %s" % (bad or ""))

    with open(a.files, encoding="utf-8") as f:
        files = [l.strip() for l in f if l.strip()]
    built = [p for p in files if os.path.isfile(p)]
    ok(len(built) > 0, "plugin files to scan: %d built of %d" % (len(built), len(files)))
    singles = 0
    for p in built:
        marks = file_marks(p)
        singles += "/singles/" in p.replace("\\", "/") or os.path.basename(os.path.dirname(p)) in ("CLAP", "VST3")
        ok(not marks, "%s: no bridge or AccessKit code %s" % (os.path.relpath(p), sorted(marks)[:4] if marks else ""))
    print("note - scanned %d plugin files" % len(built))

    if a.app and os.path.isfile(a.app):
        marks = file_marks(a.app)
        if a.bridge in ("1", "ON", "TRUE", "true"):
            ok(any("gl_a11y_bridge_create" in m for m in marks) and "bytes:accesskit" in marks,
               "the app holds the bridge (the scan finds it: %d names)" % len(marks))
        else:
            ok(not marks, "built without the bridge, the app holds none of it %s" % (sorted(marks)[:4] if marks else ""))
    if failures:
        print("FAILED: %d" % len(failures))
        return 1
    print("all passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
