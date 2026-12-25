#!/usr/bin/env python3
# Gridline - K-598 (user 12-22: "over colored UI or not uniformly colored"): the colour map of the plugin editors.
# Reads the logs `GRIDLINE_COLOUR_LOG` writes (src/app/ColourLog.h) and prints what each editor colours and how.
#
#   colour_map.py <gridline-cli> <out folder> <log.tsv>...
#     plugins.tsv   per plugin: hues, their share, what each is on, sections by colour
#     kinds.tsv     per plugin and control kind / section role: the hue used
#     icons.tsv     small shapes drawn in code inside a button (candidates: an icon that is no SVG)
#
# A colour counts as an accent when its OKLCH chroma, after its alpha, is at least 0.05 (the slate greys are under 0.02).
# Accents of one editor closer than 22 degrees of hue count as one. Areas are the drawn ones, before anything covers them.
import collections
import json
import math
import os
import re
import subprocess
import sys

MIN_CHROMA = 0.05
MIN_AREA = 12.0  # px of full opacity: under it no hue is counted
SAME_HUE = 22.0
NAMES = [(20, "pink"), (45, "red"), (88, "orange"), (115, "yellow"), (152, "green"), (205, "teal"), (275, "blue"), (322, "purple"), (361, "pink")]
ROLES = [("envelope", r"\benv|adsr|envelope|attack|contour"), ("LFO", r"\blfo|vibrato|tremolo|wobble"), ("filter", r"filter|cutoff|\bhp\b|\blp\b|low cut|high cut"),
         ("oscillator", r"\bosc|\bdco|\bvco|\bwave\b|oscillator|operator|\bop \d"), ("mixer / output", r"output|\bout\b|mixer|\bmix\b|level|master|\bamp\b"),
         ("effects", r"effect|\bfx\b|chorus|reverb|delay|drive|distort"), ("modulation", r"\bmod|matrix|macro"), ("voice", r"voice|unison|glide|porta|poly"),
         ("sequence", r"arp|seq|step|pattern")]


def lch(rgb):
    c = [(v / 255 / 12.92 if v / 255 <= 0.04045 else ((v / 255 + 0.055) / 1.055) ** 2.4) for v in rgb]
    l, m, s = (0.4122214708 * c[0] + 0.5363325363 * c[1] + 0.0514459929 * c[2], 0.2119034982 * c[0] + 0.6806995451 * c[1] + 0.1073969566 * c[2],
               0.0883024619 * c[0] + 0.2817188376 * c[1] + 0.6299787005 * c[2])
    l, m, s = (max(v, 0) ** (1 / 3) for v in (l, m, s))
    a, b = 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s, 0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s
    return 0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s, math.hypot(a, b), math.degrees(math.atan2(b, a)) % 360


def hue_name(h):
    return next(n for top, n in NAMES if h < top)


def hue_dist(a, b):
    return abs((a - b + 180) % 360 - 180)


def pages(paths):
    cur = None
    for p in paths:
        for line in open(p, encoding="utf-8", errors="replace"):
            f = line.rstrip("\n").split("\t")
            if f[0] == "P":
                if cur:
                    yield cur
                cur = {"type": f[1], "state": f[2], "size": (float(f[3]), float(f[4])), "theme": f[5], "log": p, "S": [], "C": [], "F": [], "T": [], "K": []}
            elif cur and f[0] in "SC":
                cur[f[0]].append((f[1], tuple(map(float, f[2:6])), f[6:]))
            elif cur and f[0] in "FTK":
                cur[f[0]].append((tuple(map(float, f[1:5])), f[5] if len(f) > 5 else ""))
        if cur:
            yield cur
        cur = None


def inside(box, x, y, tol=2):
    return box[0] - tol <= x <= box[0] + box[2] + tol and box[1] - tol <= y <= box[1] + box[3] + tol


def where(pg, kind, b):
    """What a shape is on."""
    x, y = b[0] + b[2] / 2, b[1] + b[3] / 2
    hit = min((c for c in pg["C"] if inside(c[1], x, y) and b[2] <= c[1][2] + 12 and b[3] <= c[1][3] + 12), key=lambda c: c[1][2] * c[1][3], default=None)
    if kind == "glyph":
        return "text in a control" if hit else "text"
    if kind == "image":
        return "icon"
    if hit:
        return {"knob": "knob arc", "slider": "slider fill", "field": "field", "pad": "pad"}.get(hit[0], "lit switch")
    if b[3] <= 4 and b[2] >= 40 or b[2] <= 4 and b[3] >= 40:
        return "card edge"
    if b[2] <= 12 and b[3] <= 12 and 0.6 < b[2] / max(b[3], 0.1) < 1.7:
        return "dot"
    return "graph"


def caption(pg, b):
    """The caption of the section a shape is in: the top text of the smallest panel around it."""
    x, y = b[0] + b[2] / 2, b[1] + b[3] / 2
    W, H = pg["size"]
    for f in sorted((f[0] for f in pg["F"] if inside(f[0], x, y) and f[0][2] * f[0][3] < 0.8 * W * H and f[0][3] > 40), key=lambda f: f[2] * f[3]):
        t = [t for t in pg["T"] if inside(f, t[0][0], t[0][1], 0) and t[0][1] < f[1] + 26 and t[1].strip()]
        if t:
            return min(t, key=lambda t: (round(t[0][1] / 6), t[0][0]))[1].strip()
    return ""


