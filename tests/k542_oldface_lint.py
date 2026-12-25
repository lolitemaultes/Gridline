#!/usr/bin/env python3
"""Gridline - K-542 sweep gate (a): no hand-drawn old toggle face.

The old toggle-on look (K-491) was a lit box: a coloured underline under the chosen button and / or a lit (accent)
border round it. K-542 (user 2026-12-17) replaces it everywhere with the shared segmented / On|Off faces
(ui::face::segment, ui::onOffPair, pui::segmented, dusk::segSwitch, ...). The shared helpers are fixed and checked by
the toggle draw-log (k542_togglelog_app); pack and window code that paints its own face is not, so this lint finds,
in the UI source files under src/app and src/packs, the lines that draw:
  U  a thin horizontal bar (AddLine with one y, or AddRectFilled at most 4 px tall) on an item's bottom edge, in an
     accent colour (hot / select / accent / lit / family / led / tc / tone / a role colour; offsets plain or scaled,
     cv.d(2.0f)), where the line or the three before it test a state (on, sel, active, lit, chosen, i == sel, ...): an
     underline for an "on" state;
  E  an outline (AddRect, not filled) whose colour is a state test picking an accent, or an accent outline that a
     state test guards (on its line, an `if (on) {` opening its block up to three lines before, or a painter named for
     the lit state, litFace and the like, up to six lines before): a lit border (a
     neutral outline guarded by a state test is not one).
  U (K-633, whatever the colour is called and wherever the state test sits) a bar or line at most 4 px tall on an
     item's lower edge that spans the item's width (from its left edge to its right edge, each with a fixed inset),
     except in a neutral colour (a border, a rule, a grid line, a sheen). A bar whose length is a value (a factor, a
     clamp, a max in its x) is a value bar, not a face;
  E (K-633) an outline in a non-neutral colour drawn up to three lines before or after such a bar.
Selection outlines of objects (a selected note, clip or card) match E too: they are listed, and the inventory
(handoff/k542-sweep-inventory.md) says per line which ones are toggles the sweep converts. One designed exception: a
line carrying the token "// k542-lint-exempt: power-edge" (the shared power switch's edge, its line only).
tests/k542_oldface_baseline.tsv lists the lines still allowed, exactly (file, the line's text), coordinator 12-17:
  - a line not on the list fails: draw the shared face instead;
  - a listed line that is fixed or gone fails until it is taken off (--write), so a fixed line never makes room for a
    new one.
  python3 k542_oldface_lint.py <gridline dir> <baseline.tsv> [--write] [--list] | --self-test
"""
import bisect
import os
import re
import sys
import tempfile

EXTS = (".cpp", ".h", ".inc", ".mm")
STATE = re.compile(r"\b(on|isOn|sel|selected|active|lit|chosen|armed|cur\s*==|i\s*==\s*sel|k\s*==\s*sel)\b")
ACCENT = re.compile(r"(hot|select|accent|[lL]it|family|led|colour|Col\(|role|litCol|\btc\b|\btone\b)")
NUM = r"(?:(?:cv|c|k|F)\.(?:d|s|px)\(|d\()?(\d+(?:\.\d+)?)f?\)?"  # (a scaled offset too: cv.d(2.2f))
_Y = r"((?:[^()]|\([^()]*\))+?)"  # a y expression with at most one level of parentheses (cv.d(2.0f))
BAR = re.compile(r"Add(RectFilled|Line)\(\s*(?:[\w.:]+\()?ImVec2\(([^,]+),\s*" + _Y + r"\)\s*,\s*(?:[\w.:]+\()?ImVec2\(([^,]+),\s*" + _Y + r"\)")
TOP = re.compile(r"(p0\.y|a\.y|t0\.y|\by0\b|tl\.y|a0\.y|gMin|origin|c\.y$|min\.y)")
BOTTOM = re.compile(r"(1\.y|b\.y|max\.y|\+ h\b|h - |\by1\b|bot)")
EDGE_TERN = re.compile(r"AddRect\([^;]*\b(on|sel|active|lit|chosen|isOn|selected)\b\s*\?\s*[^:;]*(hot|select|accent|[lL]it|family|colour|led)")
NEUTRAL = re.compile(r"\b(?:[A-Za-z_.]*\.)?(?:fieldBorder|line|lineStrong|lineHi|border|textDim|textFaint|ink)\b")
# The explicit token that exempts the one line carrying it (only the shared power switch's edge uses it).
EXEMPT = "// k542-lint-exempt: power-edge"
EDGE_IF = re.compile(r"if\s*\(\s*!?\s*(on|sel|lit|active|chosen|isOn|selected)\s*\)[^;]*AddRect\(")
# the guard on its own line: `if (on) {` opening the block the outline is drawn in (within the three lines before it)
# a painter of the lit state itself (litFace, onFace, chosenFace ...): its body has no state test, its name is the state
LIT_FN = re.compile(r"\b\w*(?:[lL]it|On|on|[cC]hosen|[sS]elected)Face\s*\(.*\)\s*\{\s*$")
IF_BLOCK = re.compile(r"if\s*\(\s*(on|sel|lit|active|chosen|isOn|selected)\s*\)\s*\{\s*$")


