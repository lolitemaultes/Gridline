#!/usr/bin/env python3
# Gridline - K-545: a menu text shown to the user is in the catalogue (assets/i18n/gridline.pot), so it can be translated.
# tools/i18n_extract.py reads the calls it knows; a text that reaches a menu another way (a helper it does not know, a
# table of names, one of two texts by a condition) stayed English in every language. These places are read from src/:
#   menu   a text inside the label of MenuItem / BeginMenu / subMenu
#   table  a name in a table of the same file whose entry is a menu or list row's label: MenuItem(kNames[i])
#   tr     every text inside tr(...) or N_(...), so a second one after ":" counts too
#   text   words put together in a variable that is a menu row's label
#   raw    such a row that shows its table's name without tr(...)
#   name   a text a function returns for a row, MenuItem(launchGridName(g)); the row translates it, or the function does
#          (also a row over the entries of a list in the same file, and a plugin group's category; a template's or script's category is its folder's name)
#   glued  a counted word made plural by a glued "s": snprintf(b, n, "%d bar%s", bars, bars == 1 ? "" : "s") reads English everywhere;
#          i18n::plural(bars, "%d bar", "%d bars") has both words. Files not done yet are named in GLUED_OPEN (it only shrinks)
#   python3 tests/k545_menu_texts.py <gridline source dir>
import glob
import os
import re
import sys

LIT = re.compile(r'"(?:[^"\\]|\\.)*"(?:(?:\s|//[^\n]*\n)*"(?:[^"\\]|\\.)*")*')  # (neighbouring texts are one)
ONE = re.compile(r'"((?:[^"\\]|\\.)*)"')
CTX = re.compile(r'\bC_\(\s*"[^"]*"\s*,|strcmp\([^()]*\)')  # (a context, an id compared)
MENU = re.compile(r'\b(?:MenuItem|BeginMenu|subMenu)\s*\(')
ROW = re.compile(r'\b(?:MenuItem|BeginMenu|subMenu|Selectable)\s*\(')
TR = re.compile(r'(?<![\w.>])(?:i18n::)?(?:tr|N_)\s*\(')  # (N_ in a file the tool does not read is lost too)
TABLE = r'\bconst char\s*\*\s*(?:const\s+)?%s\s*\[[^\]]*\]\s*=\s*\{([^{}]*)\}'
EACH = r"for\s*\(\s*(?:const\s+)?(?:auto|\w+)\s*&?\s*%s\s*:\s*(\w+)\s*\)"
LIST = r"\b%s\s*(?:\[[^\]]*\])?\s*=\s*\{(.*?)\};"
FIRST = re.compile(r'\{\s*((?:i18n::)?N_\()?("(?:[^"\\]|\\.)*")')
CATEGORY = re.compile(r"(?:MenuItem|BeginMenu|SeparatorText|Selectable|heading)\s*\(\s*\w+(?:\.|->)category\b")
UNITS = {"kHz", "bit", "fps", "BPM", "LUFS", "dBTP", "dBFS", "LFO"}


def argument(t, i, all_of_it=False):
    """The first argument (or all) of the call whose bracket opened just before i."""
    d, j, q = 0, i, False
    while j < len(t):
        c = t[j]
        if q:
            if c == "\\":
                j += 1
            elif c == '"':
                q = False
        elif c == '"':
            q = True
        elif c in "([{":
            d += 1
        elif c in ")]}":
            if d == 0:
                break
            d -= 1
        elif c == "," and d == 0 and not all_of_it:
            break
        j += 1
    return t[i:j]


def text_of(lit):
    """The characters a C++ text holds, with \\" and \\n kept as the catalogue writes them."""
    s = "".join(ONE.findall(re.sub(r'"(?:\s|//[^\n]*\n)+"', "", lit)))
    return re.sub(r"(?:\\x[0-9A-Fa-f]{2})+", lambda m: bytes.fromhex(m.group(0).replace("\\x", "")).decode("utf-8", "replace"), s)


def words(s):
    """The shown part of a text holding a word to translate (not a name such as C#4, a unit or an id)."""
    s = s.split("##")[0]
    s = re.sub(r"\b(?:add|no|maj|min|sus|dim|aug)\d+\b", " ", s)  # (chord names stay)
    s = re.sub(r"%[-+ 0#]*[\d.*]*(?:hh|h|ll|l|z)?[a-zA-Z]", " ", s)
    return [w for w in re.findall(r"[A-Za-z]{3,}", s) if w not in UNITS]


