#!/usr/bin/env python3
# Gridline - K-598 (user 12-22: one accent per plugin): the hue test of the plugin editors. The rule is section C of
# docs/design/plugin-ui-guideline.md.
#
#   colour_rule.py <gridline source dir> [--todo tests/colour_todo.tsv] [--write-todo <file>] [--expect dark|light i/n] <log.tsv>...
#
# Reads the logs GRIDLINE_COLOUR_LOG writes (src/app/ColourLog.h) and counts, per plugin, on its worst page:
#   hues    accent hues that are not the family's (theme::Family) and not in a box the code marks (ColourKeep.h)
#   titles  coloured words outside a control (titles, captions, number texts are neutral)
#   edges   coloured card edges
# All three must be 0. tests/colour_todo.tsv holds the plugins that are not there yet; its numbers only go down, and with no
# --todo nothing is excused. A marked box may be drawn in: "meter" green, yellow, orange, red; "power" green; "warning" red;
# "mute" red, and only round what shows a muted state (a badge, a caption, the lit Mute button): any other hue in the box, or no
# red in it, is an error of its own, to-do list or not; "partner" the family's second colour; any other kind the colours
# tests/colour_allow.tsv lists for that plugin. All but the first four need a row there, with the reason; a row more is the
# user's decision. --expect: the log is of that theme and
# holds every editor of that share of the list, so that a run that stopped early does not pass.
import collections
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from colour_map import MIN_AREA, MIN_CHROMA, SAME_HUE, hue_dist, hue_name, lch, pages, where  # noqa: E402

FREE = {"meter": (0xA8E44A, 0xF2D04A, 0xFF9637, 0xFF5B53), "power": (0xA8E44A,), "warning": (0xFF5B53,), "mute": (0xFF5B53,)}
PARTNER = {"synth": (0xFFE08A, 0xE8A200), "sample": (0xFFE08A, 0xE8A200), "space": (0xFFE08A, 0xE8A200), "tone": (0xFFE08A, 0xE8A200),
           "dynamics": (0xA9DDFF, 0x3C96F0), "voice": (0xE583F7,), "structure": (0xE583F7,)}  # theme::familyPartner, Dark and Light
MARK_HUE = 24.0  # a marked box's colour against the listed one
FAINT_RED = 0.03  # a lit Mute button's face in Dark is this faint a red; the greys of an unlit one are under it


def inside(b, box):
    """Shape b lies in the marked box, give or take 3 px."""
    return box[0] - 3 <= b[0] and box[1] - 3 <= b[1] and b[0] + b[2] <= box[0] + box[2] + 3 and b[1] + b[3] <= box[1] + box[3] + 3