def main():
    cli, out, logs = sys.argv[1], sys.argv[2], sys.argv[3:]
    cat = json.loads(subprocess.run([cli, "plugin-params"], capture_output=True, text=True, check=True).stdout)
    cat = cat if isinstance(cat, list) else cat["plugins"]
    name = {p["type"]: p["name"] for p in cat}
    use, sect, code_icons = collections.defaultdict(lambda: collections.defaultdict(float)), collections.defaultdict(lambda: collections.defaultdict(float)), collections.Counter()
    npages, colours, total = collections.Counter(), collections.defaultdict(collections.Counter), collections.Counter()
    for pg in pages(logs):
        t = pg["type"]
        npages[t] += 1
        total[t] += pg["size"][0] * pg["size"][1]
        for kind, b, (area, rgb, alpha) in pg["S"]:
            area, alpha = float(area), float(alpha)
            v = [int(rgb[i:i + 2], 16) for i in (0, 2, 4)]
            L, c, h = lch(v)
            w = where(pg, kind, b) if kind != "glyph" or c * alpha >= MIN_CHROMA else "text"
            if kind in ("solid", "line") and w == "lit switch" and 4 <= b[2] <= 16 and 4 <= b[3] <= 16 and alpha > 0.3:
                code_icons[t] += 1
            if c * alpha < MIN_CHROMA:
                continue
            a = area * alpha * (0.35 if kind == "glyph" else 1)  # a letter covers about a third of its box
            use[t][(h, w)] += a
            colours[t][(pg["theme"], rgb)] += a
            if w not in ("text", "icon"):
                sect[t][(h, w, caption(pg, b))] += a
    os.makedirs(out, exist_ok=True)
    rows, krows = [], []
    for t in sorted(npages):
        groups = []  # [hue, area, {what: area}]
        for (h, w), a in sorted(use[t].items(), key=lambda kv: -kv[1]):
            g = min(groups, key=lambda g: hue_dist(g[0], h), default=None)
            if g is None or hue_dist(g[0], h) > SAME_HUE:
                g = [h, 0.0, collections.Counter()]
                groups.append(g)
            g[1] += a
            g[2][w] += a
        groups = sorted((g for g in groups if g[1] >= MIN_AREA * npages[t]), key=lambda g: -g[1])
        of = lambda h: min(range(len(groups)), key=lambda i: hue_dist(groups[i][0], h)) if groups else -1
        by = collections.defaultdict(collections.Counter)
        kinds = collections.defaultdict(collections.Counter)
        for (h, w, cap), a in sect[t].items():
            if not groups or hue_dist(groups[of(h)][0], h) > SAME_HUE:
                continue
            n = hue_name(groups[of(h)][0])
            if cap:
                by[cap][n] += a
            role = next((r for r, rx in ROLES if re.search(rx, cap, re.I)), "")
            if role:
                kinds["section: " + role][n] += a
            kinds[w][n] += a
        seen = collections.Counter()
        parts = []
        for g in groups:
            n = hue_name(g[0])
            seen[n] += 1
            parts.append("%s%s %.0f%% (%s)" % (n, "" if seen[n] == 1 else " " + str(seen[n]), 100 * g[1] / sum(x[1] for x in groups), ", ".join(w for w, _ in g[2].most_common(4))))
        secs = "; ".join("%s=%s" % (c, m.most_common(1)[0][0]) for c, m in list(by.items())[:24])
        nsec = len({m.most_common(1)[0][0] for m in by.values()})
        acc = sum(g[1] for g in groups) / max(total[t], 1)
        rows.append((len(groups), nsec, acc, name.get(t, t), npages[t], " | ".join(parts), secs, t))
        for k, m in kinds.items():
            krows.append((k, name.get(t, t), ", ".join("%s %.0f%%" % (n, 100 * a / sum(m.values())) for n, a in m.most_common(6))))
    rows.sort(key=lambda r: (-r[1], -r[0], -r[2]))
    with open(os.path.join(out, "plugins.tsv"), "w", encoding="utf-8") as f:
        f.write("plugin\thues\tsection hues\taccent area %\tpages\thues and what they are on\tsections\ttype\n")
        for r in rows:
            f.write("%s\t%d\t%d\t%.1f\t%d\t%s\t%s\t%s\n" % (r[3], r[0], r[1], 100 * r[2], r[4], r[5], r[6], r[7]))
    with open(os.path.join(out, "kinds.tsv"), "w", encoding="utf-8") as f:
        f.write("control or section\tplugin\thues\n")
        for r in sorted(krows):
            f.write("\t".join(r) + "\n")
    with open(os.path.join(out, "icons.tsv"), "w", encoding="utf-8") as f:
        for t, n in code_icons.most_common():
            f.write("%s\t%d\n" % (name.get(t, t), n))
    print("%d plugins, %d pages; hues per plugin: %s" % (len(rows), sum(npages.values()), dict(sorted(collections.Counter(r[0] for r in rows).items()))))


if __name__ == "__main__":
    main()
