#!/usr/bin/env python3
"""K-731: the single plugins' assets are embedded on Windows too.

A build command's list went over as "a\\;b\\;c". A POSIX shell takes the backslashes away; Windows' cmd.exe does not,
so the script got one file name with semicolons in it and no Windows release could build the single plugins.
Here the script gets its arguments as each system hands them over, without a shell.

usage: k731_embed_lists.py <source dir> <cmake>
"""
import os
import re
import subprocess
import sys
import tempfile

root, cmake = os.path.abspath(sys.argv[1]), sys.argv[2]
failed = 0


def expect(ok, what):
    global failed
    print(("ok - " if ok else "FAIL - ") + what)
    failed += not ok


rules = open(os.path.join(root, "cmake", "GridlineSingles.cmake"), encoding="utf-8").read()
m = re.search(r'string\(REPLACE ";" "([^"]*)" files ', rules)
expect(m is not None, "the list for the embedding command is joined by hand")
sep = m.group(1).replace("\\\\", "\\") if m else ","
expect(not re.search(r"[\\;|&<>^%\"' ]", sep), "its separator is no character of cmd.exe or of a shell: " + repr(sep))

names = ["i18n/de.po", "i18n/fr.po", "i18n/gridline.pot"]
with tempfile.TemporaryDirectory() as d:
    out = os.path.join(d, "assets.cpp")
    p = subprocess.run([cmake, "-DROOT=" + root + "/assets", "-DFILES=" + sep.join(names), "-DOUT=" + out,
                        "-DWORK=" + os.path.join(d, "work"), "-P", os.path.join(root, "cmake", "EmbedPluginAssets.cmake")],
                       capture_output=True, text=True)
    expect(p.returncode == 0, "the script reads the list as Windows hands it over" + ("" if p.returncode == 0 else ": " + p.stderr.strip()[:200]))
    text = open(out, encoding="utf-8").read() if os.path.exists(out) else ""
    for n in names:
        expect('{"' + n + '", ' in text, "embedded: " + n)

commas = [os.path.join(b, f) for part in ("fonts", "i18n", "scripts/audio") for b, _, fs in os.walk(os.path.join(root, "assets", part)) for f in fs if "," in f]
expect(not commas, "no asset has the separator in its name" + (": " + ", ".join(commas) if commas else ""))

for base, _, files in os.walk(os.path.join(root, "cmake")):
    for f in files:
        bad = [i + 1 for i, line in enumerate(open(os.path.join(base, f), encoding="utf-8")) if re.search(r'REPLACE ";" "\\\\+;"', line)]
        expect(not bad, "no list with backslashes for a shell: " + f + (" line " + str(bad) if bad else ""))

print("%d failed" % failed)
sys.exit(1 if failed else 0)