# --- K-633: the bar rule that needs no name and no state test
CALL = re.compile(r"Add(RectFilled|Line|Rect)\(")
POINT = re.compile(r"(?:[\w.:]*?)(?:ImVec2|v2|cv\.p|c\.p|F\.p|\bp|\bat)\((.*)\)$", re.S)
INSET = re.compile(r"\s*[+-]\s*(?:(?:cv\.|c\.|k\.|F\.)?(?:d|s|px)\()?(?:M\()?\d+(?:\.\d+)?f?\)?\)?$|\s*[+-]\s*(?:inset|pad|r|rounding|tk\.radius|pad \* 0\.5f)$")
LEFT = re.compile(r"^(?:\w+\.x|s?x)$")
RIGHT = re.compile(r"^(?:\w+\.x|\w+(?:\.\w+)? \+ (?:\w*[wW]|\w*w\[\w+\]|\w+\.x|bs|sz|size))$")
QUIET = re.compile(r"\b(?:line\w*|\w*[bB]order\w*|\w*[gG]rid\w*|section\w*|WaveGrid\w*|surface\d*|frame|paper|ink|\w*[sS]heen|edge|edgeCol|lo|faint|whiteEdge|"
                   r"playhead|BtnLo|IM_COL32|IM_COL32_WHITE|IM_COL32_BLACK|shade|rgb|lighten|fg)\b")
VALUE = re.compile(r"[*]|\b(?:std::(?:max|min|clamp)|\w*(?:fill|frac|norm)\w*)")


def _args(t, i):
    """the arguments of the call whose `(` is just before t[i], or None"""
    depth, out, cur = 0, [], ""
    for ch in t[i:i + 1200]:
        if ch in "([{":
            depth += 1
        elif ch in ")]}":
            depth -= 1
            if depth < 0:
                return out + [cur.strip()]
        if ch == "," and depth == 0:
            out.append(cur.strip())
            cur = ""
        else:
            cur += ch
    return None


def _point(a):
    m = POINT.match(a)
    xy = _args(m.group(1) + ")", 0) if m else None
    return xy if xy and len(xy) == 2 else None


def bars(text):
    """{line index: 'U' | 'E'} by the K-633 rules (a call may run over several lines: its first line counts)."""
    lines = text.split("\n")
    starts = [0]
    for l in lines:
        starts.append(starts[-1] + len(l) + 1)
    hits, outlines = {}, []
    for m in CALL.finditer(text):
        n = bisect.bisect_right(starts, m.start()) - 1
        if lines[n].strip().startswith("//") or EXEMPT in lines[n]:
            continue
        a = _args(text, m.end())
        if not a or len(a) < 3:
            continue
        col = " ".join(a[2].split())  # (`h - 3` counts from the edge; `b.y - pp` is a value's place)
        if m.group(1) == "Rect":
            if not QUIET.search(col) and not NEUTRAL.search(col):
                outlines.append(n)
            continue
        p, q = _point(a[0]), _point(a[1])
        if not p or not q or QUIET.search(col):
            continue
        (b0, o0), (b1, o1) = _y(p[1]), _y(q[1])
        if b0 != b1 or "*" in b0 or re.search(r"- [a-z]\w*", b0) or TOP.search(b0) or not BOTTOM.search(b0):
            continue
        if abs(o0 - o1) > (0.01 if m.group(1) == "Line" else 4) or (m.group(1) == "RectFilled" and (abs(o0 - o1) < 0.01 or o0 > 0)):
            continue
        x0, x1 = INSET.sub("", p[0]), INSET.sub("", q[0])
        if x0 == x1 or VALUE.search(x0) or VALUE.search(x1) or not LEFT.match(x0) or not RIGHT.match(x1):
            continue
        hits[n] = "U"
    for n in outlines:
        if any(abs(n - u) <= 3 for u, r in hits.items() if r == "U"):
            hits.setdefault(n, "E")
    return hits


