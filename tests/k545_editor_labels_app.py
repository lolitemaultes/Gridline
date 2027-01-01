#!/usr/bin/env python3
# Gridline - K-545k: every text a finished plugin editor asks for is in the translation template and in each of the five
# catalogues. The editor is opened and the texts it hands to i18n::tr are recorded (GRIDLINE_DEV_I18N_TRACE); what the
# app without an editor asks for is left out. The template once lacked the labels of two editor kits and all parameter
# names, so nobody could translate them. An editor joins FINISHED when its batch lands. The same editors, and those in
# FIT_TOO (words they share with a finished one, or texts cut there before), are drawn in each language: no text cut by its clip or to an ellipsis,
# and no two controls beside each other that differ in English but share one name in the language.
# The work is split by editor: part i of n checks its own editors against the template and all catalogues, the parts together
# every editor once (each part makes sure of that itself).
#   python3 -I k545_editor_labels_app.py <gridline-app> <source folder> <out dir> [<i>/<n>]
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

app, src, out = sys.argv[1], sys.argv[2], os.path.abspath(sys.argv[3])
PART, PARTS = map(int, sys.argv[4].split("/")) if len(sys.argv) > 4 else (0, 1)
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(src, "tools"))
import i18n_extract  # noqa: E402

# Terrace's route list: LFO 1 to the high band's depth (its Brazilian Portuguese name was cut), and the longest target names
# beside every width of source name. A route is three parameters from 112 on: source, target, amount.
ROUTE = (112, 1, 113, 25, 114, 0.5)
ROUTES = (112, 4, 113, 18, 114, 0.5, 115, 3, 116, 20, 117, -1, 118, 1, 119, 19, 120, 0.5, 121, 2, 122, 10, 123, 1)
# editor -> the settings it is opened with, one run each: (parameter, value, ...), the English name of a page tab to click,
# or a page the editor opens on (NAME=value in the environment)
FINISHED = {"gl.delay": [None], "gl.scope": [(0, v) for v in range(6)],
            "gl.multidelay": [None, (197, 0)], "gl.spread": [None, (12, 0)],
            "gl.dcosynth": [None, (171, 1), "Ensemble", "EQ", "Delay", "Reverb"],
            "gl.bankeq": [None], "gl.convolver": [None], "gl.terrace": [None, ROUTE, ROUTES], "gl.twinstring": [None],
            "gl.matrixfm": ["GL_MATRIXFM_TAB=%d" % tab for tab in (0, 1, 7, 10)]}
FIT_TOO = {"gl.limiter": [None, (19, 1)], "gl.drawneq": [None], "gl.octafilter": [None], "gl.stereo": [None], "gl.gms": [None], "gl.stepbass": [None]}


def parts(count):
    """The editors of each part: the one with the most settings first, each to the part with the least so far."""
    runs = {**FINISHED, **FIT_TOO}
    got = [[] for _ in range(count)]
    for p in sorted(runs, key=lambda p: -len(runs[p])):
        min(got, key=lambda part: sum(len(runs[q]) for q in part)).append(p)
    if sorted(p for part in got for p in part) != sorted(runs) or len(runs) != len(FINISHED) + len(FIT_TOO):
        sys.exit("the parts together are not every editor once")
    return got


ALL = sum(len(runs) for runs in {**FINISHED, **FIT_TOO}.values())
MINE = parts(PARTS)[PART]
FINISHED, FIT_TOO = ({p: runs for p, runs in d.items() if p in MINE} for d in (FINISHED, FIT_TOO))
if not FINISHED:
    sys.exit("part %d of %d has no finished editor to check" % (PART, PARTS))
TABS = {}  # (plugin, English name of a page tab) -> where it stands (found in the first English drawing)
OWNERS = {}  # (language, plugin, setting) -> the mixer track or channel its window's title names (a person's own word)
FIELDS = {}  # (language, plugin, setting) -> its fields: (name, room to the longest value, value to arrow (under 0: none))
ROOM = 6  # design px between a field's name and the longest value it can show
ARROW = 5  # design px between a field's value and its drop-down arrow
NEAR = 150  # px between two texts of one card
LANGS = ("de", "es", "fr", "ja", "pt_BR")
shutil.rmtree(out, ignore_errors=True)