CALL = re.compile(r"\s*(i18n::tr\(\s*)?((?:\w+::)*)(\w+Name)\(")
# chord names, the sound themes' own names, names of the song's tracks and settings; still open and listed in TASKS.md (K-545): Plasma's warp names, a Junction control without a name
KEEP = {"chordTypeName", "themeName", "mixerTrackName", "paramDisplayName"} | {"morphDisplayName", "jControlName"}
FUNCTION = r"^(?:static |inline )?(?:const char ?\* ?|std::string )%s\([^)]*\) \{(.*?)(?:^\}|\}$)"
GLUED = re.compile(r'"[^"\n]*%[a-z]*[du] [A-Za-z ]+%s[^"\n]*"[^;]*?==\s*1\s*\?\s*""\s*:\s*"e?s"')
# files that still glue, each with its reason
GLUED_OPEN = {
    "main.cpp": "the audio device's status line in the settings (whole sentences with the settings area)",
    "JackCore.cpp": "the same status line from the JACK driver",
    "ScribeCommands.cpp": "an English log line a script reads, not shown in a window",
    "samplekeys_ui.cpp": "not translated yet: leaves the list with its translation",
    "wavetable_ui.cpp": "not translated yet: leaves the list with its translation",
}
COMPLETE = {}  # a function's name -> {(its file, the innermost named namespace around it): its text}, from every source file
SPACE = re.compile(r"^(?:inline )?namespace ([\w:]+) \{", re.M)


def collect(path, t):
    """Every ...Name function of a file. Many share a name (noteName 20 times), so each keeps its namespace."""
    for m in re.finditer(FUNCTION % r"(\w+Name)", t, re.M | re.S):
        spaces = SPACE.findall(t[:m.start()])
        there = COMPLETE.setdefault(m.group(1), {})
        key = (path, spaces[-1].split("::")[-1] if spaces else "")
        there[key] = there.get(key, "") + m.group(2)


def bodies(t, qualifier, name):
    """What the call `qualifier::name(` in file text t can mean: the function of that namespace (`namespace tb =
    gl::toolbar;` read too), or every function of that name when the namespace says nothing. Never the order of files."""
    there = COMPLETE.get(name, {})
    space = qualifier.rstrip(":").split("::")[-1]
    alias = re.search(r"\bnamespace " + re.escape(space) + r" = ([\w:]+);", t) if space else None
    if alias:
        space = alias.group(1).split("::")[-1]
    return [b for (_, s), b in sorted(there.items()) if s == space] or [b for _, b in sorted(there.items())]


