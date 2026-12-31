#!/usr/bin/env python3
# Gridline - K-475 A7: a screen reader in a collaborative project. Two hidden apps over the app's real network path
# (each with its own config folder and HOME): Alex shares the test song and invites Sam; Sam joins. Sam's app is read by
# a real AT-SPI client (gi.repository.Atspi, as Orca uses) in a private D-Bus session; Alex's runs with no reader.
#  * Sam's reader sees the shared song: the master Volume slider has Alex's value;
#  * the reader moves keyboard focus to the Metronome, then Alex changes the tempo and the master volume: Sam's reader
#    reads the new values (the tempo text, the Volume number), the collaborator's edit is announced (with
#    a11y.announceCollab on) and keyboard focus stays on the Metronome (a remote edit never moves it);
#  * the collaboration controls are named: each person's chip and the chat button in Sam's top bar, each person's row
#    in the Collaboration panel (no button is unnamed); the tempo is a slider with the tempo as shown;
#  * Sam's reader sets the master volume and the tempo: Alex's song follows (the value reaches the other person, as a
#    click would);
#  * both apps quit cleanly.
#   dbus-run-session -- <python with gi> k475_a7_collab.py <gridline-app> <song> <out dir> <at-spi-bus-launcher>
import json
import os
import re
import shutil
import subprocess
import sys
import time

import gi

gi.require_version("Atspi", "2.0")
from gi.repository import Atspi  # noqa: E402

APP, SONG, OUT, LAUNCHER = sys.argv[1:5]
failures = []


def ok(cond, msg):
    print(("ok - " if cond else "FAIL: ") + msg, flush=True)
    if not cond:
        failures.append(msg)


def a11y_enabled(on):
    subprocess.run(["dbus-send", "--session", "--print-reply", "--dest=org.a11y.Bus", "/org/a11y/bus",
                    "org.freedesktop.DBus.Properties.Set", "string:org.a11y.Status", "string:IsEnabled",
                    "variant:boolean:%s" % ("true" if on else "false")], check=True, capture_output=True)


class App:
    def __init__(self, who, song, reader):
        self.who = who
        cfg = os.path.join(OUT, "cfg" + who)
        os.makedirs(os.path.join(cfg, "gridline"))
        os.makedirs(os.path.join(cfg, "home"))
        values = {"ui.layoutChosen": True, "ui.layout": "studio", "keys.profile": "studio", "ui.menuStyle": "studio",
                  "a11y.announceCollab": True}
        with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
            json.dump({"format": "gridline-settings", "values": values}, f)
        self.live = os.path.join(OUT, "live%s.txt" % who)
        start = os.path.join(OUT, "start%s.txt" % who)
        with open(start, "w") as f:
            f.write("4 toasts clear\n")
        env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all",
                   GRIDLINE_REDUCED_MOTION="1", GRIDLINE_CONFIG_HOME=cfg, HOME=os.path.join(cfg, "home"))
        if reader:
            env.pop("GRIDLINE_NO_SCREEN_READER", None)
        else:
            env["GRIDLINE_NO_SCREEN_READER"] = "1"
        self.outp = os.path.join(OUT, "out%s.log" % who)
        self.out = open(self.outp, "w")
        args = [APP] + ([song] if song else []) + ["--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16",
                                                   "--size", "1920x900", "--layout", "studio", "--dev-input", start,
                                                   "--dev-input-live", self.live]
        self.proc = subprocess.Popen(args, env=env, stdout=self.out, stderr=subprocess.STDOUT)
        end = time.time() + 120
        while time.time() < end and "SCREEN_READER" not in self.text():
            if self.proc.poll() is not None:
                raise RuntimeError("gridline-app (%s) exited (%s)" % (who, self.proc.returncode))
            self.send("a11y reader")
            time.sleep(0.1)

    def text(self):
        with open(self.outp, errors="replace") as f:
            return f.read()

    def send(self, *lines, timeout=60):
        tmp = self.live + ".tmp"
        with open(tmp, "w") as f:
            f.write("".join("0 %s\n" % ln for ln in lines))
        os.rename(tmp, self.live)
        end = time.time() + timeout
        while os.path.exists(self.live):
            if self.proc.poll() is not None:
                raise RuntimeError("gridline-app (%s) exited (%s)" % (self.who, self.proc.returncode))
            if time.time() > end:
                raise RuntimeError("%s's app stopped reading its input" % self.who)
            time.sleep(0.005)

    def ask(self, cmd, pat, seconds=20):
        n = len(self.text())
        self.send(cmd)
        end = time.time() + seconds
        while time.time() < end:
            m = re.search(pat, self.text()[n:])
            if m:
                return m
            time.sleep(0.02)
        raise RuntimeError("%s: no answer to %s" % (self.who, cmd))

    def tempo(self):
        return float(self.ask("tempo", r"tempo frame \d+: ([0-9.]+)").group(1))

    def volume(self):  # the master volume as the app's tree shows it (percent; the tree may still be collecting)
        end = time.time() + 20
        while True:
            m = self.ask("a11y tree find topBar/masterVolume", r"(?s)(.*?)A11Y_TREE find done").group(1)
            v = re.search(r"node id=topBar/masterVolume role=slider name=Volume value=(\d+)% states=", m)
            if v or time.time() > end:
                break
            time.sleep(0.2)
        if not v:
            dump = os.path.join(OUT, "tree%s.tsv" % self.who)
            self.ask("a11y tree dump " + dump, r"A11Y_TREE dump (ok|failed)")
            raise RuntimeError("%s: the tree has no master volume (see %s)" % (self.who, dump))
        return int(v.group(1))

    def reader(self):
        m = self.ask("a11y reader", r"SCREEN_READER platform=(\S+) listening=(\d) sent=(\d+) full=(\d+) nodes=(\d+)")
        return {"platform": m.group(1), "listening": int(m.group(2)), "sent": int(m.group(3)), "full": int(m.group(4)),
                "nodes": int(m.group(5))}

    def quit(self):
        if self.proc.poll() is None:
            try:
                self.send("quit discard", timeout=10)
            except RuntimeError:
                pass
            try:
                self.proc.wait(30)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                ok(False, "%s's app quit (it had to be killed)" % self.who)
        ok(self.proc.returncode == 0, "%s's app quit cleanly (%s)" % (self.who, self.proc.returncode))


