#!/usr/bin/env python3
# Gridline - K-475: the keyboard focus in a popup a control opened (hidden app, isolated config folder and HOME, Studio).
#   * the header's Save button, Enter: the accessibility tree has the focus on the text field that takes the typing, and on the
#     popup, not on the button behind it; one control has the focus at a time;
#   * Tab stays in the popup (it walked the controls behind it, the window's Close button too);
#   * Esc closes the popup and the focus is on the button that opened it, still on;
#   * the same for a drop-down's rows: the row the arrows are on has the focus; Esc gives it back;
#   * the hint line there names the list's keys, and none while a popup's field is typed in.
#   python3 k475_popup_focus_app.py <gridline-app> <song> <out dir>
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
failures = []


def ok(cond, msg):
    print(("ok - " if cond else "FAIL: ") + msg, flush=True)
    if not cond:
        failures.append(msg)


class Run:
    def __init__(self, tag):
        self.d = os.path.join(OUT, tag)
        os.makedirs(os.path.join(self.d, "cfg", "gridline"))
        with open(os.path.join(self.d, "cfg", "gridline", "settings.json"), "w") as f:
            f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "studio"}}\n')
        self.lines, self.fr, self.n = ["6 a11y tree on"], 14, 0

    def do(self, line, wait=9):
        self.lines.append("%d %s" % (self.fr, line))
        self.fr += wait
        return self

    def look(self):
        self.do("a11y state", 1).do("a11y tree dump %s" % os.path.join(self.d, "%d.tsv" % self.n), 2)
        self.n += 1
        return self

    def go(self):
        with open(os.path.join(self.d, "keys.txt"), "w") as f:
            f.write("\n".join(self.lines) + "\n")
        cfg = os.path.join(self.d, "cfg")
        env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_REDUCED_MOTION="1",
                   GRIDLINE_NO_SCREEN_READER="1", GRIDLINE_CONFIG_HOME=cfg, HOME=cfg)
        r = subprocess.run([APP, SONG, "--chan", "0", "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "1440x900", "--layout", "studio",
                            "--frames", str(self.fr + 5), "--dev-input", os.path.join(self.d, "keys.txt")], env=env, capture_output=True, text=True, timeout=240)
        self.hints = re.findall(r"^hint frame \d+: ?(.*)$", r.stdout, re.M)
        on = [m == "1" for m in re.findall(r"^A11Y_STATE on=(\d)", r.stdout, re.M)]
        seen = []
        for n in range(self.n):
            path, rows = os.path.join(self.d, "%d.tsv" % n), []
            if os.path.exists(path):
                with open(path, encoding="utf-8") as f:
                    rows = [(l.rstrip("\n").split("\t") + [""] * 8)[:8] for l in f if not l.startswith("#")]
            f = [x for x in rows if "focused" in re.split(r"[ ,]", x[5])]
            seen.append({"on": on[n] if n < len(on) else None, "items": [x[1] for x in f if x[2] not in ("window", "pane", "menu")],
                         "windows": [x[1] for x in f if x[2] in ("window", "pane", "menu")], "all": rows})
        ok(r.returncode == 0 and len(on) == self.n, "%s: the app ran (%s, %d looks)" % (os.path.basename(self.d), r.returncode, len(on)))
        return seen


shutil.rmtree(OUT, ignore_errors=True)
save = [x[1] for x in Run("list").look().go()[0]["all"] if re.match(r"channelSettings\[[^/]*\]/save$", x[1])]
ok(len(save) == 1, "the Save button (%s)" % save)
save = save[0] if save else "?"

r = Run("field").do("a11y tree focus " + save).look().do("key enter", 17).look().do("text ab").look().do("hint", 1)
for _ in range(3):
    r.do("key tab").look()
r.do("hint", 1)
r.do("key escape", 12).look().do("key escape", 12).look()
a = r.go()
ok(len(r.hints) == 2 and not any(w in h for h in r.hints for w in ("press", "leave", "choose")), "the hint line promises no keys the field does not take (%s)" % r.hints)
inside = lambda x: "/menu[savepreset]/" in x
ok(a[0]["items"] == [save], "at first the button has the focus (%s)" % a[0]["items"])
for n, what in ((1, "opened"), (2, "typed in")):
    ok(a[n]["items"] == [save.rsplit("/", 1)[0] + "/menu[savepreset]/pn"], "%s: the field that takes the typing has the focus (%s)" % (what, a[n]["items"]))
    ok(len(a[n]["windows"]) == 1 and a[n]["windows"][0].startswith("##Popup"), "%s: and its popup is the window (%s)" % (what, a[n]["windows"]))
ok(all(len(x["items"]) == 1 and inside(x["items"][0]) for x in a[3:6]), "Tab stays in the popup (%s)" % [x["items"] for x in a[3:6]])
end = next((x for x in a[6:] if not any(inside(y[1]) for y in x["all"])), a[-1])
ok(end["on"] and end["items"] == [save], "Esc closes it and the button has the focus again (%s, %s)" % (end["on"], end["items"]))

r = Run("rows").do("a11y tree focus channelRack/spb").look().do("key enter", 17).do("key down").look().do("hint", 1).do("key down").look().do("key tab").look()
a = r.do("key escape", 12).look().go()
ok(a[0]["items"] == ["channelRack/spb"], "at first the drop-down has the focus (%s)" % a[0]["items"])
rows = [x["items"][0] if len(x["items"]) == 1 else "" for x in a[1:4]]
ok(all(re.match(r"channelRack/menu/n(12|16|24|32)Bar$", x) for x in rows) and len(set(rows[:2])) == 2, "its open list: the row the keys are on has the focus (%s)" % rows)
ok(len(r.hints) == 1 and "Esc: close the list" in r.hints[0], "the hint line says what Esc closes (%s)" % r.hints)
ok(a[4]["on"] and a[4]["items"] == ["channelRack/spb"], "Esc closes it and the drop-down has the focus again (%s, %s)" % (a[4]["on"], a[4]["items"]))

print("%d failed" % len(failures))
sys.exit(1 if failures else 0)
