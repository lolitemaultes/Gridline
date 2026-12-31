#!/usr/bin/env python3
# Gridline - K-637: the keyboard reaches every control of a dialog. The app runs hidden (isolated config folder and HOME,
# SDL's dummy audio driver, Studio, 1440x900, real key events through --dev-input):
#   * modal dialogs (Open project, Save as, Import from a link, the unsaved-changes question): Tab alone starts control focus
#     there (Ctrl+F6 too), also out of a text field; Tab walks every control the accessibility tree has in the dialog and
#     stays inside; Ctrl+F6 does not leave it; Esc closes it and, when nothing had control focus before, ends it;
#   * dialogs that are windows (Export audio, Settings, Project info): the same, once they have the keys;
#   * a dialog opened while a control has focus takes the focus, and its closing gives it back to that control;
#   * switched-off controls: no value key and no screen reader action changes them, no undo step (dev window "a11y probe");
#   * the hint line: names the keys, reads at 4.5:1 or more over a modal dialog, and nothing else in the bar changes;
#   * Enter on a focused button presses that button alone, never the dialog's default one as well.
#   python3 k637_dialog_focus_app.py <gridline-app> <song> <out dir> [part]
# Parts, each a test of its own because all of them together take long on a busy machine: "dialogs" (Tab, Ctrl+F6, Esc, the focus
# given back), "keys" (Enter, lists, scrolling, switched-off controls), "values" (value keys on every kind of control, the hint line).
# Without a part all three run.
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
PARTS = sys.argv[4:] or ["dialogs", "keys", "values"]
if set(PARTS) - {"dialogs", "keys", "values"}:
    sys.exit("no such part: %s" % PARTS)
CTRL = "super" if sys.platform == "darwin" else "ctrl"
failures = []


def ok(cond, msg):
    print(("ok - " if cond else "FAIL: ") + msg, flush=True)
    if not cond:
        failures.append(msg)