def walk(root, budget=20000):
    out, todo = [], [root]
    while todo and len(out) < budget:
        o = todo.pop(0)
        out.append(o)
        try:
            n = o.get_child_count()
        except Exception:
            continue
        for i in range(n):
            try:
                c = o.get_child_at_index(i)
            except Exception:
                c = None
            if c is not None:
                todo.append(c)
    return out


def name(o):
    try:
        return o.get_name() or ""
    except Exception:
        return ""


def role(o):
    try:
        return o.get_role()
    except Exception:
        return None


def desc(o):
    try:
        return o.get_description() or ""
    except Exception:
        return ""


def windows_of(pid):
    desk = Atspi.get_desktop(0)
    out = []
    for i in range(desk.get_child_count()):
        app = desk.get_child_at_index(i)
        if app is None:
            continue
        try:
            if app.get_process_id() != pid:
                continue
        except Exception:
            continue
        for j in range(app.get_child_count()):
            w = app.get_child_at_index(j)
            if w is not None and name(w) == "Gridline":
                out.append(w)
    return out


def until(cond, seconds=30, step=0.2):
    end = time.time() + seconds
    v = cond()
    while not v and time.time() < end:
        time.sleep(step)
        v = cond()
    return v


def main():
    shutil.rmtree(OUT, ignore_errors=True)
    os.makedirs(OUT)
    shutil.copy(SONG, os.path.join(OUT, "song.gridline.json"))
    bus = subprocess.Popen([LAUNCHER, "--launch-immediately"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    apps = []
    try:
        until(lambda: "true" in subprocess.run(["dbus-send", "--session", "--print-reply", "--dest=org.freedesktop.DBus",
                                                "/org/freedesktop/DBus", "org.freedesktop.DBus.NameHasOwner", "string:org.a11y.Bus"],
                                               capture_output=True, text=True).stdout, 20, 0.1)
        a11y_enabled(False)
        Atspi.init()
        sam = App("Sam", None, True)
        apps.append(sam)
        alex = App("Alex", os.path.join(OUT, "song.gridline.json"), False)
        apps.append(alex)
        run(alex, sam)
    finally:
        for a in reversed(apps):
            a.quit()
        bus.terminate()
        try:
            bus.wait(10)
        except subprocess.TimeoutExpired:
            bus.kill()


def run(alex, sam):
    invite = os.path.join(OUT, "invite.txt")
    alex.send("tempo 123")
    alex.send("collab profile Alex")
    alex.send("collab new \"%s\"" % os.path.join(OUT, "Alex", "Song"))
    alex.send("collab invite \"%s\"" % invite)
    sam.send("collab profile Sam")
    sam.send("collab join \"%s\" \"%s\"" % (invite, os.path.join(OUT, "Sam", "Song")))
    joined = until(lambda: abs(sam.tempo() - 123.0) < 1e-6, 240, 0.5)
    ok(joined, "Sam joined Alex's project (Sam's tempo is Alex's 123)")
    if not joined:
        print(sam.text()[-3000:])
        return

    a11y_enabled(True)
    r = until(lambda: (lambda r: r if r["listening"] and r["full"] >= 1 else None)(sam.reader()), 30)
    ok(bool(r), "Sam's bridge listens and has sent the whole tree (%s)" % r)
    ok(alex.reader()["listening"] == 0, "Alex's app has no reader (nothing listens there)")
    alex.send("a11y tree on")  # Alex's own tree (dev), for reading Alex's values the same way

    wins = until(lambda: windows_of(sam.proc.pid), 20)
    ok(len(wins or []) == 1 and not windows_of(alex.proc.pid), "the client finds Sam's window, and none of Alex's")
    if not wins:
        return
    win = wins[0]

    def slider(n):
        return [o for o in walk(win) if role(o) == Atspi.Role.SLIDER and name(o) == n]

    # the collaboration controls in Sam's top bar are named: each person's chip, the chat button
    def unnamed_buttons():
        return [o for o in walk(win) if role(o) in (Atspi.Role.PUSH_BUTTON, Atspi.Role.TOGGLE_BUTTON) and not name(o)]
    ok(not unnamed_buttons(), "no button in Sam's window is unnamed in a collaborative project (%d unnamed)" % len(unnamed_buttons()))
    if unnamed_buttons():
        dump = os.path.join(OUT, "treeSam.tsv")
        sam.ask("a11y tree dump " + dump, r"A11Y_TREE dump (ok|failed)")
        with open(dump, encoding="utf-8") as fh:
            print("note - unnamed in Sam's tree: %s" % [l.split("\t")[1:3] + l.split("\t")[-1:] for l in fh
                                                          if len(l.split("\t")) > 3 and l.split("\t")[2] in ("button", "toggle") and not l.split("\t")[3]])
    names = [name(o) for o in walk(win) if role(o) in (Atspi.Role.PUSH_BUTTON, Atspi.Role.TOGGLE_BUTTON)]
    ok("Alex" in names and "Sam (you)" in names, "each collaborator's chip reads their name: Alex, Sam (you) (%s)" %
       [n for n in names if n.startswith(("Alex", "Sam"))])
    ok("Chat" in names, "the chat button reads Chat")
    rows = [name(o) for o in walk(win) if role(o) == Atspi.Role.LIST_ITEM and name(o).startswith(("Alex", "Sam"))]
    ok("Alex, admin" in rows and "Sam, you" in rows, "the Collaboration panel's people read as who they are (%s)" % rows)

    vol = until(lambda: slider("Volume"), 10)
    ok(bool(vol), "the master volume is a slider named Volume")
    if not vol:
        return
    vol = vol[0]
    a0 = alex.volume()
    v0 = round(Atspi.Value.get_current_value(vol) * 100)
    ok(v0 == a0, "Sam's reader reads Alex's master volume (%d%%, Alex %d%%)" % (v0, a0))

    met = [o for o in walk(win) if name(o) == "Metronome" and role(o) == Atspi.Role.TOGGLE_BUTTON]
    ok(len(met) == 1, "the Metronome is one node")
    if not met:
        return
    Atspi.Component.grab_focus(met[0])

    def focused():
        return [name(o) for o in walk(win) if o.get_state_set().contains(Atspi.StateType.FOCUSED)]
    f = until(lambda: focused() == ["Metronome"], 10)
    ok(bool(f), "the reader moved keyboard focus to the Metronome (%s)" % focused())
    st0 = sam.ask("a11y state", r"A11Y_STATE on=(\d) pane=(.*?) item=(\d+)")
    edits0 = int(sam.ask("collab remote-edits", r"collab remote-edits (\d+)").group(1))

    # Alex edits: the tempo, then the master volume (a value Sam's song does not have yet).
    alex.send("tempo 131")
    target = 50 if a0 != 50 else 60
    with open(SONG, encoding="utf-8") as f:
        master = json.load(f)["mixer"][0]["id"]
    alex.send("setparam %d 0 %g" % (master, target / 100.0))  # the master track's Volume (MixerParam 0), one undo step
    got = until(lambda: alex.volume() == target, 10)
    ok(bool(got), "Alex set the master volume to %d%% (Alex's app shows %d%%)" % (target, alex.volume()))
    seen = until(lambda: round(Atspi.Value.get_current_value(vol) * 100) == target, 60, 0.3)
    ok(bool(seen), "Sam's reader reads the new master volume (%d%%, Alex's %d%%)" % (round(Atspi.Value.get_current_value(vol) * 100), target))
    ok(until(lambda: abs(sam.tempo() - 131.0) < 1e-6, 30, 0.3), "Sam's song has Alex's new tempo 131")
    tempo = until(lambda: slider("Tempo"), 10)
    ok(len(tempo or []) == 1, "the tempo is a slider named Tempo")
    if tempo:
        tempo = tempo[0]
        got = until(lambda: Atspi.Value.get_current_value(tempo) == 131.0 and desc(tempo).startswith("131.000"), 20, 0.3)
        ok(bool(got), "Sam's reader reads the new tempo: %g, described %r" % (Atspi.Value.get_current_value(tempo), desc(tempo)))

    edits = int(sam.ask("collab remote-edits", r"collab remote-edits (\d+)").group(1))
    ok(edits > edits0, "Sam's app saw Alex's edits as remote edits (%d -> %d)" % (edits0, edits))
    def announced():
        hosts = [o for o in walk(win) if name(o) == "Announcements"]
        kids = [hosts[0].get_child_at_index(i) for i in range(hosts[0].get_child_count())] if hosts else []
        return [name(o) for o in kids if o is not None and name(o).startswith("Alex edited")]
    said = until(announced, 15, 0.3)
    ok(bool(said), "the collaborator's edit is announced to Sam's reader (%s)" % said)

    ok(focused() == ["Metronome"], "keyboard focus stays on the Metronome through Alex's edits (%s)" % focused())
    st1 = sam.ask("a11y state", r"A11Y_STATE on=(\d) pane=(.*?) item=(\d+)")
    ok(st1.groups() == st0.groups(), "the app's own control focus is where the reader put it (%s, was %s)" % (st1.groups(), st0.groups()))

    # Sam's reader sets the master volume: Alex's song follows.
    back = 70 if target != 70 else 80
    Atspi.Value.set_current_value(vol, back / 100.0)
    ok(until(lambda: sam.volume() == back, 10), "Sam's reader set Sam's master volume to %d%%" % back)
    ok(until(lambda: alex.volume() == back, 60, 0.3), "Alex's song follows the reader's edit (%d%%)" % alex.volume())
    if tempo:  # and the tempo, set by the reader as typed
        Atspi.Value.set_current_value(tempo, 140.5)
        ok(until(lambda: abs(sam.tempo() - 140.5) < 1e-6, 10), "Sam's reader set the tempo to 140.5 (%g)" % sam.tempo())
        ok(until(lambda: abs(alex.tempo() - 140.5) < 1e-6, 60, 0.3), "Alex's song follows: tempo %g" % alex.tempo())
        # each value a reader sets is one undo step: two sets, one undo, the first is back (not the tempo before both)
        Atspi.Value.set_current_value(tempo, 150.25)
        ok(until(lambda: abs(sam.tempo() - 150.25) < 1e-6, 10), "Sam's reader set the tempo to 150.25 (%g)" % sam.tempo())
        sam.send("undo")
        ok(until(lambda: abs(sam.tempo() - 140.5) < 1e-6, 10), "one undo step takes back the reader's last tempo only (%g)" % sam.tempo())


if __name__ == "__main__":
    try:
        main()
    except RuntimeError as e:
        ok(False, str(e))
    print("FAILED: %d" % len(failures) if failures else "all passed", flush=True)
    sys.exit(1 if failures else 0)
