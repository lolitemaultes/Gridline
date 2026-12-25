#!/usr/bin/env python3
# Gridline - K-545: a name with a context mark (C_("curve shape", "Smooth") is "\x04curve shape\x04Smooth") is only for the
# screen. A function of the core, the engine or a pack's sound part that returns such a name is called inside i18n::tr (or
# contextFree) everywhere, so the mark never
# reaches a file, a script, the log or the assistant's tools.
# usage: k545_context_names.py <gridline source dir>   (it also plants a mistake and must find it)
import glob
import os
import re
import sys

ROOT = os.path.abspath(sys.argv[1])
SHOWN = re.compile(r"(?:\btr|\btrParam|\bcontextFree|\binterfaceText|\bplural|\bpluralf|\btrMessage)\s*\(\s*$")
TRANSLATED = {"keySignatureName"}  # these translate the marked name themselves and return finished text (src/core/SmoothScore.cpp)
FUNC = re.compile(r"^(?:static\s+)?(?:const char\*|std::string)\s+(\w+)\([^;{]*\)\s*(?:const\s*)?\{", re.M)


def text(p):
    return re.sub(r"//[^\n]*", "", open(p, encoding="utf-8", errors="replace").read())


def core(rel):
    return rel.startswith(("src/core/", "src/engine/")) or re.search(r"_(?:dsp|info)\.cpp$", rel)


def body(s, at):
    depth, i = 1, at
    while depth and i < len(s):
        depth += {"{": 1, "}": -1}.get(s[i], 0)
        i += 1
    return s[at:i]


def visible(files, name, home, rel):  # the file can call it: its own, or declared in the home file's header
    return home == rel or bool(re.search(r"\b(?:const char\*|std::string)\s+" + name + r"\(", files.get(os.path.splitext(home)[0] + ".h", "")))


def check(files):
    bad, names = [], {}
    for rel, s in files.items():
        if core(rel):
            for m in FUNC.finditer(s):
                if m.group(1) not in TRANSLATED and re.search(r"(?<!tr\()\bC_\(", re.sub(r"i18n::plural\w*\([^;]*;", "", body(s, m.end()))):
                    names[m.group(1)] = rel
    wrap = True
    while wrap:  # a function that only hands such a name on is one too (shapeName of the envelope page)
        wrap = False
        for rel, s in files.items():
            for m in FUNC.finditer(s):
                r = re.fullmatch(r"\s*return\s+(?:\w+::)*(\w+)\(.*\);\s*\}", body(s, m.end()), re.S)
                if r and r.group(1) in names and m.group(1) not in names and visible(files, r.group(1), names[r.group(1)], rel):
                    names[m.group(1)] = rel
                    wrap = True
    uses = 0
    for rel, s in files.items():
        spans = [(m.start(), m.end() + len(body(s, m.end()))) for m in FUNC.finditer(s) if m.group(1) in names]
        for n, home in names.items():
            if not visible(files, n, home, rel):
                continue  # the other file's own function of that name
            for m in re.finditer(r"\b" + n + r"\s*\(", s):
                before = re.sub(r"(?:\w+::)+$", "", s[:m.start()])
                if re.search(r"(?:const char\*|std::string)\s+$", before) or any(a <= m.start() < b for a, b in spans):
                    continue  # its declaration, or the function that hands it on
                uses += 1
                if not SHOWN.search(before):
                    bad.append("%s:%d: %s() may return a name with a context mark: show it through i18n::tr" % (rel, s.count("\n", 0, m.start()) + 1, n))
    return names, uses, bad


files = {os.path.relpath(p, ROOT).replace(os.sep, "/"): text(p)
         for e in ("cpp", "h", "inc", "mm") for p in glob.glob(os.path.join(ROOT, "src", "**", "*." + e), recursive=True)}
names, uses, bad = check(files)
for b in bad:
    print("FAIL " + b)
planted = dict(files, **{"src/core/PlantedFile.cpp": "void save(Json& j) {\n  j[\"shape\"] = Json::string(autoShapeName(s));\n}\n"})
seen = [b for b in check(planted)[2] if "PlantedFile" in b]
if not seen:
    print("FAIL the check does not see a planted name in a file writer")
print("%d functions return a name with a context mark (%s), %d uses, %d not through i18n::tr" % (len(names), ", ".join(sorted(names)), uses, len(bad)))
sys.exit(1 if bad or not seen else 0)
