#!/usr/bin/env python3
"""K-792: do the plugin downloads install as the release tool writes them?

Makes stand-in plugin files in the build's own folder layout for every system a release has, lets
tools/release/suite-release.py pack them and downloads.py list them (as the release job does), and gives the
folder to `gridline suite check-release`: the installer the app uses takes the largest and the smallest
plugin of each suite in each format, for every system. One plugin is larger than one download request (8 MB).
A damaged list and a system without its zips must be refused. No network.

  k792_release_downloads.py <gridline> <source folder>
"""
import hashlib
import importlib.util
import json
import os
import random
import subprocess
import sys
import tempfile

CLI, SRC = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
TOOLS = os.path.join(SRC, "tools", "release")
VER = "0.8.0"
ARCH = {"x64": "x86_64-win", "arm64": "arm64-win", "x86_64": "x86_64-linux", "aarch64": "aarch64-linux",
        # The BSDs use the Linux folder name (CMakeLists.txt GRIDLINE_VST3_ARCH, vst3::bundleArchFolder).
        "freebsd-x86_64": "x86_64-linux", "openbsd-x86_64": "x86_64-linux", "netbsd-x86_64": "x86_64-linux", "": ""}


def load(name):
    spec = importlib.util.spec_from_file_location(name.replace("-", "_"), os.path.join(TOOLS, name + ".py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def run(*args):
    return subprocess.run(args, capture_output=True, text=True, encoding="utf-8")


pp, sr = load("package-plugins"), load("suite-release")
fails = []


def expect(ok, what):
    print("%s - %s" % ("ok" if ok else "not ok", what))
    if not ok:
        fails.append(what)


with tempfile.TemporaryDirectory() as tmp:
    big = random.Random(792).randbytes(9_000_000)
    cats = {sid: json.loads(run(CLI, "suite-info", sid, "--json").stdout) for sid in sr.SUITES}
    files = os.path.join(tmp, "files")
    for family, labels in sr.RELEASE_LABELS.items():
        inputs = []
        for label in labels:
            built = os.path.join(tmp, "built", family + label)
            for sid, sname in sr.SUITES.items():
                for m in cats[sid]:
                    for fmt in ("vst3", "clap", "component") if family == "macos" else ("vst3", "clap"):
                        p = pp.fake_single(os.path.join(built, "plugins", "singles"), sname, fmt, m, family, ARCH[label])
                        if m["type"] == "gl.plasma" and label == labels[0]:
                            exe = p if os.path.isfile(p) else max((os.path.join(d, f) for d, _, fs in os.walk(p) for f in fs),
                                                                  key=lambda f: "MacOS" in f or f.endswith(".so"))
                            with open(exe, "ab") as fh:
                                fh.write(big)
            staged = os.path.join(tmp, "in", family + label)
            sr.stage(built, staged)
            for sid, cat in cats.items():
                with open(os.path.join(staged, "catalogue-%s.json" % sid), "w", encoding="utf-8") as fh:
                    json.dump(cat, fh)
            inputs.append((label, staged))
        sr.build(family, VER, inputs, files, os.path.join(SRC, "LICENSE"), only=["zips"])

    def lists():
        out = os.path.join(files, "Gridline-%s-downloads.json" % VER)
        r = run(sys.executable, "-I", os.path.join(TOOLS, "downloads.py"), "list", files, "--version", VER, "--out", out)
        sums = os.path.join(files, "Gridline-%s-SHA256SUMS" % VER)
        with open(sums, "w", encoding="utf-8", newline="\n") as fh:
            for n in sorted(os.listdir(files)):
                if n != os.path.basename(sums):
                    with open(os.path.join(files, n), "rb") as src:
                        fh.write("%s  %s\n" % (hashlib.sha256(src.read()).hexdigest(), n))
        return r.returncode == 0, out

    ok, listed = lists()
    expect(ok, "the release's list is made")
    r = run(CLI, "suite", "check-release", files)
    print(r.stdout, r.stderr)
    expect(r.returncode == 0, "the largest and smallest plugin of each suite and format install on every system")
    systems = sum(len(v) for v in sr.RELEASE_LABELS.values())
    expect(r.stdout.count("ok  ") == systems, "%d systems were tried" % systems)
    with open(listed, "a", encoding="utf-8") as fh:
        fh.write(" ")
    r = run(CLI, "suite", "check-release", files)
    expect(r.returncode != 0 and "does not match" in r.stdout, "a list that is not the one in SHA256SUMS is refused")
    # A system whose zips did not arrive: red, not one system fewer.
    for n in os.listdir(files):
        if "-windows-arm64-" in n:
            os.remove(os.path.join(files, n))
    ok, _ = lists()
    r = run(CLI, "suite", "check-release", files)
    expect(ok and r.returncode != 0 and "FAIL windows-arm64: no vst3 download of Gridline Suite" in r.stdout and
           r.stdout.count("ok  ") == systems - 1, "a release without one system's zips is refused and names it")

print("%d problems" % len(fails) if fails else "all good")
sys.exit(1 if fails else 0)
