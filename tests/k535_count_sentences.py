#!/usr/bin/env python3
"""K-535: counted sentences go through i18n::plural, so a catalogue can word "1 clip" and "3 clips" (and the
languages with more forms). Finds the four ways a count is glued to fixed words in src/:

  fmt   a translatable text (tr / N_) holding a count followed by a word: tr("%d notes put into ...")
  glue  a number glued to words on an interface line: std::to_string(n) + " tracks selected"
  tern  a hand-made plural: n == 1 ? "clip" : "clips"
  noun  a count beside a plural word that is its own text, often on the next line: "%d %s", n, tr("devices")

Lines that call i18n::plural or i18n::pluralf, debug output (printf, logging) and the MCP tools (English for the agent) are left
out; units ("%d ms", "%d Hz") are no count of things. A line that is no count sentence (an index: "Take 3 has
no audio") says so with a trailing comment holding "count-ok".

The baseline (k535_count_sentences_baseline.txt: kind, file, the line's text) may only shrink: a site not in it
fails, and so does a baseline entry no longer found (take it out). --write-baseline rewrites it from the tree.

Also (pluralf hardening): no formatted text in gridline.pot holds "% " before a conversion letter ("% d"): vsnprintf
takes that as a conversion, the catalogue's printf-parity guard as plain text.

Also: no plural call passes the same text for one and for many (a catalogue has one entry for both, so it cannot word
"1 more" apart): where English says both alike, each form gets its context, C_("one", "...") and C_("many", "...").
The calls not yet split are in k545_same_plural_baseline.txt (file, text), which may only shrink too.

Usage: k535_count_sentences.py <gridline source dir> [--write-baseline]
"""
import collections
import glob
import os
import re
import sys

ROOT = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 and not sys.argv[1].startswith("--") else os.path.join(os.path.dirname(__file__), ".."))
BASELINE = os.path.join(ROOT, "tests", "k535_count_sentences_baseline.txt")

NUM = r'%[-+ 0#]*\d*(?:hh|h|ll|l|z|j|t)?[diu]'
UNITS = {"ms", "s", "sec", "h", "min", "m", "hz", "khz", "db", "dbfs", "px", "smp", "st", "ct", "bpm", "lu", "lufs", "x", "k",
         "kb", "mb", "gb", "bit", "bits", "ch", "fps", "ppq", "mm", "cm", "in", "%", "of", "to", "and", "or", "by",
         "at", "from", "per"}  # (a position "on track %d at bar %d", a rate "%d per bar": no count of things)
LIT = r'"((?:[^"\\]|\\.)*)"'
TRLIT = re.compile(r'\b(?:i18n::)?(?:tr|N_)\(\s*' + LIT)
FMT_WORD = re.compile(NUM + r' +([A-Za-z][A-Za-z()/.-]*)')
GLUE = re.compile(r'to_string\([^;]*?\)\s*\+\s*"\s+([A-Za-z][A-Za-z()]*)')
GLUE_TR = re.compile(r'to_string\([^;]*?\)\s*\+\s*"\s*"\s*\+\s*(?:i18n::)?tr\(\s*"([A-Za-z][A-Za-z()]*)')
OPT = r'(?:std::string\()?(?:(?:i18n::)?(?:tr|N_)\(\s*)?'
TERN = re.compile(r'==\s*1\s*\?\s*' + OPT + LIT + r'\)?\)?\s*:\s*' + OPT + LIT)
UI = re.compile(r'\b(?:tr|N_|notify|notifyAction|Hint|SetTooltip|Text\w*|setHint|label|title|status|caption|AddText|tip|message|msg|'
                r'line|info|summary|badge|desc)\b', re.I)
DEV = re.compile(r'\b(?:printf|fprintf|logging::\w+|std::cerr|std::cout|devsig::|throw)\b')
SKIP_FILES = re.compile(r'(^|/)Mcp\w*\.cpp$')


def unit(word):
    return word.lower().rstrip('.,;:') in UNITS


def plural_pair(a, b):
    wa, wb = a.split(), b.split()
    if len(wa) != len(wb):
        return False
    diff = [(x, y) for x, y in zip(wa, wb) if x != y]
    if len(diff) != 1:
        return False
    x, y = diff[0]
    return (y in (x + "s", x + "es") or x in (y + "s", y + "es") or (x.endswith("y") and y == x[:-1] + "ies")
            or (x, y) in (("is", "are"), ("was", "were")))