def way_in(setting, plugin, d, measure=False):
    """The arguments that bring an editor to this setting."""
    clicks, args = "", []
    if isinstance(setting, tuple):
        for i in range(0, len(setting), 2):
            args += ["--param", str(setting[i]), str(setting[i + 1])]
    elif setting and "=" not in setting:
        x, y = TABS[(plugin, setting)]  # (a tab stands at the same place in every language)
        clicks = "8 move %.0f %.0f\n10 down 0\n11 up 0\n13 move 5 5\n" % (x, y)
    with open(os.path.join(d, "clicks.txt"), "w") as f:
        f.write(clicks + ("20 togglelog fields\n" if measure else ""))
    return args + ["--dev-input", os.path.join(d, "clicks.txt")]


def named(setting):
    return "" if not setting else "_" + "_".join(map(str, setting)) if isinstance(setting, tuple) else "_" + setting


def page(setting):
    """The environment that opens an editor on this page."""
    return dict([setting.split("=")]) if isinstance(setting, str) and "=" in setting else {}


def drawn_texts(job):
    """The texts the editor draws in one language: (x, y, clipped, text) of each (None: it did not draw)."""
    lang, plugin, setting = job
    d = os.path.join(out, "fit_%s_%s" % (lang, plugin) + named(setting))
    os.makedirs(os.path.join(d, "home"), exist_ok=True)
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_LANG=lang,
               GRIDLINE_AUDIT_NOMARK="1", GRIDLINE_CONFIG_HOME=d, HOME=os.path.join(d, "home"), **page(setting))
    args = [app, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--frames", "24", "--size", "1920x1200",
            "--plugin", plugin, "--align-audit", os.path.join(d, "a.tsv"), "--screenshot", os.path.join(d, "a.ppm")]
    args += way_in(setting, plugin, d, True)
    done = subprocess.run(args, env=env, capture_output=True, text=True, timeout=300)
    FIELDS[job] = [(n, float(room), float(arrow)) for n, room, arrow in
                   re.findall(r'^  field \S+ "(.*)" (-?[\d.]+) (-?[\d.]+)$', done.stdout + done.stderr, re.M)]
    if os.path.exists(os.path.join(d, "a.ppm")):
        os.remove(os.path.join(d, "a.ppm"))
    path = os.path.join(d, "a.tsv.texts.tsv")
    if not os.path.exists(path):
        return None
    with open(path, encoding="utf-8", errors="replace") as f:
        rows = [line.rstrip("\n").split("\t") for line in f if re.search("###(fxeditor|chan)", line)]
    title = rows[0][0].split("###")[0].split("  \u00b7  ") if rows else []
    OWNERS[job] = plain(title[1]) if len(title) > 2 else ""
    return [(float(r[1]), float(r[2]), r[6] != "0", r[8]) for r in rows] if rows else None


def plain(text):
    return re.sub(r"\s+", "", text).casefold()  # (the drawn texts are written without their spaces)


def crowd(rows, texts):
    """The most of these texts (letter case aside) that stand near one of them, itself included."""
    at = [(x, y) for x, y, _, t in rows if plain(t) in texts]
    return max((sum(abs(x - u) < NEAR and abs(y - v) < NEAR for u, v in at) for x, y in at), default=0)


def doubled(rows, english, asked, catalogue_):
    """Names that stand for two different English names within one card."""
    names = {}
    for key in asked:
        if catalogue_.get(key):
            names.setdefault(plain(catalogue_[key]), set()).add(plain(key.split("\x04")[-1]))
    return sorted(n for n, keys in names.items() if len(keys) > 1 and not {"on", "off"} & keys
                  and crowd(rows, {n}) > max(crowd(english, {k}) for k in keys))


# Drawn in English for now: values of the shared combo field (Kerf's batch translates them for every editor). Only ever shorter.
STILL_OPEN = {("gl.scope", "Peak")}


def still_english(rows, catalogue_):
    """Drawn texts that are the English of an entry with another translation: the editor draws them without asking."""
    known = {}
    for key, said in catalogue_.items():
        if said:
            known.setdefault(plain(key.split("\x04")[-1]), set()).add(plain(said))
    known.pop("default", None)  # (a preset's name: these stay as they are)
    return sorted({t for _, _, _, t in rows if len(plain(t)) > 3 and plain(t) in known and plain(t) not in known[plain(t)]
                   and plain(t) not in {s for v in known.values() for s in v}})


def without_footer(rows, said, owner):
    """The texts but for the track's name in the editor's footer ("TRACK MACROS  ·  Kick"): that is a person's own word."""
    head = plain(said.get("TRACK MACROS") or "TRACK MACROS")
    # (without a Japanese font, as on the public CI, each such character is drawn as one stand-in, "\ufffd" or "?")
    as_drawn = {head} | {re.sub("[\u3000-\u9fff]", glyph, head) for glyph in ("\ufffd", "?")}
    heads = [(x, y) for x, y, _, t in rows if plain(t) in as_drawn]
    return [r for r in rows if not (owner and plain(r[3]) == owner and any(x < r[0] < x + 240 and abs(y - r[1]) < 1 for x, y in heads))]


