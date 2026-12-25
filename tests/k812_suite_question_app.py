#!/usr/bin/env python3
"""K-812: "Install Gridline's plugins for your other music programs?" at the start of a new installation.

The setting "suite.install" starts as "ask", and only an empty one was asked about, so nobody ever saw the
question. Hidden runs of the app that ask as a person's start does (--dev-suite-question), driven through
--dev-input-live, each with its own home, settings and empty system plug-in folders:
  - a settings folder without the setting: the question comes; Not now: the next start asks again; Never:
    the next start does not;
  - "no" and nothing installed: not asked;
  - with the first-start setup open it waits (a question under it would take every click), and comes after it.
No network: nothing here presses Choose plugins, and the update check is off.

  k812_suite_question_app.py <gridline-app> <output folder>
"""
import json
import os
import re
import shutil
import subprocess
import sys
import time

APP, OUT = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
QUESTION = "##suite-offer"
WAIT_FRAMES = 200  # the question comes 60 frames after the start: long past that it does not come at all
passed, failures = 0, []


def ok(cond, what):
    global passed
    print("%s: %s" % ("ok  " if cond else "FAIL", what), flush=True)
    if cond:
        passed += 1
    else:
        failures.append(what)


class App:
    def __init__(self, folder, args=()):
        self.work = folder
        for d in ("home", "cfg", "system"):
            os.makedirs(os.path.join(folder, d), exist_ok=True)
        self.live, self.log = os.path.join(folder, "live.txt"), os.path.join(folder, "out.log")
        if os.path.exists(self.live):
            os.remove(self.live)
        env = dict(os.environ, HOME=os.path.join(folder, "home"), GRIDLINE_CONFIG_HOME=os.path.join(folder, "cfg"), SDL_AUDIODRIVER="dummy",
                   GRIDLINE_SUITE_SYSTEM_DIRS=os.path.join(folder, "system"), GRIDLINE_NO_UPDATE_CHECK="1", GRIDLINE_HIDE_PLUGINS="all")
        for k in ("GRIDLINE_NO_PLUGIN_SCAN", "GRIDLINE_NO_SUITE_INSTALL", "XDG_CONFIG_HOME", "XDG_DATA_HOME", "GRIDLINE_HIGH_CONTRAST"):
            env.pop(k, None)
        self.out = open(self.log, "w")
        self.proc = subprocess.Popen([APP, "--hidden", "--dev-suite-question", "--no-ui-sounds", "--no-update-check", "--size", "1280x800", "--fixed-dt", "16",
                                      "--dev-input-live", self.live] + list(args), env=env, stdout=self.out, stderr=subprocess.STDOUT)

    def text(self):
        with open(self.log, errors="replace") as f:
            return f.read()

    def send(self, line, timeout=120):
        with open(self.live + ".tmp", "w") as f:
            f.write("0 %s\n" % line)
        os.rename(self.live + ".tmp", self.live)
        end = time.time() + timeout
        while os.path.exists(self.live):
            if self.proc.poll() is not None:
                raise RuntimeError("gridline-app ended (%s)" % self.proc.returncode)
            if time.time() > end:
                raise RuntimeError("the app stopped reading its input")
            time.sleep(0.002)

    def ask(self, line, pattern):
        n = len(self.text())
        self.send(line)
        end = time.time() + 30
        while time.time() < end:
            m = re.search(pattern, self.text()[n:], re.S)
            if m:
                return m
            time.sleep(0.01)
        raise RuntimeError("no answer to " + line)

    def windows(self):
        """The frame's number and the names of the windows shown in it."""
        m = self.ask("windows 1", r"windows frame (\d+): [^\n]*\n((?:  window [^\n]*\n)+)(?!  window)")
        return int(m.group(1)), re.findall(r'window "([^"]*)"', m.group(2))

    def question(self, frames=WAIT_FRAMES):
        """Whether the question shows within so many frames."""
        first = None
        while True:
            f, names = self.windows()
            if any(QUESTION in n for n in names):
                return True
            first = f if first is None else first
            if f - first >= frames:
                return False

    def press(self, label):
        for _ in range(3):
            self.send("hint")
        for line in ('atitem "%s"' % label, "hint", "down 0", "hint", "up 0", "hint", "hint", "hint"):
            self.send(line)

    def quit(self):
        try:
            self.send("quit discard")
        except RuntimeError:
            pass  # (it may be gone before the file is)
        try:
            self.proc.wait(60)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            self.proc.wait()
        self.out.close()


def folder(name, values):
    f = os.path.join(OUT, name)
    os.makedirs(os.path.join(f, "cfg", "gridline"))
    with open(os.path.join(f, "cfg", "gridline", "settings.json"), "w") as fh:
        json.dump({"format": "gridline-settings", "version": 1, "values": values}, fh)
    return f


def saved(f):
    with open(os.path.join(f, "cfg", "gridline", "settings.json")) as fh:
        return json.load(fh)["values"].get("suite.install")


def start(f, what, expected, press=None, args=()):
    a = App(f, args)
    try:
        shown = a.question()
        ok(shown == expected, "%s: %s" % (what, "the question comes" if expected else "no question"))
        if shown and press:
            a.press(press)
            ok(not a.question(5), "%s: %s closes it" % (what, press))
    finally:
        a.quit()


shutil.rmtree(OUT, ignore_errors=True)
DONE = {"ui.layoutChosen": True, "ui.setupDone": True, "ui.layout": "studio"}

new = folder("new", DONE)
start(new, "a new settings folder", True, "Not now")
start(new, "after Not now", True, "Never")
ok(saved(new) == "no", "Never is kept (%s)" % saved(new))
start(new, "after Never", False)
start(folder("no", dict(DONE, **{"suite.install": "no"})), "answered no, nothing installed", False)

# The first-start setup: the question waits for it, and the setup's own buttons work meanwhile.
a = App(folder("setup", {"ui.layoutChosen": True, "ui.layout": "studio"}), ("--show", "wizard"))
try:
    ok(not a.question(), "the setup is open: no question over or under it")
    ok(any("##setup_wizard" in n for n in a.windows()[1]), "the setup shows")
    a.press("Skip")
    ok(not any("##setup_wizard" in n for n in a.windows()[1]), "its Skip closes it")
    ok(a.question(), "then the question comes")
finally:
    a.quit()

print("%d passed, %d failed" % (passed, len(failures)))
sys.exit(1 if failures else 0)