FORMAT_CALL = re.compile(r'\b(?:snprintf|TextF|format|strf)\(')
CONV = re.compile(r'%(%|[-+ 0#]*(?:\d+|\*)?(?:\.(?:\d+|\*))?(?:hh|h|ll|l|z|j|t)?[a-zA-Z])')
NUM_TEXT = re.compile(NUM + r' +(%s)')
NOUN_ARG = re.compile(r'\b(?:i18n::)?tr\(\s*' + LIT)
PLURAL_WORD = re.compile(r'\b[A-Za-z]{2,}[^\W\dsSuU][sS]\b')


def call_args(text):
    """The arguments of a call, from just after its bracket."""
    out, depth, cur, i = [], 0, "", 0
    while i < len(text):
        c = text[i]
        if c == '"':
            m = re.match(LIT, text[i:])
            if not m:
                break
            cur += m.group(0)
            i += m.end()
            continue
        if c in ")]}" and depth == 0:
            break
        depth += (c in "([{") - (c in ")]}")
        if c == "," and depth == 0:
            out.append(cur.strip())
            cur = ""
        else:
            cur += c
        i += 1
    return out + [cur.strip()]


def noun_sites(text):
    """Calls whose format puts a number before a %s that is filled with a translated plural word."""
    for m in FORMAT_CALL.finditer(text):
        end = text.find(";", m.end())
        line0 = text.rfind("\n", 0, m.start()) + 1
        line = text[line0:text.find("\n", m.start())].strip()
        stmt_end = text.find("\n", end)
        if line.startswith("//") or "count-ok" in text[line0:stmt_end]:
            continue
        args = call_args(text[m.end():m.end() + 3000])
        f = next((i for i, x in enumerate(args) if x.startswith('"')), None)
        if f is None:
            continue
        fmt = "".join(re.findall(LIT, args[f]))
        for x in NUM_TEXT.finditer(fmt):
            nth = sum(1 for c in CONV.findall(fmt[:x.start(1)]) if c != "%")
            arg = args[f + 1 + nth] if f + 1 + nth < len(args) else ""
            if "plural" not in arg and "?" not in arg and any(  # ("n == 1 ? ... : ..." chooses its form: tern)
                    PLURAL_WORD.search(t) for t in NOUN_ARG.findall(arg)):
                yield line
                break


def scan():
    out = []
    for path in sorted(glob.glob(os.path.join(ROOT, "src", "**", "*"), recursive=True)):
        if not path.endswith((".cpp", ".h", ".inc")):
            continue
        rel = os.path.relpath(path, ROOT).replace(os.sep, "/")
        if SKIP_FILES.search(rel) or rel == "src/core/I18n.h":
            continue
        with open(path, encoding="utf-8", errors="replace") as f:
            text = f.read()
            out.extend(f"noun\t{rel}\t{s}" for s in noun_sites(text))
            for line in text.splitlines():
                s = line.strip()
                if s.startswith("//") or "plural(" in s or "pluralf(" in s or "pluralForm(" in s or "count-ok" in s or DEV.search(s):
                    continue
                kinds = []
                if any(any(not unit(m.group(1)) for m in FMT_WORD.finditer(lit)) for lit in TRLIT.findall(s)):
                    kinds.append("fmt")
                if UI.search(s) and (any(not unit(m.group(1)) for m in GLUE.finditer(s)) or
                                     any(not unit(m.group(1)) for m in GLUE_TR.finditer(s))):
                    kinds.append("glue")
                if any(plural_pair(m.group(1), m.group(2)) for m in TERN.finditer(s)):
                    kinds.append("tern")
                out.extend(f"{k}\t{rel}\t{s}" for k in kinds)
    return out


SPACE_CONV = re.compile(r' [-+#0]*\d*(?:\.\d+)?(?:hh|h|ll|l|L|z|j|t)?[diouxXeEfFgGaAcsp]')
REAL_CONV = re.compile(r'[-+#0]*(?:\d+\$)?\*?\d*(?:\.(?:\*|\d+))?(?:hh|h|ll|l|L|z|j|t)?[diouxXeEfFgGaAcsp]')