def _y(e):
    e = e.strip()
    m = re.match(r"(.*?)\s*-\s*" + NUM + r"$", e)
    if m:
        return m.group(1).strip(), -float(m.group(2))
    m = re.match(r"(.*?)\s*\+\s*" + NUM + r"$", e)
    if m:
        return m.group(1).strip(), float(m.group(2))
    return e, 0.0


def classify(lines, i):
    """'U', 'E' or None for line i (0-based)."""
    line = lines[i]
    if line.strip().startswith("//") or EXEMPT in line:  # (the token exempts its own line only)
        return None
    ctx = " ".join(lines[max(0, i - 3):i + 1])
    in_lit_fn = any(LIT_FN.search(l) for l in lines[max(0, i - 6):i])
    if in_lit_fn:
        ctx += " on"  # (the function's name is its state test)
    for m in BAR.finditer(line):
        kind, _, y0, _, y1 = m.groups()
        b0, o0 = _y(y0)
        b1, o1 = _y(y1)
        if b0 != b1 or TOP.search(b0) or not BOTTOM.search(b0):
            continue
        if kind == "Line" and abs(o0 - o1) > 0.01:
            continue
        if kind == "RectFilled" and (abs(o0 - o1) > 4 or o0 > 0):
            continue
        if ACCENT.search(line) and STATE.search(ctx):
            return "U"
    if EDGE_TERN.search(line) or (EDGE_IF.search(line) and not NEUTRAL.search(line.split("AddRect(", 1)[1])):
        return "E"
    if "AddRect(" in line and (in_lit_fn or any(IF_BLOCK.search(l) for l in lines[max(0, i - 3):i])):
        rest = line.split("AddRect(", 1)[1]
        if ACCENT.search(rest) and not NEUTRAL.search(rest):
            return "E"
    return None


def scan(root, only_wide=None):
    """{file: [(line no, rule, text)]}; `only_wide` (a set) takes the (file, text) only the K-633 rules find"""
    out = {}
    for sub in ("src/app", "src/packs"):
        base = os.path.join(root, sub)
        for d, _, files in os.walk(base):
            for f in files:
                if not f.endswith(EXTS) or "_dsp" in f:  # DSP code draws nothing
                    continue
                p = os.path.join(d, f)
                with open(p, encoding="utf-8", errors="replace") as fh:
                    text = fh.read()
                lines, wide = text.split("\n"), bars(text)
                hits = []
                for i in range(len(lines)):
                    old = classify(lines, i)
                    r = old or wide.get(i)
                    if r:
                        if not old and only_wide is not None:
                            only_wide.add((os.path.relpath(p, root).replace(os.sep, "/"), lines[i].strip()))
                        hits.append((i + 1, r, lines[i].strip()))
                if hits:
                    out[os.path.relpath(p, root).replace(os.sep, "/")] = hits
    return out


def entries(hits):
    """{(file, the line's text): how many times} from scan(): the exact lines (a line's text is its key, so moving
    code does not change the list; a repeated identical line counts once per copy)."""
    out = {}
    for f, hs in hits.items():
        for _, _, text in hs:
            k = (f, text)
            out[k] = out.get(k, 0) + 1
    return out


def read_baseline(path, notes=None):
    """{(file, text): copies}; `notes` (a dict) takes the third column, the reason and the owner, per row"""
    b = {}
    if os.path.exists(path):
        with open(path, encoding="utf-8") as fh:
            for line in fh:
                if not line.strip() or line.startswith("#"):
                    continue
                f, text, *note = line.rstrip("\n").split("\t")
                b[(f, text)] = b.get((f, text), 0) + 1
                if notes is not None and note and note[0].strip():
                    notes[(f, text)] = note[0].strip()
    return b


def write_baseline(path, hits):
    notes = {}
    read_baseline(path, notes)
    with open(path, "w", encoding="utf-8") as fh:
        fh.write("# K-542 sweep: the old toggle-face lines still allowed (tests/k542_oldface_lint.py: U underline, E lit edge),\n")
        fh.write("# exactly: file <TAB> the line's text (coordinator 12-17). Shrink-only: a line not listed fails, a listed line that\n")
        fh.write("# is gone fails until it is taken off (--write), so a fixed line never makes room for a new one.\n")
        fh.write("# A line only the K-633 rules find carries a third column: why it is still here, and who takes it (--write keeps it).\n")
        for (f, text), n in sorted(entries(hits).items()):
            for _ in range(n):
                fh.write(f"{f}\t{text}" + (f"\t{notes[(f, text)]}" if (f, text) in notes else "") + "\n")


