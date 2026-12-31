#!/usr/bin/env python3
"""K-583: clean margins on Plasma's pages (the layout list of 12-22).

Opens Plasma's pages (hidden, own settings, 200 percent, Dark and Light), finds words in the text list of --align-audit and
measures the drawn frame round them:
  - a control in a card's head stands at least 8 px (at 100 percent) under the card's top edge, and "More..." ends where the
    controls under it end;
  - a tick box is on the middle of its words' capitals, and the words in the shape buttons are in the middle of the button;
  - the Arpeggiator page's switch is named Playing, is as tall as the page tabs and "Edit every pattern" beside it;
  - a card's title starts where the names under it start;
  - on Key and touch, the Sequence row's words and controls stand apart, and the cards end at the page's right edge;
  - on the Play page the Arpeggiator's card has one switch, 22 px high and at least 7 px above the graph, its four dials have
    one face and the pictures of the orders stand in the middle of their buttons;
  - the Back button's arrow is clear of its word in German;
  - on the Synth page the chosen layer's and LFO's cards have a tinted title row and no lit outline.

    k583_plasma_margins_app.py <gridline-app> <out dir>
"""
import json
import os
import shutil
import subprocess
import sys

S = 2  # the scale of the pictures


def shoot(app, out, page, look, lang="en"):
    d = "%s/%s_%s_%s" % (out, page.replace(":", "_"), look, lang)
    for sub in ("/cfg/gridline", "/home", "/none"):
        os.makedirs(d + sub)
    json.dump({"format": "gridline-settings", "values": {"theme.mode": look, "ui.layoutChosen": True, "ui.layout": "studio"}}, open(d + "/cfg/gridline/settings.json", "w"))
    e = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_LANG=lang, HOME=d + "/home",
             GRIDLINE_CONFIG_HOME=d + "/cfg", GRIDLINE_CACHE_DIR=d + "/cache", GL_PLASMA_SERUM_ROOTS=d + "/none", GL_PLASMA_VIEW=page)
    r = subprocess.run([app, "--plugin", "gl.plasma", "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "3200x2200", "--ui-scale", "2",
                        "--frames", "60", "--screenshot", d + "/s.ppm", "--align-audit", d + "/a.tsv"], env=e, capture_output=True, text=True, timeout=300, errors="replace")
    if r.returncode or not os.path.exists(d + "/s.ppm"):
        raise SystemExit("%s %s: the app failed (%d)" % (page, look, r.returncode))
    data = open(d + "/s.ppm", "rb").read()
    os.remove(d + "/s.ppm")
    head = data.split(b"\n", 3)
    w = int(head[1].split()[0])
    p = head[3]
    rows = [l.rstrip("\n").split("\t") for l in open(d + "/a.tsv.texts.tsv", encoding="utf-8", errors="replace")]
    rows = [([float(v) * S for v in l[1:5]], l[-1]) for l in rows if len(l) > 8 and l[1][:1].isdigit() and "Plasma" in l[0]]

    def px(x, y):
        i = (int(y) * w + int(x)) * 3
        return tuple(p[i : i + 3])

    def find(word, k=0, tall=0):
        at = sorted((b for b, t in rows if t == word and b[3] >= tall * S), key=lambda b: (b[1] // 16, b[0]))
        return at[k] if len(at) > k else None

    return px, find


def far(a, b):
    return max(abs(i - j) for i, j in zip(a, b))


def run(px, x, y, dx, dy, tol=5, most=1600):
    """How many pixels keep the colour of the first one, from (x, y) along (dx, dy)."""
    c, n = px(x, y), 0
    while n < most and far(px(x + dx * n, y + dy * n), c) <= tol:
        n += 1
    return n


def body(px, at):
    """The top and bottom of the control a word stands in, measured just left of the word."""
    x, y = at[0] - 5, at[1] + at[3] / 2
    return y - run(px, x, y, 0, -1), y + run(px, x, y, 0, 1)


def ink(px, at, letters):
    """The top and bottom row of the first letters of a word."""
    x0, x1 = int(at[0]), int(at[0] + letters)
    ground = px(at[0] - 3, at[1] + at[3] / 2)
    ys = [y for y in range(int(at[1]) - 4, int(at[1] + at[3]) + 6) if any(far(px(x, y), ground) > 60 for x in range(x0, x1))]
    return ys[0], ys[-1] + 1


def main():
    app, out = sys.argv[1:3]
    shutil.rmtree(out, ignore_errors=True)
    bad, n = [], [0]

    def check(ok, what):
        n[0] += 1
        print(("ok    " if ok else "BAD   ") + what)
        if not ok:
            bad.append(what)

    for look in ("dark", "light"):
        # ---- Root and Texture, Filters: the head's controls
        for page, words in (("open:root", ("More...", "Off")), ("open:filter1", ("Off",))):
            px, find = shoot(app, out, page, look)
            for word in words:
                at = find(word, 0, 11)
                top, _ = body(px, at)
                x = at[0] - 5
                if word == "Off":  # the chosen half lies in the pair's track
                    top -= 4 + run(px, x, top - 4, 0, -1)
                y = top - 4  # past the control's edge line: the card
                gap = run(px, x, y, 0, -1) + 4
                check(gap >= 8 * S - 2, "%s %s: '%s' stands %.1f px under the card's edge (at least 8)" % (page, look, word, gap / S))
            if page == "open:root":
                more, sends = find("More...", 0, 11), find("Sends...", 0, 11)
                ends = []
                for at in (more, sends):
                    y = at[1] + at[3] / 2
                    ends.append(at[0] + at[2] + 6 + run(px, at[0] + at[2] + 6, y, 1, 0))
                check(abs(ends[0] - ends[1]) <= 1, "%s %s: 'More...' ends at %.1f, 'Sends...' under it at %.1f" % (page, look, ends[0] / S, ends[1] / S))
        # ---- Arpeggiator
        px, find = shoot(app, out, "arp", look)
        tabs, edit = find("Phrases", 0, 14), find("Editeverypattern")
        chip = find("Playing", 0, 14) or find("On", 0, 11)
        check(find("Playing", 0, 14) is not None, "arp %s: the switch is named Playing, as on the Phrases page" % look)
        t0 = body(px, tabs)
        for name, at in (("Edit every pattern", edit), ("the switch", chip)):
            if at:
                t1 = body(px, at)
                check(abs(t0[0] - t1[0]) <= 1 and abs(t0[1] - t1[1]) <= 1, "arp %s: %s from %.1f to %.1f, the page tabs from %.1f to %.1f" % (look, name, t1[0] / S, t1[1] / S, t0[0] / S, t0[1] / S))
        for word in ("Shapethevelocity", "Startagainoneachrestart", "Oneachnewkey", "Onthefirstkeyonly", "Rollthechancebeforetherepeats"):
            at = find(word)
            a, b = ink(px, at, 10)
            mid = (a + b) / 2
            # the box: left of the words, the well inside its edge
            bx = at[0] - 5 * S - 5 * S
            y0, y1 = mid - run(px, bx, mid, 0, -1), mid + run(px, bx, mid, 0, 1)
            check(abs((y0 + y1) / 2 - mid) <= 1.5, "arp %s: '%s' is %.2f px off its box's middle" % (look, word, (mid - (y0 + y1) / 2) / S))
        for title, under in (("Climb", "Direction"), ("Patterns", "Switchon")):
            a, b = find(title), find(under)
            check(abs(a[0] - b[0]) <= 1, "arp %s: '%s' starts at %.1f, '%s' under it at %.1f" % (look, title, a[0] / S, under, b[0] / S))
        # ---- Key and touch
        px, find = shoot(app, out, "keys", look)
        a, b = find("Sequence"), find("Steps")
        if not b:  # the text list joins words that touch
            check(False, "keys %s: 'Steps' touches its field" % look)
        else:
            check(b[0] - a[0] - a[2] >= 8 * S, "keys %s: %.1f px between 'Sequence' and 'Steps' (at least 8)" % (look, (b[0] - a[0] - a[2]) / S))
            x0 = b[0] + b[2] + 2
            gap = run(px, x0, b[1] + b[3] / 2, 1, 0) + 2
            check(gap >= 5 * S, "keys %s: %.1f px between 'Steps' and its field (at least 5)" % (look, gap / S))
        at = find("Voicemod2")
        gap = run(px, at[0] - 3, at[1] + at[3] / 2, -1, 0) + 3
        check(gap >= 7 * S, "keys %s: %.1f px beside 'Voice mod 2' in its button (at least 7)" % (look, gap / S))
        # ---- Key zones: both bars of a layer over the whole track, their names on the bars' middle
        px, find = shoot(app, out, "zones", look)
        offs = [b for b in (find("Off", i, 11) for i in range(40)) if b]

        def switches(*names):
            """Where the switches start that stand beside these names (every row of the name)."""
            xs = []
            for at in (b for name in names for b in (find(name, i) for i in range(12)) if b):
                mid = at[1] + at[3] / 2
                xs += sorted(b[0] for b in offs if b[0] > at[0] and abs(b[1] + b[3] / 2 - mid) <= 6 * S)[:1]
            return xs

        for what, xs, want in (("switches in the heads", switches("Layer1", "Layer2", "Layer3", "Texture"), 4),
                               ("switches of the rows", switches("Foldintozone", "Keepfeeding"), 7)):
            check(len(xs) == want and max(xs) - min(xs) <= 1, "zones %s: the %d %s start at %s (one column)" % (look, want, what, ", ".join("%.1f" % (x / S) for x in xs)))
        k, v = find("C-2toG8"), find("0to127")
        dx = (v[0] + v[2] / 2) - (k[0] + k[2] / 2)
        check(abs(dx) <= 2, "zones %s: the velocity bar's middle is %.1f px off the key bar's (both span the track)" % (look, dx / S))
        for name, bar in (("Keys", k), ("Velocity", v)):
            at = find(name)
            a, b = ink(px, at, 9 * S)  # its capital: both words have a letter that goes below the line
            dy = (a + b) / 2 - (bar[1] + bar[3] / 2)
            check(abs(dy) <= 1.5 * S, "zones %s: '%s' is %.1f px off its bar's middle" % (look, name, dy / S))
        # ---- the Play page: one switch on the Arpeggiator's card at the size rule's 22 px, clear of the graph, the four dials
        #      with one face (the caps are the same under their middle)
        px, find = shoot(app, out, "play", look)
        title, other = find("Arpeggiatorplaysheldnotesoneatatime"), find("Phrasesonekeyplaysawholepattern")
        mid = title[1] + title[3] / 2
        offs = [b for b in (find("Off", i) for i in range(12)) if b and abs(b[1] + b[3] / 2 - mid) <= 6 * S and b[0] < other[0] - 120 * S]
        check(len(offs) == 1 and offs[0][0] < title[0], "play %s: %d switches on the Arpeggiator's title row (one, before the name)" % (look, len(offs)))
        top, bot = body(px, offs[0])
        check(15 * S <= bot - top <= 18 * S, "play %s: the switch's chosen half is %.1f px tall (a 22 px switch has 16.5)" % (look, (bot - top) / S))
        x, y = offs[0][0], bot + 6 * S  # on the card's face, between the switch and the graph
        gap = run(px, x, y, 0, -1) + run(px, x, y, 0, 1)
        check(gap >= 7 * S - 1, "play %s: %.1f px between the switch and the graph (at least 7)" % (look, gap / S))
        hold = find("Hold")
        word = [b for b in (find("Off", i) for i in range(12)) if b and abs(b[0] + b[2] / 2 - hold[0] - hold[2] / 2) < 6 * S and 0 < hold[1] - b[1] < 40 * S][0]
        top, bot = body(px, word)
        check(21 * S <= bot - top + 2 * S <= 23 * S, "play %s: Hold's button is %.1f px high (22)" % (look, (bot - top) / S + 2))
        # the order buttons: the picture's ink in the middle of its button
        for word in ("Up", "Down", "Bothways", "Asplayed", "Random"):
            at = find(word)
            y = at[1] + at[3] / 2
            x0, x1 = at[0] - 4 - run(px, at[0] - 4, y, -1, 0), at[0] + at[2] + 4 + run(px, at[0] + at[2] + 4, y, 1, 0)
            face, top = px(at[0] - 4, y), int(at[1] - 16 * S)
            cols = [x for x in range(int(x0) + 6, int(x1) - 6) if any(far(px(x, yy), face) > 40 for yy in range(top, int(at[1]) - 2))]
            off = (cols[0] + cols[-1] + 1) / 2 - (x0 + x1 + 1) / 2
            check(abs(off) <= 1, "play %s: the picture of '%s' is %.2f px off its button's middle" % (look, word, off / S))
        caps = []
        for word in ("Rate", "Octaves", "Length", "Swing"):
            at = [b for b in (find(word, i) for i in range(4)) if b and b[1] > mid][0]
            caps.append([px(at[0] + at[2] / 2, at[1] + at[3] / 2 - y * S) for y in (16, 20)])
        off = max(far(a, b) for one in caps for a, b in zip(one, caps[0]))
        check(off <= 3, "play %s: the Arpeggiator's four dials have one face (they differ by %d of 255)" % (look, off))
        # ---- a page's Back button is as wide as its arrow and its word need, in a language with a longer word too
        px, find = shoot(app, out, "routing", look, "de")
        at = find("Zurück")
        gap = run(px, at[0] - 2, at[1] + at[3] / 2 - 7 * S, -1, 0) + 2  # (above the arrow, out to the button's left edge)
        check(gap >= 14 * S, "routing %s: %.1f px from the Back button's edge to 'Zurück', the arrow needs 14" % (look, gap / S))
        # ---- the LFO page
        px, find = shoot(app, out, "lfo0", look)
        for word in ("Back", "Smooth", "Square", "Random"):
            at = find(word)
            top, bot = body(px, at)
            a, b = ink(px, at, 9)
            check(abs((a + b) / 2 - (top + bot) / 2) <= 2, "lfo %s: '%s' is %.2f px off the middle of its button" % (look, word, ((a + b) / 2 - (top + bot) / 2) / S))
        for word in ("Moreshapes", "Edit"):
            top, bot = body(px, find(word))
            check(20 * S <= bot - top <= 30 * S, "lfo %s: '%s' has a button's face (%.1f px tall)" % (look, word, (bot - top) / S))
        # ---- the Synth page's chosen cards
        px, find = shoot(app, out, "layer1", look)
        warm = lambda c: c[0] - c[2]
        for word in ("Layer1", "LFO1"):
            at = find(word)
            y = at[1] + at[3] / 2
            check(warm(px(at[0] - 3, y)) > 12, "synth %s: %s's title row has the tint" % (look, word))
            x0 = at[0] - 3
            while warm(px(x0, y + 40 * S)) < 12 and x0 > at[0] - 60 * S:  # below the row, out through the card's left edge
                x0 -= 1
            check(x0 <= at[0] - 60 * S, "synth %s: no lit outline round %s's card" % (look, word))
    print("%d checks, %d findings" % (n[0], len(bad)))
    return 1 if bad or not n[0] else 0


sys.exit(main())
