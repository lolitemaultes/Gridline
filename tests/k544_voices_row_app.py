#!/usr/bin/env python3
"""Gridline: K-544, the Voices card of the channel window's Misc page keeps the Poly | Mono bar and Porta in one row.

The bar came with Porta on a second row, which made the card and with it most channel windows 32 px taller. On every
built-in instrument's page (each at its own window width), in all six languages: one row, inside the card, 8 px apart; the card no
taller than its header, its knobs and that row; the page as tall in every language.

  python3 -I k544_voices_row_app.py <gridline-app> <song.gridline.json> <out dir>
"""
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
LANGS = ("en", "de", "es", "fr", "ja", "pt_BR")
fails = []


def ok(cond, name):
    print(("ok - " if cond else "not ok - ") + name, flush=True)
    if not cond:
        fails.append(name)


def run(tag, lines, lang):
    d = os.path.join(OUT, tag)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, "gridline"))
    song, script = os.path.join(d, "song.gridline.json"), os.path.join(d, "keys.txt")
    shutil.copy(SONG, song)
    with open(os.path.join(d, "gridline", "settings.json"), "w", encoding="utf-8") as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "studio"}}\n')
    with open(script, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_QUIET_WINDOWS="1", GRIDLINE_CONFIG_HOME=d, HOME=d)
    r = subprocess.run([APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--no-draw", "--fixed-dt", "16", "--size", "1440x900", "--frames", "100000",
                        "--lang", lang, "--dev-input", script], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=600, check=False)
    out = r.stdout.decode("utf-8", "replace")
    with open(os.path.join(d, "out.log"), "w", encoding="utf-8") as f:
        f.write(out)
    return out


texts = {}  # language: the texts on the pages
heights = {}  # page kind: its height in English
types = [t for t in re.findall(r"^plugwin type gen (\S+)$", run("types", ["4 plugwin types", "6 quit discard"], "en"), re.M) if t != "gl.sampler"]
ok(len(types) > 50, "the built-in instruments are listed (%d)" % len(types))
for lang in LANGS:
    lines, f = [], 10
    for t in types:
        lines += ["%d plugwin inst 0 %s" % (f, t), "%d plugwin tab 1" % (f + 2), "%d plugwin miscgeo" % (f + 8)]
        f += 12
    out = run(lang, lines + ["%d quit discard" % f], lang)
    pages, bad = 0, []
    texts[lang] = set(re.findall(r'^miscgeo text .* "(.*)"$', out, re.M))
    if lang != "en":
        ok(len(texts[lang] - texts["en"]) >= 3, "%s: the pages are in that language" % lang)
    for page in out.split("miscgeo begin ")[1:]:
        kind = page.split(None, 1)[0]
        boxes = lambda what: [tuple(float(v) for v in m) for m in re.findall(r"^miscgeo %s ([-\d.]+) ([-\d.]+) ([-\d.]+) ([-\d.]+)" % what, page, re.M)]
        cards, segs = boxes("card"), [tuple(float(v) for v in m) for m in re.findall(r'^miscgeo item list ([-\d.]+) ([-\d.]+) ([-\d.]+) ([-\d.]+) "##seg"', page, re.M)][:2]
        if len(cards) < 3 or len(segs) < 2:
            bad.append("%s: no bar" % kind)
            continue
        pages += 1
        x0, y0, x1, y1 = cards[2]
        mid = (segs[0][1] + segs[0][3]) / 2
        # Porta: the first button of the card
        inside = [b for b in boxes("item button") if x0 <= b[0] and b[2] <= x1 and y0 <= b[1] and b[3] <= y1]
        if len(inside) != 1:
            bad.append("%s: %d buttons in the card" % (kind, len(inside)))
            continue
        porta = inside[0]
        # (a card is as tall as the tallest of its row: alone, its own content)
        alone = porta[3] - y0 + 16
        tall = max(c[3] for c in cards)
        if tall != heights.setdefault(kind, tall):
            bad.append("%s: the page is %.0f px tall, %.0f in English" % (kind, tall, heights[kind]))
        if abs((porta[1] + porta[3]) / 2 - mid) > 1.0 or porta[0] < segs[1][2] + 2 + 8 or porta[2] > x1 - 15 or alone > 140:
            bad.append("%s (page %.0f px): bar %s, Porta %s, card %s" % (kind, max(c[2] for c in cards), segs, porta, cards[2]))
    ok(pages == len(types) and not bad, "%s: bar and Porta in one row on all %d pages%s" % (lang, pages, "".join("\n    " + b for b in bad[:6]) + ("\n    ... %d in all" % len(bad) if len(bad) > 6 else "")))

print("%d failed" % len(fails))
sys.exit(1 if fails else 0)