def trace(job):
    plugin, setting = job
    d = os.path.join(out, plugin + named(setting))
    os.makedirs(os.path.join(d, "home"), exist_ok=True)
    keys, path = os.path.join(d, "keys.txt"), os.path.join(d, "trace.txt")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_LANG="en",
               GRIDLINE_CONFIG_HOME=d, HOME=os.path.join(d, "home"), GRIDLINE_DEV_I18N_TRACE=path, **page(setting))
    args = [app, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--frames", "30", "--size", "1920x1200"]
    if plugin != "none":
        args += ["--plugin", plugin]
    args += way_in(setting, plugin, d)
    r = subprocess.run(args, env=env, capture_output=True, text=True, timeout=300)
    if r.returncode != 0 or not os.path.exists(path):
        sys.exit("no trace for %s (exit %d): %s" % (plugin, r.returncode, r.stderr[-300:]))
    with open(path, encoding="utf-8", errors="replace") as f:
        return {t.split("##")[0] for t in f.read().split("\n")}


def catalogue(path):
    """{plain text: [translation of each entry]} (the same words may stand there once per sense)."""
    got = {}
    with open(path, encoding="utf-8") as f:
        for block in f.read().split("\n\n"):
            def field(key):
                m = re.search(r"^" + key + r' ((?:".*"\n?)+)', block + "\n", re.M)
                return i18n_extract.decode(m.group(1)) if m else None
            text = field("msgid")
            if text:
                ctx = field("msgctxt")
                got[(ctx + "\x04" if ctx else "") + text] = field("msgstr") or field(r"msgstr\[0\]")
    return got


def bar_list(lang):
    """The texts of the control bar's list of parts: (clipped, text)."""
    d = os.path.join(out, "bar_" + lang)
    os.makedirs(os.path.join(d, "home"), exist_ok=True)
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_LANG=lang,
               GRIDLINE_AUDIT_NOMARK="1", GRIDLINE_CONFIG_HOME=d, HOME=os.path.join(d, "home"))
    with open(os.path.join(d, "in.txt"), "w") as f:
        f.write("8 move 960 20\n12 toolbar list\n")
    subprocess.run([app, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--frames", "40", "--size", "1920x1200",
                    "--dev-input", os.path.join(d, "in.txt"), "--align-audit", os.path.join(d, "a.tsv"), "--screenshot", os.path.join(d, "a.ppm")],
                   env=env, capture_output=True, text=True, timeout=300)
    if os.path.exists(os.path.join(d, "a.ppm")):
        os.remove(os.path.join(d, "a.ppm"))
    with open(os.path.join(d, "a.tsv.texts.tsv"), encoding="utf-8", errors="replace") as f:
        rows = [line.rstrip("\n").split("\t") for line in f if "##Popup_" in line.split("\t")[0]]
    return [(r[6] != "0", r[8]) for r in rows]