def hue(rgb):
    return lch([(rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255])[2]


def families(src):
    """type -> family, and family -> colour, from the tables the theme and the wordmarks are made of."""
    py = open(os.path.join(src, "tools/wordmarks/plugins.py"), encoding="utf-8").read()
    colour = {m[1]: int(m[3], 16) for m in re.finditer(r"'(\w+)': \('(k\w+)', 0x([0-9A-Fa-f]{6}), '", py)}
    of = {m[1]: m[2] for m in re.finditer(r"'(gl\.\w+)': \('(\w+)', '", py) if m[2] in colour}
    groups = dict(re.findall(r"'(\w+)': '(\w+)'", py[py.index("MINI_FAMILY = {"):py.index("MINI_FAMILIES = {")]))
    of.update({m[1]: groups[m[2]] for m in re.finditer(r"'(gl\.mini\w+)': \('[^']*', '(\w+)', '", py)})
    return of, colour


def rows(path, n):
    out = []
    for line in open(path, encoding="utf-8"):
        if line.strip() and not line.startswith("#"):
            f = line.rstrip("\n").split("\t")
            if len(f) < n:
                sys.exit("%s: a row needs %d fields: %r" % (path, n, line))
            out.append(f)
    return out


def allowed(src):
    """(type, kind) -> colours (None: any), from tests/colour_allow.tsv."""
    out = {}
    for t, kind, colours, reason in (f[:4] for f in rows(os.path.join(src, "tests/colour_allow.tsv"), 4)):
        if len(reason.strip()) < 10:
            sys.exit("colour_allow.tsv: %s %s has no reason" % (t, kind))
        out[(t, kind)] = None if colours == "any" else [int(c, 16) for c in colours.split()]
    return out


def judge(pg, family, colour, allow, errors, seen):
    """One page: (hues, titles, edges) as lists of what was found."""
    t = pg["type"]
    base = hue(colour[family])
    boxes = []
    for b, what in pg["K"]:
        kind, _, n = what.rpartition(" ")
        kind, n = (kind, int(n)) if kind and n.isdigit() else (what, 0)
        ok = FREE.get(kind)
        if ok is None:
            if (t, kind) not in allow:
                errors.add("%s marks a '%s', which tests/colour_allow.tsv does not list for it" % (t, kind))
                continue
            ok = PARTNER[family] if kind == "partner" else allow[(t, kind)]
            if n and ok is not None:
                if n > len(ok):
                    errors.add("%s marks '%s', and tests/colour_allow.tsv lists only %d" % (t, what, len(ok)))
                    continue
                ok = [ok[n - 1]]
        boxes.append((b, what, ok))
    red = {b: False for b, what, _ in boxes if what == "mute"}
    extra, titles, edges = [], [], []
    for kind, b, (area, rgb, alpha) in pg["S"]:
        area, alpha = float(area), float(alpha)
        _, c, h = lch([int(rgb[i:i + 2], 16) for i in (0, 2, 4)])
        if c * alpha >= FAINT_RED and hue_dist(h, hue(FREE["mute"][0])) <= MARK_HUE:
            for box in red:
                if inside(b, box):
                    red[box] = True
        if c * alpha < MIN_CHROMA:
            continue
        own = False
        for box, what, ok in boxes:
            if not inside(b, box):
                continue
            if ok is None or any(hue_dist(h, hue(o)) <= MARK_HUE for o in ok):
                own = True
                seen[t].add(what)
            elif what == "mute":
                errors.add("%s marks 'mute' on %s: it is for red alone" % (t, hue_name(h)))
        if own:
            continue
        a = area * alpha * (0.35 if kind == "glyph" else 1)  # a letter covers about a third of its box
        w = where(pg, kind, b)
        if hue_dist(h, base) > SAME_HUE:
            g = min(extra, key=lambda g: hue_dist(g[0], h), default=None)
            if g is None or hue_dist(g[0], h) > SAME_HUE:
                g = [h, 0.0, collections.Counter()]
                extra.append(g)
            g[1] += a
            g[2][w] += a
        if w == "text" and a >= 2:
            titles.append((b, rgb))
        elif w == "card edge" and a >= MIN_AREA:
            edges.append((b, rgb))
    if not all(red.values()):
        errors.add("%s marks 'mute' where nothing is red (page '%s'): only what shows a muted state may have the mark" % (t, pg["state"]))
    return [g for g in extra if g[1] >= MIN_AREA], titles, edges


def main(argv):
    src, todo, write, expect, logs = argv[0], None, None, None, []
    it = iter(argv[1:])
    for a in it:
        if a == "--todo":
            todo = next(it)
        elif a == "--write-todo":
            write = next(it)
        elif a == "--expect":
            expect = (next(it), int(next(it).split("/")[1]))
        else:
            logs.append(a)
    of, colour = families(src)
    allow = allowed(src)
    errors, seen = set(), collections.defaultdict(set)
    worst, note = {}, {}
    n = 0
    for pg in pages(logs):
        t = pg["type"]
        n += 1
        if expect and pg["theme"] != expect[0]:
            errors.add("%s was drawn in %s, not %s" % (t, pg["theme"], expect[0]))
        if t not in of:
            errors.add("%s has no family (tools/wordmarks/plugins.py)" % t)
            continue
        ex, ti, ed = judge(pg, of[t], colour, allow, errors, seen)
        got = (len(ex), len(ti), len(ed))
        old = worst.get(t, (0, 0, 0))
        worst[t] = tuple(max(x, y) for x, y in zip(old, got))
        if len(ex) > old[0] or t not in note:
            note[t] = "%s page '%s', %s: %s" % (t, pg["state"], pg["theme"], ", ".join("%s (%s)" % (hue_name(g[0]), g[2].most_common(1)[0][0]) for g in ex) or "none")
    if expect and len(worst) < len(of) // expect[1]:
        errors.add("only %d of about %d editors are in the log" % (len(worst), len(of) // expect[1]))
    if not n:
        errors.add("no page in the logs")
    # a colour the user kept must be there: every number of a listed set
    for (t, kind), cols in allow.items():
        if t in worst and cols and kind == "macro":
            for i in range(1, len(cols) + 1):
                if "%s %d" % (kind, i) not in seen[t]:
                    errors.add("%s: %s %d does not show its colour (%06X)" % (t, kind, i, cols[i - 1]))
    limit = {f[0]: tuple(int(x) for x in f[1:4]) for f in rows(todo, 4)} if todo else {}
    down = 0
    for t in sorted(worst):
        lim = limit.get(t, (0, 0, 0))
        if any(g > m for g, m in zip(worst[t], lim)):
            errors.add("%s: %d other hues, %d coloured titles, %d coloured edges; allowed %d, %d, %d. Most hues: %s" % ((t,) + worst[t] + lim + (note[t],)))
        elif worst[t] != lim:
            down += 1
            print("lower the row: %s\t%d\t%d\t%d" % ((t,) + worst[t]))
    if write:
        with open(write, "w", encoding="utf-8") as f:
            for t in sorted(worst):
                if worst[t] != (0, 0, 0):
                    f.write("%s\t%d\t%d\t%d\n" % ((t,) + worst[t]))
    for e in sorted(errors):
        print("NOT OK " + e)
    print("%d plugins, %d pages: %d follow the colour rule, %d problems, %d rows to lower" %
          (len(worst), n, sum(1 for v in worst.values() if v == (0, 0, 0)), len(errors), down))
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