class Script:
    def __init__(self, tag):
        self.d = os.path.join(OUT, tag)
        os.makedirs(os.path.join(self.d, "cfg", "gridline"))
        with open(os.path.join(self.d, "cfg", "gridline", "settings.json"), "w") as f:
            f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "studio"}}\n')
        shutil.copy(SONG, os.path.join(self.d, "song.gridline.json"))
        self.fr, self.lines = 6, []

    def do(self, line, wait=5):
        self.lines.append("%d %s" % (self.fr, line))
        self.fr += wait
        return self

    def chord(self, key, *mods, wait=8):
        for m in mods:
            self.do("mod %s 1" % m, 1)
        self.do("key %s" % key, 1)
        for m in reversed(mods):
            self.do("mod %s 0" % m, 1)
        self.fr += wait
        return self

    def tab(self, n=1):
        for _ in range(n):
            self.do("key tab").do("a11y state", 2)
        return self

    def state(self):
        return self.do("a11y state")

    def run(self, quits=True, shot=None, theme=None):
        dump = os.path.join(self.d, "tree.tsv")
        if quits:
            self.do("quit discard")
        if theme:
            with open(os.path.join(self.d, "cfg", "gridline", "settings.json"), "w") as f:
                f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "studio", "theme.mode": "%s"}}\n' % theme)
        with open(os.path.join(self.d, "keys.txt"), "w") as f:
            f.write("\n".join(l.replace("@DUMP", dump) for l in self.lines) + "\n")
        env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_REDUCED_MOTION="1",
                   GRIDLINE_NO_SCREEN_READER="1", GRIDLINE_CONFIG_HOME=os.path.join(self.d, "cfg"), HOME=os.path.join(self.d, "cfg"))
        r = subprocess.run([APP, os.path.join(self.d, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "1440x900",
                            "--layout", "studio", "--frames", str(self.fr + 30), "--dev-input", os.path.join(self.d, "keys.txt"), "--no-draw"]
                           + (["--screenshot", shot] if shot else []),
                           env=env, capture_output=True, text=True, timeout=300)
        with open(os.path.join(self.d, "log"), "w") as f:
            f.write(r.stdout + r.stderr)
        self.tree = []
        if os.path.exists(dump):
            with open(dump, encoding="utf-8") as f:
                self.tree = [l.rstrip("\n").split("\t") for l in f if not l.startswith("#")]
        self.states = [(m[0] == "1", m[1], int(m[2])) for m in re.findall(r"^A11Y_STATE on=(\d) pane=(.*?) item=(\d+)", r.stdout, re.M)]
        ok(r.returncode == 0, "%s: the app ran (%s)" % (os.path.basename(self.d), r.returncode))
        return r.stdout


def walk(tag, name, opens, pane, tabs=40, atrest=True):
    """Opens a dialog, walks it with Tab, tries to leave with Ctrl+F6 and closes it with Esc."""
    s = opens(Script(tag))
    s.do("a11y tree on", 4)
    s.state()                      # 0: at rest
    s.tab(tabs)                    # 1..tabs
    s.do("a11y items").do("a11y tree dump @DUMP")
    s.chord("f6", CTRL).state()    # tabs + 1
    s.chord("f6", CTRL).state()
    s.do("key escape", 10).state()
    out = s.run()
    st = s.states
    if len(st) < tabs + 4:
        ok(False, "%s: the script ran through (%d states)" % (name, len(st)))
        return
    inside = [x for x in st[1:tabs + 1] if x[0] and x[1] == pane]
    ok(st[1][0] and st[1][1] == pane, "%s: Tab puts control focus on it (%s)" % (name, st[1]))
    ok(len(inside) == tabs, "%s: Tab stays inside (%d of %d)" % (name, len(inside), tabs))
    items = re.findall(r"^A11Y_ITEM (\d+) ", out, re.M)
    seen = {x[2] for x in inside}
    ok(len(items) >= 2 and {int(i) for i in items} <= seen, "%s: Tab reaches each of its %d controls (%d)" % (name, len(items), len(seen)))
    ok(all(x[0] and x[1] == pane for x in st[tabs + 1:tabs + 3]), "%s: Ctrl+F6 does not leave it (%s)" % (name, st[tabs + 1:tabs + 3]))
    ok(not st[tabs + 3][0], "%s: closed with Esc, control focus ends as it was before (%s)" % (name, st[tabs + 3],))


def edited(s):
    return s.do("mknotes 4 96 48", 10)


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
if "dialogs" in PARTS:
    DIALOGS = [("open", "Open project", lambda s: s.chord("o", CTRL, wait=20), "##filedialog"),
               ("saveas", "Save as", lambda s: s.chord("s", CTRL, "shift", wait=20), "##filedialog"),
               ("url", "Import from a link", lambda s: s.chord("u", CTRL, "shift", wait=20), "##urlimport"),
               ("unsaved", "Unsaved changes", lambda s: edited(s).do("quit", 20), "##unsaved")]
    for tag, name, opens, pane in DIALOGS:
        walk(tag, name, opens, pane)

    # a dialog opened from a control gives the focus back to it
    def rack(s):  # the Channel rack's first knob has control focus
        for _ in range(3):
            s.chord("f6", CTRL, wait=4)
        return s.do("a11y tabknob").state()


    BACK = [("back_open", "Open project", lambda s: s.chord("o", CTRL, wait=20), "##filedialog"),
            ("back_render", "Export audio", lambda s: s.chord("r", CTRL, wait=20), "render"),
            ("back_settings", "Settings", lambda s: s.chord("f10", wait=20), "Settings"),
            ("back_info", "Project info", lambda s: s.chord("f11", wait=20), "Project info")]
    for tag, name, opens, pane in BACK:
        s = opens(rack(Script(tag))).state().tab(3).do("key escape", 12).state()
        s.run()
        st = s.states
        ok(len(st) == 6 and st[0][1] == "Channel rack" and st[0][2], "%s: a knob of the Channel rack has the focus first (%s)" % (name, st[:1]))
        if len(st) == 6:
            ok(st[1][0] and st[1][1] == pane and len({x[2] for x in st[2:5]}) >= 2, "%s: opened from it, the dialog takes the focus (%s)" % (name, st[1:5]))
            ok(st[5] == st[0], "%s: closed, the focus is back on that knob (%s)" % (name, st[5]))

if "keys" in PARTS:
    # Enter on a button is that button alone: on Cancel it saved the song as well (Save is the default button)
    s = edited(Script("enter")).do("quit", 20).tab(2).do("key enter", 30).state().do("focusinfo")
    song = os.path.join(s.d, "song.gridline.json")
    with open(song, "rb") as f:
        before = f.read()
    s.run()
    with open(song, "rb") as f:
        ok(f.read() == before, "Enter on the question's Cancel does not save the song")
    ok(len(s.states) == 3 and s.states[1][1] == "##unsaved" and not s.states[2][0], "and it closes the question, Gridline stays open (%s)" % s.states)

    # ... and with a file chosen, Enter on "Show hidden files" does that and does not open the file as well
    s = Script("enter_open").chord("o", CTRL, wait=20).tab(1).do("move 700 295").do("a11y focushover").do("key enter").do("filedialog state")
    s.do("move 1146 207").do("a11y focushover").do("key enter", 20).do("filedialog state").state()
    out = s.run()
    got = re.findall(r"^filedialog frame \d+ shown (\d).*?hidden (\d).*?selected \"(.*?)\"", out, re.M | re.S)
    ok(got == [("1", "0", "song.gridline.json"), ("1", "1", "song.gridline.json")], "Enter on Show hidden files with a file chosen does only that (%s)" % got)

    # a page longer than its dialog: Tab reaches what is below the edge and scrolls to it
    s = Script("scroll").chord("f10", wait=20).do("a11y tree on", 4).do("mod shift 1", 1).do("key tab", 1).do("mod shift 0", 8)
    s.state().do("a11y items").do("a11y windows")
    out = s.run()
    win = re.search(r"^A11Y_WINDOW [^\n]*Settings[^\n]* at (-?\d+),(-?\d+) (\d+)x(\d+)$", out, re.M)
    rows = re.findall(r"^A11Y_ITEM (\d+) (-?\d+),(-?\d+) (\d+)x(\d+)$", out, re.M)
    at = [m for m in rows if s.states and int(m[0]) == s.states[-1][2]]
    ok(win and rows and at and rows[-1] == at[0], "Settings: Shift+Tab goes to its last control (%s, %s)" % (s.states, at))
    top = [m for m in rows if win and int(m[2]) < int(win[2])]
    ok(at and win and int(win[2]) <= int(at[0][2]) and int(at[0][2]) + int(at[0][4]) <= int(win[2]) + int(win[4]) and top,
       "and scrolls to it (at %s, the window %s, %d controls above its top now)" % (at, win.groups() if win else None, len(top)))

    # the file list: Down moves the choice and the focus with it, Enter opens the folder chosen
    s = Script("list")
    for n in ("a1", "a2", "a2/inner"):
        os.makedirs(os.path.join(s.d, n))
    s.chord("o", CTRL, wait=20).do("filedialog go \"%s\"" % s.d, 30).tab(1).do("move 700 271").do("a11y focushover").state()
    s.do("key enter").do("filedialog state").do("key down").state().do("filedialog state").do("key enter", 30).do("filedialog state")
    out = s.run()
    sel = re.findall(r" selected \"(.*?)\"", out, re.M)
    dirs = re.findall(r"^  dir (.*)$", out, re.M)
    ok(len(s.states) == 3 and s.states[1][1:] != s.states[2][1:] and s.states[2][1] == "##filedialog" and sel == ["a1", "a2", ""],
       "file list: Enter chooses the focused row, Down the next one, and the focus goes along (%s, %s)" % (sel, s.states))
    ok([os.path.basename(d) for d in dirs] == ["list", "list", "a2"], "file list: Enter on the chosen folder opens it (%s)" % dirs)

    # a drop-down list in a dialog: Enter opens it, the keys choose in it, Esc closes the list alone
    s = Script("combo").chord("o", CTRL, wait=20).tab(1).do("move 400 741").do("a11y focushover").state()
    s.do("key enter", 10).do("key down").do("key down").do("key enter", 10).do("filedialog state").state()
    s.do("key enter", 10).do("key escape", 10).state().do("filedialog state")
    out = s.run()
    types = re.findall(r' type (\d+) ', out)
    ok(len(s.states) == 4 and all(x[1] == "##filedialog" for x in s.states) and s.states[1] == s.states[2] == s.states[3], "a drop-down list: the focus stays on it (%s)" % s.states)
    ok(len(types) == 2 and types[0] != "0" and types[0] == types[1], "and the keys choose in it (%s)" % types)
    sel = re.findall(r" selected \"(.*?)\"", out, re.M)
    ok(sel == ["", ""], "and in it alone: the file list behind it keeps its choice (%s)" % sel)

    # the hint line says what Esc does there: it closes the dialog, or the list open in it, it does not only leave the control
    s = Script("hint").chord("o", CTRL, wait=20).tab(1).do("move 400 741").do("a11y focushover").do("hint").do("key enter", 10).do("key down").do("hint")
    hints = [l for l in s.run().split("\n") if re.match(r"hint\b", l, re.I)]
    ok(len(hints) == 2 and "Esc: close the window" in hints[0] and "Esc: close the list" in hints[1], "the hint line says what Esc closes (%s)" % hints)

    def clears(out):
        return [dict((k, int(v)) for k, v in re.findall(r"(\w+)=(-?\d+)", l)) for l in re.findall(r"^A11Y_CLEAR (.*)$", out, re.M)]


    # the outline round the window: a modal dialog has the keys anyway, its control's ring is enough; other windows keep it
    c = clears(Script("frame_modal").chord("o", CTRL, wait=20).tab(1).do("a11y clear").run())
    ok(len(c) == 1 and c[0]["frame"] == 0, "a modal dialog has no outline round it (%s)" % c)
    c = clears(Script("frame_window").chord("f10", wait=20).tab(1).do("a11y clear").run())
    ok(len(c) == 1 and c[0]["frame"] == 1, "a dialog that is a window has it (%s)" % c)

    # scrolling to a control leaves 8 px round its ring; the last control shows the page's real end, the first its start
    s = Script("clear").chord("f10", wait=20).do("mod shift 1", 1).do("key tab", 1).do("mod shift 0", 8).do("a11y clear")
    s.do("mod shift 1", 1)
    for _ in range(70):
        s.do("key tab", 3).do("a11y clear", 1)
    s.do("mod shift 0", 3)
    for _ in range(70):
        s.do("key tab", 3).do("a11y clear", 1)
    c = [x for x in clears(s.run()) if x["of"] > 0]
    ok(c and c[0]["scroll"] == c[0]["of"], "the last control: the page is at its end (%s)" % c[:1])
    bad = [x for x in c if (x["above"] < 8 and x["scroll"] > 0) or (x["below"] < 8 and x["scroll"] < x["of"])]
    ok(len(c) > 60 and not bad, "8 px stay free round the ring of every control scrolled to (%d of %d do not: %s)" % (len(bad), len(c), bad[:4]))
    tops = [x["scroll"] for x in c]
    ok(tops and min(tops) == 0, "the first control: the page is at its start (least scroll %s)" % (min(tops) if tops else None))

    # switched-off controls (Settings > MIDI, OSC off): Tab stops there, they are read as unavailable, and no key works them
    def rows(path):
        with open(path, encoding="utf-8") as f:
            return [l.rstrip("\n").split("\t") for l in f if not l.startswith("#")]


    def focused(tree):
        return [r for r in tree if len(r) > 5 and "focused" in r[5].split() and r[2] != "window"]


    s = Script("off").chord("f10", wait=20).do("a11y tree on", 4).do("mod shift 1", 1)
    for k in range(8):
        s.do("key tab", 3).do("a11y state", 1).do("mod shift 0", 2).do("a11y tree dump @DUMP.%da" % k, 2)
        s.do("key enter", 4).do("text 7", 4).do("key space", 4).do("text 7", 4).do("focusinfo", 1).do("hint", 1).do("a11y tree dump @DUMP.%db" % k, 2).do("mod shift 1", 1)
    out = s.run()
    typing = re.findall(r"^focusinfo .* text (\d) active-id (\d+)", out, re.M)
    hints = re.findall(r"^hint frame \d+: (.*)$", out, re.M)
    offs = 0
    for k in range(8):
        a, b = (focused(rows(os.path.join(s.d, "tree.tsv.%d%s" % (k, w)))) for w in "ab")
        if len(a) == 1 and "disabled" in a[0][5].split():
            offs += 1
            ok(b and a[0][:6] == b[0][:6] and typing[k] == ("0", "0") and hints[k].startswith("Not available now"),
               "%s (off, %s): Enter, Space and typing do nothing (%s, %s, %s)" % (a[0][3], a[0][4], b, typing[k], hints[k]))
    ok(offs >= 5, "switched-off controls are Tab stops read as unavailable (%d of 8)" % offs)

    # Export's "Time selection" card with nothing selected is not switched off: Enter chooses it
    s = Script("card").chord("r", CTRL, wait=20).do("a11y tree on", 4).tab(3).do("a11y tree dump @DUMP.a", 3).do("key enter", 8).do("a11y tree dump @DUMP.b", 3)
    s.run()
    a, b = (focused(rows(os.path.join(s.d, "tree.tsv.%s" % w))) for w in "ab")
    ok(len(a) == 1 and a[0][2:6] == ["radio", "Time selection", "None selected yet", "focused"], "the card says its name and what it would export (%s)" % a)
    ok(len(b) == 1 and "selected" in b[0][5].split(), "Enter on it chooses it (%s)" % b)

if "values" in PARTS:
    # The shared controls themselves (dev window "a11y probe"): a knob, a slider, a value field, a drop-down list, a number field
    # and a checkbox. Every value key, a typed number and every action a screen reader has, on each: switched on they change it
    # (so the test does press them), switched off nothing changes and the song gets no undo step.
    KINDS = ("knob", "slider", "drag", "choice", "number", "check")
    KEYS = ("up", "down", "left", "right", "pageup", "pagedown", "home", "end", "delete", "enter", "text 7", "enter", "space", "text 7", "enter")


    def probe(on):
        s = Script("probe_%s" % on).do("a11y probe%s" % on, 12).do("a11y top", 6).do("a11y probe", 1)
        for k in range(len(KINDS)):
            for key in KEYS:
                s.do("a11y tabto %d" % k, 3).do(key if key.startswith("text") else "key %s" % key, 5)
            s.do("key escape", 6).do("a11y top", 6)
            for _ in range(4):
                s.do("a11y tabto %d" % k, 3).do("a11y remote", 6)
            s.do("key escape", 6).do("a11y top", 6).do("a11y probe", 1)
        return [dict(re.findall(r"(\w+)=([\d.]+)", l)) for l in re.findall(r"^A11Y_PROBE (.*)$", s.run(), re.M)]


    on, off = probe("on"), probe("off")
    ok(len(on) == len(off) == 7, "the probe reported (%d, %d)" % (len(on), len(off)))
    for k, name in enumerate(KINDS):
        if len(on) == len(off) == 7:
            moved = int(on[k + 1]["undo"]) > int(on[k]["undo"])
            same = all(off[k + 1][f] == off[0][f] for f in KINDS + ("undo",))
            ok(moved and same, "%s: the keys and a screen reader change it switched on (undo %s to %s), switched off nothing (%s)"
               % (name, on[k]["undo"], on[k + 1]["undo"], off[k + 1]))

    # The hint line over a modal dialog: bright (4.5:1 or more on the bar's own ground) while a control there has the focus,
    # in Dark and in Light; the project name and the audio figures stay dimmed and nothing in the bar moves.
    def bar(path):
        """The status bar's pixels as luminance, row by row (a binary PPM; 26 px high at 100 %)."""
        with open(path, "rb") as f:
            magic, w, h, top = f.readline().split()[0], *map(int, (f.readline() + b" " + f.readline()).split())
            d = f.read()
        lin = [v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4 for v in (i / 255 for i in range(256))]
        return [[0.2126 * lin[d[k]] + 0.7152 * lin[d[k + 1]] + 0.0722 * lin[d[k + 2]] for k in range(3 * w * y, 3 * w * (y + 1), 3)] for y in range(h - 22, h - 4)]


    def contrast(rows, x0, x1):
        px = sorted(v for r in rows for v in r[x0:x1])
        ground = max(set(px), key=px.count)
        return max((max(v, ground) + 0.05) / (min(v, ground) + 0.05) for v in (px[0], px[-1])), ground


    def columns(rows, x0, x1):
        g = contrast(rows, x0, x1)[1]
        return [x for x in range(x0, x1) if any((max(r[x], g) + 0.05) / (min(r[x], g) + 0.05) > 1.25 for r in rows)]


    for mode in ("dark", "light"):
        pic = {}
        for what in ("rest", "dialog", "focus"):
            s = Script("bar_%s_%s" % (mode, what))
            if what != "rest":
                s.chord("o", CTRL, wait=20)
            if what == "focus":
                s.tab(1)
            path = os.path.join(s.d, "bar.ppm")
            s.do("hint", 6)
            s.fr -= 28
            out = s.run(quits=False, shot=path, theme=mode)
            pic[what] = bar(path)
            os.remove(path)
        text, name = contrast(pic["focus"], 30, 500)[0], contrast(pic["focus"], 1000, 1436)[0]
        calm = contrast(pic["rest"], 1000, 1436)[0]
        ok(text >= 4.5, "%s: the hint line reads over a modal dialog (%.1f:1)" % (mode, text))
        ok(name < calm and pic["focus"] and [r[1000:] for r in pic["focus"]] == [r[1000:] for r in pic["dialog"]],
           "%s: the project name and the figures stay dimmed, pixel for pixel (%.1f:1, at rest %.1f:1)" % (mode, name, calm))
        a, b = columns(pic["rest"], 1000, 1436), columns(pic["focus"], 1000, 1436)
        ok(a and b and abs(a[0] - b[0]) <= 1 and abs(a[-1] - b[-1]) <= 1, "%s: nothing in the bar moves (%s, %s)" % (mode, a[:1] + a[-1:], b[:1] + b[-1:]))

print("%d failed" % len(failures))
sys.exit(1 if failures else 0)