def main():
    for plugin, runs in FINISHED.items():
        tabs = [s for s in runs if isinstance(s, str) and "=" not in s]
        at = [r for r in (drawn_texts(("en", plugin, None)) or []) if plain(r[3]) in map(plain, tabs)] if tabs else []
        lines = [r[1] for r in at]  # (the line most of the names stand on: a knob may be called "Delay" too)
        for x, y, _, text in at:
            if y == max(lines, key=lines.count):
                TABS[(plugin, next(tab for tab in tabs if plain(tab) == plain(text)))] = (x + 4, y + 4)
        for tab in tabs:
            if (plugin, tab) not in TABS:
                sys.exit("%s: no tab \"%s\"" % (plugin, tab))
    jobs = [("none", None)] + [(p, s) for p, runs in FINISHED.items() for s in runs]
    with ThreadPoolExecutor(3) as pool:
        traces = list(pool.map(trace, jobs))
    template = catalogue(os.path.join(src, "assets", "i18n", "gridline.pot"))
    # a sentence with a part filled in is asked for again as a whole ("Show the %s controls", then "Show the EQ controls")
    filled = re.compile("|".join(re.escape(t.split("\x04")[-1]).replace("%s", ".+") for t in template
                                 if "%s" in t and len(re.findall(r"[A-Za-z]", t.split("\x04")[-1].replace("%s", ""))) > 7))
    langs = {c: catalogue(os.path.join(src, "assets", "i18n", c + ".po")) for c in LANGS}
    # plugin names stay as they are in every language
    names = set(re.findall(r'(?:"gl\.\w+"|\bkType)\s*,\s*"([^"]+)"', "".join(open(os.path.join(d, n), encoding="utf-8").read()
                for d, _, files in os.walk(os.path.join(src, "src")) for n in files if n.endswith("nfo.cpp"))))
    bad = 0
    for plugin in FINISHED:
        asked = set().union(*(t for (p, _), t in zip(jobs, traces) if p == plugin)) - traces[0]
        # a hint is put together from translated parts ("Name: value   (what to do)") and asked for again as a whole
        asked = {t.lstrip("\x04") for t in asked if i18n_extract.is_text(t) and not re.search(r": |   \(", t)}
        asked -= names
        # a numbered name is asked for again once its number is in ("Tap %s", then "Tap 3")
        asked = {t for t in asked if not (re.search(r"\d", t) and re.sub(r"\d+", "%s", t) in template)}
        missing = sorted(t for t in asked if t not in template and not filled.fullmatch(t))
        open_ = sorted("%s (%s)" % (t, ", ".join(c for c in langs if not langs[c].get(t))) for t in asked - set(missing) if t in template
                       if any(not langs[c].get(t) for c in langs))
        print("%s: %d texts, %d not in the template, %d not translated" % (plugin, len(asked), len(missing), len(open_)))
        for t in missing:
            print("  not in the template: " + t.replace("\x04", " | "))
        for t in open_:
            print("  not translated: " + t.replace("\x04", " | "))
        bad += len(missing) + len(open_) + (len(asked) < 10)
    fit = [(c, p, s) for c in ("en",) + LANGS for p, runs in {**FINISHED, **FIT_TOO}.items() for s in runs]
    with ThreadPoolExecutor(3) as pool:
        drawn = dict(zip(fit, pool.map(drawn_texts, fit)))
    for (c, p, s), rows in drawn.items():
        cut = [t for _, _, clipped, t in rows or [] if clipped or "\u2026" in t]
        english = drawn[("en", p, s)]
        asked = {t.lstrip("\x04") for job, seen in zip(jobs, traces) if job == (p, s) for t in seen}
        same = doubled(rows, english, asked, langs[c]) if rows and english and c != "en" else []
        raw = still_english(without_footer(rows, langs[c], OWNERS[(c, p, s)]), langs[c]) if rows and c != "en" and p in FINISHED else []
        raw = [t for t in raw if (p, t) not in STILL_OPEN]
        tight = ["%s %g" % (n, room) for n, room, _ in FIELDS.get((c, p, s), []) if room < ROOM]
        arrows = ["%s %g" % (n, gap) for n, _, gap in FIELDS.get((c, p, s), []) if 0 <= gap < ARROW]
        for wrong in ["name and longest value too close (px): " + ", ".join(tight)] * bool(tight) + ["value on the arrow (px): " + ", ".join(arrows)] * bool(arrows) + ["did not draw"] * (rows is None) + ["cut: " + ", ".join(cut)] * bool(cut) + ["one name for two controls: " + ", ".join(same)] * bool(same) + ["drawn in English: " + ", ".join(raw)] * bool(raw):
            print("  %s, %s%s: %s" % (p, c, " view %s" % (s[1] if isinstance(s, tuple) else s) if s else "", wrong))
            bad += 1
    if PART == 0:  # (no editor's: once)
        with ThreadPoolExecutor(3) as pool:
            for c, rows in zip(("en",) + LANGS, pool.map(bar_list, ("en",) + LANGS)):
                cut = [t for clipped, t in rows if clipped or "\u2026" in t]
                if len(rows) < 12 or cut:
                    print("  the control bar's list, %s: %d texts, cut: %s" % (c, len(rows), ", ".join(cut)))
                    bad += 1
    # the same word anywhere else in an editor is still found
    if "gl.delay" in MINE:
        rows, owner = drawn[("es", "gl.delay", None)], OWNERS.get(("es", "gl.delay", None))
        if not rows or not owner or still_english(without_footer(rows + [(rows[0][0], rows[0][1] + 40, False, "Kick")], langs["es"], owner), langs["es"]) != ["Kick"]:
            bad += 1
            print("  a label that reads like the track's name is not found")
    print("part %d of %d: %d editors, %d of %d settings, %d drawings checked for cut text and doubled names"
          % (PART, PARTS, len(MINE), len(fit) // (1 + len(LANGS)), ALL, len(fit)))
    return 1 if bad else 0


sys.exit(main())