# Texts that look formatted but are only ever shown as they are (never a format): a placeholder's name.
PLAIN = {
    "Folder that %FLStudioFactoryData% points to (holds the samples FL projects use). Empty = detect.",  # ui::Hint, FL's variable
}


def space_conversions(pot):
    """Formatted msgids (holding a real conversion) that also hold a % then a space then a conversion letter ("% d"):
    vsnprintf takes that as a conversion, the catalogue guard (I18n.cpp) as plain text, so none may exist."""
    bad = []
    for mid in re.findall(r'^msgid "((?:[^"\\]|\\.)*)"$', pot, re.M):
        real = spaced = False
        i = 0
        while i < len(mid):
            if mid[i] != "%":
                i += 1
                continue
            if mid[i + 1:i + 2] == "%":
                i += 2
                continue
            rest = mid[i + 1:]
            if SPACE_CONV.match(rest):
                spaced = True
            elif REAL_CONV.match(rest):
                real = True
            i += 1
        if real and spaced and mid not in PLAIN:
            bad.append(mid)
    return bad


FORM = r'((?:C_\(\s*"(?:[^"\\]|\\.)*"\s*,\s*)?"(?:[^"\\]|\\.)*"\)?)'
SAME = re.compile(r'\bplural(?:f|Form)?\((?:[^"]|"")*?' + FORM + r'\s*,\s*' + FORM, re.S)


def same_forms():
    bad = []
    for path in sorted(glob.glob(os.path.join(ROOT, "src", "**", "*"), recursive=True)):
        if path.endswith((".cpp", ".h", ".inc")):
            with open(path, encoding="utf-8", errors="replace") as f:
                text = f.read()
            for m in SAME.finditer(text):
                if m.group(1).rstrip(")") == m.group(2).rstrip(")"):
                    bad.append("%s\t%s" % (os.path.relpath(path, ROOT).replace(os.sep, "/"), m.group(1)))
    return bad


found = scan()
same = same_forms()
with open(os.path.join(ROOT, "tests", "k545_same_plural_baseline.txt"), encoding="utf-8") as f:
    sameBase = collections.Counter(l.rstrip("\n") for l in f if l.strip() and not l.startswith("#"))
sameNew = sorted((collections.Counter(same) - sameBase).elements())
sameGone = sorted((sameBase - collections.Counter(same)).elements())
for x in sameNew:
    print("FAIL a plural call with the same text for one and many (give each form its context):", x.replace("\t", "  "))
for x in sameGone:
    print("FAIL k545_same_plural_baseline.txt entry no longer found (take it out):", x.replace("\t", "  "))
with open(os.path.join(ROOT, "assets", "i18n", "gridline.pot"), encoding="utf-8") as f:
    spaced = space_conversions(f.read())
for mid in spaced:
    print('FAIL a formatted text holds "% " before a conversion (vsnprintf takes it as one, the catalogue guard does not):', mid)
if "--write-baseline" in sys.argv:
    with open(BASELINE, "w", encoding="utf-8") as f:
        f.write("# K-535: counted sentences not yet through i18n::plural (tests/k535_count_sentences.py). Only ever shrinks.\n")
        f.writelines(x + "\n" for x in found)
    print(f"wrote {len(found)} entries")
    sys.exit(0)

with open(BASELINE, encoding="utf-8") as f:
    base = [l.rstrip("\n") for l in f if l.strip() and not l.startswith("#")]
have, want = collections.Counter(found), collections.Counter(base)
new = sorted((have - want).elements())
gone = sorted((want - have).elements())
for x in new:
    print("FAIL new counted sentence not through i18n::plural:", x.replace("\t", "  "))
for x in gone:
    print("FAIL baseline entry no longer found (take it out of the baseline):", x.replace("\t", "  "))
print(f"{len(found)} counted sentences left (baseline {len(base)}); {len(new)} new, {len(gone)} stale")
print(f"{len(spaced)} formatted texts with \"% \" before a conversion")
print(f"{len(same)} plural calls with one text for both forms (baseline {sum(sameBase.values())}); {len(sameNew)} new, {len(sameGone)} stale")
sys.exit(1 if new or gone or spaced or sameNew or sameGone else 0)