def check(root, baseline):
    notes, wide = {}, set()
    hits, base = scan(root, wide), read_baseline(baseline, notes)
    now = entries(hits)
    errors = []
    for (f, text), n in sorted(now.items()):
        if n > base.get((f, text), 0):
            errors.append(f"{f}: an old toggle face not on the list - draw the shared face (ui::face::toggle / segment, ui::onOffPair): {text[:120]}")
        elif (f, text) in wide and (f, text) not in notes:
            errors.append(f"{f}: a line only the K-633 rules find needs its reason and owner in the baseline's third column: {text[:120]}")
    for (f, text), n in sorted(base.items()):
        if n > now.get((f, text), 0):
            errors.append(f"{f}: a listed line is fixed or gone - take it off the list (k542_oldface_lint.py --write): {text[:120]}")
    return now, errors


def self_test():
    samples_hit = [
        "if (on) dl->AddLine(ImVec2(c0.x + 3, c1.y - 1), ImVec2(c1.x - 3, c1.y - 1), k.select, 2.0f);",
        "if (i == sel) dl->AddRectFilled(ImVec2(x + 6, p1.y - 2), ImVec2(x + w - 6, p1.y), tk.hot);",
        "dl->AddRect(p0, p1, on ? P.hot : P.line, 4.0f);",
        "if (lit) dl->AddRect(p, ImVec2(p.x + w, p.y + h), P.hot, theme::radiusSm());",
        # (tightened 12-17) a scaled offset and a tone colour, guarded a few lines up by an `if (on) {` block
        "if (on) cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(3.5f), p1.y - cv.d(2.2f)), ImVec2(p1.x - cv.d(3.5f), p1.y - cv.d(0.5f)), tc, 1.0f);",
    ]
    block_hit = ["  if (on) {", "    dusk::vgradRect(cv.dl, p0, p1, a, b, r);", "    cv.dl->AddRect(p0, p1, theme::withAlpha(tc, 0.7f), r, 0, 1.0f);"]
    samples_miss = [
        "dl->AddLine(ImVec2(p0.x + 2, p0.y + 0.5f), ImVec2(p1.x - 2, p0.y + 0.5f), alpha(IM_COL32_WHITE, 0.18f), 1.0f);",  # top highlight
        "dl->AddLine(ImVec2(p0.x, p1.y - 0.5f), ImVec2(p1.x, p1.y - 0.5f), tk.sectionLine, 1.0f);",  # a rule, no state
        "// if (on) dl->AddRect(p0, p1, on ? P.hot : P.line);",
        "ui::face::segment(dl, a, b, 4, on, hov, false, false, 0, \"x\");",
        "if (!on) dl->AddRect(ImVec2(m0.x + 1, m0.y), ImVec2(m0.x + 9, m1.y), C.fieldBorder, cv.d(1.5f));",  # a neutral off outline
    ]
    # (batch 4) a painter of the lit state itself: no state test on its lines, the function's name says it
    lit_fn = ["inline void litFace(const Canvas& cv, ImVec2 p0, ImVec2 p1, ImU32 tone) {", "  const float r = cv.d(3.0f);",
              "  cv.dl->AddRect(p0, p1, theme::withAlpha(tone, 0.7f), r, 0, 1.0f);",
              "  cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(3.5f), p1.y - cv.d(2.2f)), ImVec2(p1.x - cv.d(3.5f), p1.y - cv.d(0.5f)), tone, 1.0f);"]
    ok_rules = all(classify([s], 0) for s in samples_hit) and not any(classify([s], 0) for s in samples_miss) \
        and classify(block_hit, 2) == "E" and classify(lit_fn, 2) == "E" and classify(lit_fn, 3) == "U"
    # K-633: no telling colour name, the state test out of sight; and what is not a face
    old = """      cv.dl->AddRect(p0, p1, theme::withAlpha(toneCol, 0.7f), r, 0, 1.0f);
      cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(4.0f), p1.y - cv.d(3.0f)), ImVec2(p1.x - cv.d(4.0f), p1.y - cv.d(1.0f)), toneCol, 1.0f);
      dl->AddRectFilled(ImVec2(x + 4, y + h - 3), ImVec2(x + w - 4, y + h - 1),
                        activeCol, 1.0f);
      cv.dl->AddRectFilled(ImVec2(b0.x + inset, b1.y - cv.d(3.0f)), ImVec2(b1.x - inset, b1.y - cv.d(1.0f)), col);
"""
    not_a_face = """
      cv.dl->AddRectFilled(ImVec2(bx0, p1.y - cv.d(3.0f)), ImVec2(bx0 + (bx1 - bx0) * v, p1.y - cv.d(1.0f)), toneCol, 1.0f);
      dl->AddLine(ImVec2(p0.x, p1.y - 0.5f), ImVec2(p1.x, p1.y - 0.5f), theme::withAlpha(P.line, 0.8f), 1.0f);
      dl->AddLine(ImVec2(h0.x + 3, (h0.y + h1.y) * 0.5f), ImVec2(h1.x - 3, (h0.y + h1.y) * 0.5f), fc, 2.0f);
      dl->AddRect(p0, p1, toneCol, r, 0, 1.0f);
      dl->AddRectFilled(ImVec2(p0.x + 1, p0.y + 1), ImVec2(p1.x - 1, p0.y + 3), col, 2.0f);
"""
    ok_rules = ok_rules and bars(old) == {0: "E", 1: "U", 2: "U", 4: "U"} and bars(not_a_face) == {}
    # The one designed exception (coordinator 12-17): the shared power switch's 1 px edge, exempt only on the line that
    # carries the explicit token; the same line without it, or with any other comment, still counts.
    edge = "dl->AddRect(a, b, on ? P.led : P.line, rad, ImDrawFlags_None, 1.0f);"
    ok_marker = (classify([edge + "  " + EXEMPT], 0) is None and classify([edge], 0) == "E"
                 and classify([edge + "  // power edge"], 0) == "E" and classify([EXEMPT, edge], 1) == "E")
    ok_rules = ok_rules and ok_marker
    # The baseline is the exact list of lines (coordinator 12-17): a fixed line cannot make room for a new one.
    with tempfile.TemporaryDirectory() as t:
        os.makedirs(os.path.join(t, "src/app"))
        os.makedirs(os.path.join(t, "src/packs/x"))
        a = os.path.join(t, "src/app/a.cpp")
        with open(a, "w") as fh:
            fh.write(samples_hit[0] + "\n" + samples_miss[0] + "\n" + samples_hit[2] + "\n")
        bl = os.path.join(t, "b.tsv")
        write_baseline(bl, scan(t))
        clean = not check(t, bl)[1]
        with open(os.path.join(t, "src/packs/x/new_ui.cpp"), "w") as fh:
            fh.write(samples_hit[3] + "\n")
        grew = check(t, bl)[1]
        os.remove(os.path.join(t, "src/packs/x/new_ui.cpp"))
        with open(a, "w") as fh:  # one listed line fixed, the other still there
            fh.write(samples_hit[0] + "\n" + samples_miss[3] + "\n")
        fixed = check(t, bl)[1]
        with open(a, "w") as fh:  # one listed line fixed and a different old line added in the same file
            fh.write(samples_hit[0] + "\n" + samples_hit[1] + "\n")
        swapped = check(t, bl)[1]
        with open(a, "w") as fh:  # a line only the K-633 rules find: listed, it still needs its reason, which --write keeps
            fh.write(old.split("\n")[1] + "\n")
        write_baseline(bl, scan(t))
        bare = check(t, bl)[1]
        with open(bl, encoding="utf-8") as fh:
            rows = fh.read().rstrip("\n")
        with open(bl, "w", encoding="utf-8") as fh:
            fh.write(rows + "\twhy (who)\n")
        write_baseline(bl, scan(t))
        noted = not check(t, bl)[1]
    good = (ok_rules and clean and len(grew) == 1 and "new_ui.cpp" in grew[0] and len(fixed) == 1 and "fixed" in fixed[0]
            and len(swapped) == 2 and len(bare) == 1 and "reason" in bare[0] and noted)
    print("k542 old-face lint self-test:", "ok" if good else f"FAILED (rules {ok_rules}, clean {clean}, grew {grew}, fixed {fixed}, swapped {swapped}, bare {bare}, noted {noted})")
    return 0 if good else 1


def main(argv):
    if "--self-test" in argv:
        return self_test()
    root, baseline = argv[1], argv[2]
    if "--write" in argv:
        write_baseline(baseline, scan(root))
        print(f"wrote {baseline}")
        return 0
    if "--list" in argv:
        for f, hits in sorted(scan(root).items()):
            for n, r, text in hits:
                print(f"{f}:{n}\t{r}\t{text[:160]}")
        return 0
    counts, errors = check(root, baseline)
    print(f"k542 old-face lint: {sum(counts.values())} old toggle-face lines in {len({f for f, _ in counts})} files")
    for e in errors:
        print("  " + e)
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
