#!/usr/bin/env python3
"""Gridline - K-542 (user 2026-12-17): no new LED-dot switch.

An on/off setting is an [Off | On] pair (dusk::onOff / dusk::onOffDraw, Plasma's onOffPair), never a button
with a glowing dot. This lint counts, per source file under src/app and src/packs, the lines that draw a dot
with an LED or lamp colour (AddCircleFilled ... led / lamp) or call an LED helper (led(, lamp(, ledToggle(,
ledButton(, ledParam(, ledDot(). Status lights (meters, activity, presence) are counted too, so the counts in
tests/k542_led_baseline.tsv are the most each file may have. Shrink-only:
  - a file above its count (or a new file with any) fails: use the On/Off pair for a switch;
  - a file below its count fails too, until the baseline is lowered (--write rewrites it), so it never grows back.
  python3 k542_led_lint.py <gridline dir> <baseline.tsv> [--write] | --self-test
"""
import os
import re
import sys
import tempfile

PAT = re.compile(r"AddCircleFilled[^;\n]*(?:\b[lL]ed|[a-z]Led|[lL]amp)|(?<![\w.:>])(?:led|lamp|ledToggle|ledButton|ledParam|ledDot)\s*\(")
EXTS = (".cpp", ".h", ".inc", ".mm")
# User 12-18: GSF's shared state light (gsf::lamp) is allowed. Only its DEFINITION is exempt: lines carrying this marker
# in these two files. Every use of it (a lamp( call) is still counted, and the marker anywhere else exempts nothing.
LAMP_MARK = "k542-led-exempt: gsf::lamp definition"
LAMP_FILES = ("src/app/GsfControls.cpp", "src/app/GsfControls.h")


def count(root):
    out = {}
    for sub in ("src/app", "src/packs"):
        base = os.path.join(root, sub)
        for d, _, files in os.walk(base):
            for f in files:
                if not f.endswith(EXTS) or "_dsp" in f:  # DSP code draws nothing
                    continue
                p = os.path.join(d, f)
                rel = os.path.relpath(p, root).replace(os.sep, "/")
                n = 0
                with open(p, encoding="utf-8", errors="replace") as fh:
                    for line in fh:
                        s = line.strip()
                        if s.startswith("//"):
                            continue
                        if rel in LAMP_FILES and LAMP_MARK in line:
                            continue
                        if PAT.search(line):
                            n += 1
                if n:
                    out[rel] = n
    return out


def read_baseline(path):
    b = {}
    if os.path.exists(path):
        with open(path, encoding="utf-8") as fh:
            for line in fh:
                if not line.strip() or line.startswith("#"):
                    continue
                f, n = line.rstrip("\n").split("\t")[:2]
                b[f] = int(n)
    return b


def write_baseline(path, counts):
    with open(path, "w", encoding="utf-8") as fh:
        fh.write("# K-542: LED-dot lines per file (tests/k542_led_lint.py). Shrink-only: lower a count when a dot goes;\n")
        fh.write("# never raise one: an on/off switch is dusk::onOff (an [Off | On] pair), not a dot.\n")
        for f in sorted(counts):
            fh.write(f"{f}\t{counts[f]}\n")


def check(root, baseline):
    counts, base = count(root), read_baseline(baseline)
    errors = []
    for f, n in sorted(counts.items()):
        b = base.get(f, 0)
        if n > b:
            errors.append(f"{f}: {n} LED-dot lines, the baseline allows {b} - an on/off switch is an [Off | On] pair (dusk::onOff), not a dot")
    for f, b in sorted(base.items()):
        n = counts.get(f, 0)
        if n < b:
            errors.append(f"{f}: {n} LED-dot lines, below the baseline's {b} - lower it (k542_led_lint.py --write)")
    return counts, errors


def self_test():
    with tempfile.TemporaryDirectory() as t:
        os.makedirs(os.path.join(t, "src/app"))
        os.makedirs(os.path.join(t, "src/packs/x"))
        with open(os.path.join(t, "src/app/a.cpp"), "w") as fh:
            fh.write("dl->AddCircleFilled(c, r, ledCol);\n// dl->AddCircleFilled(c, r, ledCol);\n")
        bl = os.path.join(t, "b.tsv")
        write_baseline(bl, count(t))
        ok = not check(t, bl)[1]
        with open(os.path.join(t, "src/packs/x/new_ui.cpp"), "w") as fh:
            fh.write("ledToggle(a, t, 3);\n")
        grew = check(t, bl)[1]
        os.remove(os.path.join(t, "src/packs/x/new_ui.cpp"))
        with open(os.path.join(t, "src/app/a.cpp"), "w") as fh:
            fh.write("onOff(a, t, cv, 3, x, y, w, h, \"Delay\");\n")
        shrank = check(t, bl)[1]
        # the gsf::lamp definition marker: honoured in GsfControls only, and a lamp( call is still counted
        with open(os.path.join(t, "src/app/a.cpp"), "w") as fh:
            fh.write("dl->AddCircleFilled(c, r, ledCol);\n// dl->AddCircleFilled(c, r, ledCol);\n")
        with open(os.path.join(t, "src/app/GsfControls.cpp"), "w") as fh:
            fh.write(f"void lamp(const char* id) {{  // {LAMP_MARK}\n  dl->AddCircleFilled(c, r, P.led);  // {LAMP_MARK}\n  lamp(\"muted\");\n")
        with open(os.path.join(t, "src/packs/x/copy_ui.cpp"), "w") as fh:
            fh.write(f"  dl->AddCircleFilled(c, r, P.led);  // {LAMP_MARK}\n")
        c = count(t)
        lamp_ok = c.get("src/app/GsfControls.cpp") == 1 and c.get("src/packs/x/copy_ui.cpp") == 1
    good = ok and len(grew) == 1 and "new_ui.cpp" in grew[0] and len(shrank) == 1 and "lower it" in shrank[0] and lamp_ok
    print("k542 led lint self-test:", "ok" if good else f"FAILED (clean {ok}, grew {grew}, shrank {shrank}, lamp marker {lamp_ok})")
    return 0 if good else 1


def main(argv):
    if "--self-test" in argv:
        return self_test()
    root, baseline = argv[1], argv[2]
    if "--write" in argv:
        write_baseline(baseline, count(root))
        print(f"wrote {baseline}")
        return 0
    counts, errors = check(root, baseline)
    print(f"k542 led lint: {sum(counts.values())} LED-dot lines in {len(counts)} files")
    for e in errors:
        print("  " + e)
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