def missing(text, pot):
    t = text
    out = []

    def check(kind, at, piece):
        for s in map(text_of, LIT.findall(CTX.sub("", piece))):
            shown = s.split("##")[0]
            if words(s) and shown not in pot and s not in pot:
                out.append((kind, t.count("\n", 0, at) + 1, shown))
    for m in MENU.finditer(t):
        check("menu", m.start(), argument(t, m.end()))
    for m in TR.finditer(t):
        check("tr", m.start(), argument(t, m.end()))
    seen = set()
    for m in ROW.finditer(t):
        a = argument(t, m.end())
        for name in re.findall(r"\b([A-Za-z_]\w*)\s*\[", a):
            raw = re.match(r"\s*" + re.escape(name) + r"\s*\[", a)
            # the nearest table of that name above the row
            tables = [x for x in re.finditer(TABLE % re.escape(name), t[:m.start()])]
            # (another list of that name declared since: not this table)
            if tables and re.search(r"\bauto\s*&?\s*" + re.escape(name) + r"\s*=", t[tables[-1].end():m.start()]):
                tables = []
            if tables and tables[-1].start() not in seen:
                seen.add(tables[-1].start())
                check("table", tables[-1].start(), tables[-1].group(1))
            if tables and raw and not TR.search(tables[-1].group(1)) and any(words(text_of(s)) for s in LIT.findall(CTX.sub("", tables[-1].group(1)))):
                out.append(("raw", t.count("\n", 0, m.start()) + 1, name))
        m2 = re.match(r"\s*(i18n::tr\(\s*)?(\w+)\.(\w+)(?:\.c_str\(\))?\s*\)?\s*$", a)
        loops = [x for x in re.finditer(EACH % re.escape(m2.group(2)), t[:m.start()])] if m2 else []
        lists = [x for x in re.finditer(LIST % re.escape(loops[-1].group(1)), t[:m.start()], re.S)] if loops else []
        if lists:
            rows = [x.group(2) for x in FIRST.finditer(CTX.sub("", lists[-1].group(1))) if words(text_of(x.group(2)))]
            if rows and not m2.group(1):
                out.append(("raw", t.count("\n", 0, m.start()) + 1, f"{m2.group(2)}.{m2.group(3)} of {loops[-1].group(1)}"))
            for s in map(text_of, rows):
                if s not in pot:
                    out.append(("table", t.count("\n", 0, lists[-1].start()) + 1, s))
    for m in MENU.finditer(t):
        v = re.match(r"\s*(\w+)(?:\.c_str\(\))?\s*$", argument(t, m.end()))
        if not v or v.group(1) in ("label", "name") and "BeginMenu(label)" in t[m.start():m.start() + 20]:
            continue
        w = max(0, m.start() - 600)
        prints = list(re.finditer(r"\bsnprintf\s*\(\s*%s\s*," % re.escape(v.group(1)), t[w:m.start()]))
        if prints:
            check("text", w + prints[-1].start(), argument(t, w + prints[-1].end(), True))
            continue
        sets = list(re.finditer(r"\b(?:std::string|char\s*\*(?:\s*const)?|auto)\s+%s\s*=" % re.escape(v.group(1)), t[max(0, m.start() - 3000):m.start()]))
        if sets:
            at = max(0, m.start() - 3000) + sets[-1].start()
            piece = argument(t, max(0, m.start() - 3000) + sets[-1].end(), True).split(";")[0]
            check("text", at, piece)
    for m in MENU.finditer(t):
        c = CALL.match(argument(t, m.end()))
        if not c or c.group(3) in KEEP:
            continue
        here = re.search(FUNCTION % re.escape(c.group(3)), t, re.M | re.S)
        line = t.count("\n", 0, m.start()) + 1
        for body in [here.group(1)] if here and not c.group(2) else bodies(t, c.group(2), c.group(3)):
            lits = [s for s in map(text_of, LIT.findall(CTX.sub("", re.sub(r"static_assert\(.*?\);", "", body)))) if words(s)]
            if not c.group(1) and "tr(" not in body and lits:
                out.append(("raw", line, c.group(3)))
            out += [("name", line, s) for s in lits if s not in pot]
    for m in GLUED.finditer(t):
        if not re.search(r"printf\(\s*(?:stdout,|stderr,)?\s*$", t[max(0, m.start() - 40):m.start()]):  # (a line on the console is no interface text)
            out.append(("glued", t.count("\n", 0, m.start()) + 1, m.group(0).split('"')[1]))
    for m in CATEGORY.finditer(t):
        out.append(("raw", t.count("\n", 0, m.start()) + 1, "category"))
    return out


def main():
    root = sys.argv[1] if len(sys.argv) > 1 else "."
    with open(os.path.join(root, "assets/i18n/gridline.pot"), encoding="utf-8") as f:
        blocks = f.read().split("\n\n")
    pot = set()
    for b in blocks:
        m = re.search(r'^msgid ((?:".*"\n?)+)', b, re.M)
        if m:
            pot.add("".join(re.findall(r'"(.*)"', m.group(1))))
    probe = 'MenuItem(word("Lost row")); MenuItem(n ? tr("Known") : "Known");\nconst char* k[] = {"Known", "Lost name"}; MenuItem(tr(k[i])); x(tr(y ? "Known" : "Lost end")); snprintf(b, 9, "%d bar%s", n, n == 1 ? "" : "s");'
    if sorted(x[2] for x in missing(probe, {"Known"})) != ["%d bar%s", "Lost end", "Lost name", "Lost row"]:
        print("not ok - the check finds its own probe:", missing(probe, {"Known"}))
        return 1
    bad = files = 0
    glued = set()
    for p in glob.glob(os.path.join(root, "src/**/*.*"), recursive=True):
        if p.endswith((".cpp", ".inc", ".h")):
            with open(p, encoding="utf-8") as f:
                collect(p, f.read())
    for p in sorted(glob.glob(os.path.join(root, "src/**/*.*"), recursive=True)):
        if not p.endswith((".cpp", ".inc", ".h")):
            continue
        files += 1
        with open(p, encoding="utf-8") as f:
            for kind, line, text in missing(f.read(), pot):
                if kind == "glued" and os.path.basename(p) in GLUED_OPEN:
                    glued.add(os.path.basename(p))
                    continue
                bad += 1
                print(f'# {kind} {os.path.relpath(p, root)}:{line} "{text}"')
    for f in sorted(set(GLUED_OPEN) - glued):
        bad += 1
        print(f"# {f} glues no plural any more: take it out of GLUED_OPEN")
    if files < 500 or len(pot) < 10000:
        print(f"not ok - only {files} files, {len(pot)} texts read")
        return 1
    print(f"{'ok' if not bad else 'not ok'} - every menu text is in the catalogue ({bad} missing; {files} files, {len(pot)} texts)")
    return 1 if bad else 0


sys.exit(main())
