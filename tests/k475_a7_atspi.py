#!/usr/bin/env python3
# Gridline - K-475 A7a: the screen-reader bridge on Linux, read by a real AT-SPI client (the library Orca uses,
# gi.repository.Atspi), in a private D-Bus session with the system's AT-SPI bus (at-spi-bus-launcher).
# The app runs hidden (isolated config folder and HOME, SDL's dummy audio driver, Studio), driven while it runs
# (--dev-input-live):
#  * no client: nothing listens, nothing is collected (the tree stays empty, no update is sent);
#  * accessibility switched on (org.a11y.Status IsEnabled): the bridge starts, sends the whole tree once, then
#    what changes;
#  * the client finds the app's window ("Gridline"), the transport's Play button (a push button), a slider with
#    its value, range and name, and the control that has the keyboard focus (after Ctrl+F6 and Tab to a knob: the
#    same control the app's own keyboard model reports);
#  * an error notification is a live node under "Announcements" with the error's words;
#  * K-475 A7b, the reader acts: it presses Play / pause (the transport plays, as a click would: "Playing" is
#    announced), sets the master volume (the app shows 100%, one undo step brings back 80%), and moves keyboard focus
#    to the Metronome (the app's own control focus follows); text takes no action;
#  * K-475 A7d, a detached window: the Mixer popped out into its own OS window is a second window of the app for the
#    reader, named Mixer, holding the Mixer's controls (no longer under the main window); focus moved to one of them
#    from the reader lands there (the app's control focus is in the Mixer); docked back, the window is gone;
#  * K-475 sweep, menu rows: the reader presses View > Playlist (a check item read from the menu tree): the Playlist
#    is hidden (the app's menu shows it unchecked), pressed again it is back;
#  * K-475 sweep, grids: the reader presses the playlist's Arrangement: keyboard focus on it, Enter at its cursor
#    (the current pattern placed in the cursor's cell, as the keys would), one undo step takes it out again;
#  * K-475 value text (Linux: AT-SPI reads a slider's number only): the value as the app shows it leads each slider's
#    description: the master Volume reads "80%", then "100%" once set to 1.0; the master compressor's Threshold
#    reads its dB text; the mixer inspector's input trim (an ImGui drag) reads "+0.0 dB"; a step as Orca makes it (the current value plus the minimum increment) moves the number and
#    the shown text as the app's own step would, up and down, one undo step back each;
#  * accessibility switched off: the bridge stops and nothing more is sent;
#  * the app quits cleanly.
#   dbus-run-session -- <python with gi> k475_a7_atspi.py <gridline-app> <song> <out dir> <at-spi-bus-launcher>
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
    def __init__(self):
        shutil.rmtree(OUT, ignore_errors=True)
        cfg = os.path.join(OUT, "cfg")
        os.makedirs(os.path.join(cfg, "gridline"))
        os.makedirs(os.path.join(cfg, "home"))
        with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
            json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": "studio"}}, f)
        shutil.copy(SONG, os.path.join(OUT, "song.gridline.json"))
        self.live = os.path.join(OUT, "live.txt")
        start = os.path.join(OUT, "start.txt")
        with open(start, "w") as f:
            f.write("4 toasts clear\n")
        env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all",
                   GRIDLINE_REDUCED_MOTION="1", GRIDLINE_CONFIG_HOME=cfg, HOME=os.path.join(cfg, "home"))
        env.pop("GRIDLINE_NO_SCREEN_READER", None)
        self.outp = os.path.join(OUT, "out.log")
        self.out = open(self.outp, "w")
        self.proc = subprocess.Popen([APP, os.path.join(OUT, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--no-update-check",
                                      "--fixed-dt", "16", "--size", "1440x900", "--layout", "studio", "--dev-input", start,
                                      "--dev-input-live", self.live], env=env, stdout=self.out, stderr=subprocess.STDOUT)
        end = time.time() + 120
        while time.time() < end and "SCREEN_READER" not in self.text():
            if self.proc.poll() is not None:
                raise RuntimeError("gridline-app exited (%s)" % self.proc.returncode)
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
                raise RuntimeError("gridline-app exited (%s)" % self.proc.returncode)
            if time.time() > end:
                raise RuntimeError("the app stopped reading its input")
            time.sleep(0.005)

    def ask(self, cmd, pat):
        n = len(self.text())
        self.send(cmd)
        end = time.time() + 20
        while time.time() < end:
            m = re.search(pat, self.text()[n:])
            if m:
                return m
            time.sleep(0.02)
        raise RuntimeError("no answer to " + cmd)

    def reader(self):
        m = self.ask("a11y reader", r"SCREEN_READER platform=(\S+) listening=(\d) sent=(\d+) full=(\d+) nodes=(\d+)(?: actions=\d+ windows=(\d+))?")
        return {"platform": m.group(1), "listening": int(m.group(2)), "sent": int(m.group(3)), "full": int(m.group(4)),
                "nodes": int(m.group(5)), "windows": int(m.group(6)) if m.group(6) else None}

    def wait_reader(self, cond, seconds=30):
        end = time.time() + seconds
        r = self.reader()
        while time.time() < end and not cond(r):
            time.sleep(0.2)
            r = self.reader()
        return r


def walk(root, budget=20000):
    """Every accessible under `root`, breadth first (at most `budget`)."""
    out, todo = [], [root]
    while todo and len(out) < budget:
        o = todo.pop(0)
        out.append(o)
        try:
            n = o.get_child_count()
        except Exception:  # a node that went away while read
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


def gridline_window():
    desk = Atspi.get_desktop(0)
    for i in range(desk.get_child_count()):
        app = desk.get_child_at_index(i)
        if app is None:
            continue
        for j in range(app.get_child_count()):
            w = app.get_child_at_index(j)
            if w is not None and name(w) == "Gridline":
                return app, w
    return None, None


def main():
    proc = subprocess.Popen([LAUNCHER, "--launch-immediately"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        end = time.time() + 20
        while time.time() < end:
            r = subprocess.run(["dbus-send", "--session", "--print-reply", "--dest=org.freedesktop.DBus", "/org/freedesktop/DBus",
                                "org.freedesktop.DBus.NameHasOwner", "string:org.a11y.Bus"], capture_output=True, text=True)
            if "true" in r.stdout:
                break
            time.sleep(0.1)
        a11y_enabled(False)
        Atspi.init()
        app = App()
        try:
            run(app)
        finally:
            if app.proc.poll() is None:
                try:
                    app.send("quit discard", timeout=10)
                except RuntimeError:
                    pass
                try:
                    app.proc.wait(30)
                except subprocess.TimeoutExpired:
                    app.proc.kill()
                    ok(False, "the app quit (it had to be killed)")
            ok(app.proc.returncode == 0, "the app quit cleanly (%s)" % app.proc.returncode)
    finally:
        proc.terminate()
        try:
            proc.wait(10)
        except subprocess.TimeoutExpired:
            proc.kill()


def run(app):
    r = app.reader()
    ok(r["platform"] == "accesskit_unix", "the bridge is built in: %s" % r["platform"])
    ok(r["listening"] == 0 and r["sent"] == 0, "no screen reader: nothing listens, nothing is sent (%s)" % r)
    m = app.ask("a11y tree count", r"A11Y_TREE nodes=(\d+)")
    ok(int(m.group(1)) == 0, "no screen reader: the tree is not collected (nodes=%s)" % m.group(1))

    a11y_enabled(True)
    r = app.wait_reader(lambda r: r["listening"] and r["full"] >= 1 and r["sent"] >= 2)
    ok(r["listening"] == 1, "accessibility on: the bridge listens")
    ok(r["full"] == 1, "the whole tree is sent once (%d full updates)" % r["full"])
    ok(r["sent"] >= 2 and r["nodes"] > 200, "then what changes (%d updates, %d nodes)" % (r["sent"], r["nodes"]))

    _, win = gridline_window()
    end = time.time() + 20
    while win is None and time.time() < end:
        time.sleep(0.2)
        _, win = gridline_window()
    ok(win is not None, "the client finds the app's window, named Gridline")
    if win is None:
        return
    ok(role(win) == Atspi.Role.FRAME or role(win) == Atspi.Role.WINDOW, "it is a window (%s)" % role(win))
    nodes = walk(win)
    ok(len(nodes) > 200, "the client reads the tree under it (%d nodes)" % len(nodes))
    plays = [o for o in nodes if name(o) == "Play / pause" and role(o) in (Atspi.Role.PUSH_BUTTON, Atspi.Role.TOGGLE_BUTTON)]
    ok(len(plays) == 1, "the transport's play button is a button named Play / pause (%d)" % len(plays))
    sliders = []
    for o in nodes:
        if role(o) != Atspi.Role.SLIDER or not name(o):
            continue
        v = o.get_value_iface() if hasattr(o, "get_value_iface") else None
        if v is None:
            try:
                v = o.get_value()
            except Exception:
                v = None
        if v is not None:
            sliders.append((o, v))
    ok(len(sliders) > 5, "sliders carry a value (%d)" % len(sliders))
    vol = [(o, v) for o, v in sliders if name(o) == "Volume"]
    ok(len(vol) >= 1, "the master volume is a slider named Volume")
    if vol:
        o, v = vol[0]
        cur, lo, hi = v.get_current_value(), v.get_minimum_value(), v.get_maximum_value()
        m = app.ask("a11y tree find topBar/masterVolume", r"A11Y_TREE node id=topBar/masterVolume role=slider name=Volume value=(\d+)% states=")
        ok(lo == 0 and hi == 1.25 and round(cur * 100) == int(m.group(1)),
           "its value, range and number: %g in %g..%g, as the app shows %s%%" % (cur, lo, hi, m.group(1)))

    for _ in range(3):  # Ctrl+F6 three times: the top bar, the browser, the channel rack (one step a frame)
        app.send("mod ctrl 1")
        app.send("key f6")
        app.send("mod ctrl 0")
    app.send("a11y tabknob")
    st = app.ask("a11y state", r"A11Y_STATE on=(\d) pane=(.*?) item=(\d+)")
    ok(st.group(1) == "1" and st.group(2) == "Channel rack", "the app's keyboard focus is on a Channel rack control (%s)" % st.group(2))
    sent = app.reader()["sent"]
    app.wait_reader(lambda r: r["sent"] > sent + 2, 10)
    focused = []
    end = time.time() + 15
    while time.time() < end:  # Tab steps over a few frames: until the focus has reached the knob
        focused = [o for o in walk(win) if o.get_state_set().contains(Atspi.StateType.FOCUSED)]
        if len(focused) == 1 and role(focused[0]) == Atspi.Role.SLIDER:
            break
        time.sleep(0.3)
    ok(len(focused) == 1, "exactly one control is focused for the client (%d)" % len(focused))
    dump = os.path.join(OUT, "focus.tsv")
    app.ask("a11y tree dump " + dump, r"A11Y_TREE dump (ok|failed)")
    with open(dump, encoding="utf-8") as f:
        mine = [l.split("\t")[1:5] for l in f if "focused" in l.split("\t")[5:6]]
    print("note - focused in the app's tree: %s" % mine)
    if focused:
        f = focused[0]
        ok(role(f) == Atspi.Role.SLIDER and name(f) != "", "the focused control is the knob, a named slider (%s, %r)" % (role(f), name(f)))
        m = app.ask("a11y tree find " + name(f), r"A11Y_TREE node id=\S+ role=slider name=.*? value=.*? states=(.*)")
        ok("focused" in m.group(1), "the app's tree has the same control focused (%s)" % m.group(1))

    # K-475 A7b: the reader acts
    app.ask("a11y tree say", r"A11Y_SAY|A11Y_TREE|$")  # (what was said so far is read)
    play = [o for o in walk(win) if name(o) == "Play / pause" and role(o) == Atspi.Role.PUSH_BUTTON]
    if play:
        n_act = Atspi.Action.get_n_actions(play[0])
        ok(n_act == 1 and Atspi.Action.get_action_name(play[0], 0) == "click", "Play / pause offers one action, click (%d)" % n_act)
        pressed = False
        try:
            pressed = Atspi.Action.do_action(play[0], 0)
        except Exception as e:
            print("note - do_action: %s" % e)
        start = len(app.text())
        end = time.time() + 10
        while time.time() < end and not re.search(r"A11Y_SAY \d+ \w+ Playing", app.text()[start:]):
            app.send("a11y tree say")
            time.sleep(0.2)
        said = re.findall(r"A11Y_SAY \d+ \w+ (.*)", app.text()[start:])
        ok(pressed and "Playing" in said, "the reader presses Play / pause: the transport plays (said %s)" % said)
        st = app.ask("a11y state", r"A11Y_STATE on=(\d) pane=(.*?) item=(\d+) nav=(\d+)")
        fs = app.ask("a11y tree find topBar/play", r"A11Y_TREE node id=topBar/play role=\w+ name=.*? value=.*? states=(.*)").group(1)
        ok(st.group(1) == "1" and "topbar" in st.group(2) and "focused" in fs and st.group(4) in ("0", st.group(3)),
           "keyboard focus is on the pressed button, as after Tab and Space (%s; %s)" % (st.group(0), fs))
        app.send("key space")  # stop again: Space presses the focused Play / pause
        ok(not re.search(r"name=Dock back into Gridline", app.ask("a11y tree find Dock back into Gridline", r"(?s)(.*?)A11Y_TREE find done").group(1)),
           "and nothing else was pressed (the Channel rack stays docked)")
    vol = [o for o in walk(win) if name(o) == "Volume" and role(o) == Atspi.Role.SLIDER]
    if vol:
        done = False
        try:
            done = Atspi.Value.set_current_value(vol[0], 1.0)
        except Exception as e:
            print("note - set_current_value: %s" % e)
        shown = ""
        end = time.time() + 10
        while time.time() < end and shown != "100":
            shown = app.ask("a11y tree find topBar/masterVolume", r"name=Volume value=(\d+)% states=").group(1)
            time.sleep(0.2)
        ok(done and shown == "100", "the reader sets the master volume to 1.0: the app shows %s%%" % shown)
        desc = ""
        end = time.time() + 10
        while time.time() < end and not desc.startswith("100%"):
            desc = vol[0].get_description() or ""
            time.sleep(0.2)
        ok(desc.startswith("100%"), "and the reader hears it as shown: %r" % desc)
        app.send("undo")
        end = time.time() + 10
        while time.time() < end and shown != "80":
            shown = app.ask("a11y tree find topBar/masterVolume", r"name=Volume value=(\d+)% states=").group(1)
            time.sleep(0.2)
        ok(shown == "80", "one undo step brings back 80%% (%s%%)" % shown)
        cur = -1
        end = time.time() + 10
        while time.time() < end and abs(cur - 0.8) > 1e-6:
            cur = Atspi.Value.get_current_value(vol[0])
            time.sleep(0.2)
        ok(abs(cur - 0.8) < 1e-6, "and the reader reads 0.8 again (%g)" % cur)
        desc = vol[0].get_description() or ""
        ok(desc.startswith("80%"), "the value as shown leads its description: %r (not just %g)" % (desc, cur))
        # a step as Orca makes it: the current value plus the minimum increment
        inc = Atspi.Value.get_minimum_increment(vol[0])
        ok(inc > 0, "it offers a step (%g)" % inc)
        if inc > 0:
            Atspi.Value.set_current_value(vol[0], cur + inc)
            shown2, desc2, cur2 = "80", desc, cur
            end = time.time() + 10
            while time.time() < end and (shown2 == "80" or not desc2.startswith(shown2 + "%")):
                shown2 = app.ask("a11y tree find topBar/masterVolume", r"name=Volume value=(\d+)% states=").group(1)
                desc2 = vol[0].get_description() or ""
                cur2 = Atspi.Value.get_current_value(vol[0])
                time.sleep(0.2)
            ok(shown2 != "80" and desc2.startswith(shown2 + "%") and abs(cur2 - (cur + inc)) < 1e-6,
               "one step up: %g, shown %s%%, heard %r" % (cur2, shown2, desc2))
            app.send("undo")
            end = time.time() + 10
            while time.time() < end and shown2 != "80":
                shown2 = app.ask("a11y tree find topBar/masterVolume", r"name=Volume value=(\d+)% states=").group(1)
                time.sleep(0.2)
            ok(shown2 == "80", "and one undo step back (%s%%)" % shown2)
            Atspi.Value.set_current_value(vol[0], cur - inc)  # one step down
            shown3, desc3 = "80", ""
            end = time.time() + 10
            while time.time() < end and (shown3 == "80" or not desc3.startswith(shown3 + "%")):
                shown3 = app.ask("a11y tree find topBar/masterVolume", r"name=Volume value=(\d+)% states=").group(1)
                desc3 = vol[0].get_description() or ""
                time.sleep(0.2)
            ok(int(shown3) < 80 and desc3.startswith(shown3 + "%"), "one step down: shown %s%%, heard %r" % (shown3, desc3))
            app.send("undo")
            end = time.time() + 10
            while time.time() < end and shown3 != "80":
                shown3 = app.ask("a11y tree find topBar/masterVolume", r"name=Volume value=(\d+)% states=").group(1)
                time.sleep(0.2)
            ok(shown3 == "80", "and one undo step back (%s%%)" % shown3)
    met = [o for o in walk(win) if name(o) == "Metronome"]
    if met:
        grabbed = False
        try:
            grabbed = Atspi.Component.grab_focus(met[0])
        except Exception as e:
            print("note - grab_focus: %s" % e)
        states = ""
        end = time.time() + 10
        while time.time() < end and "focused" not in states:
            states = app.ask("a11y tree find topBar/metronome", r"A11Y_TREE node id=topBar/metronome role=\w+ name=Metronome value=.*? states=(.*)").group(1)
            time.sleep(0.2)
        st = app.ask("a11y state", r"A11Y_STATE on=(\d) pane=(.*?) item=(\d+)")
        ok(grabbed and "focused" in states and st.group(1) == "1", "the reader moves keyboard focus to the Metronome: the app's control focus follows (%s, %s)" % (states, st.group(2)))
        f = []
        end = time.time() + 10
        while time.time() < end and not (len(f) == 1 and name(f[0]) == "Metronome"):
            f = [o for o in walk(win) if o.get_state_set().contains(Atspi.StateType.FOCUSED)]
            time.sleep(0.3)
        ok(len(f) == 1 and name(f[0]) == "Metronome", "and the reader sees it focused (%s)" % [name(o) for o in f])
        if not (len(f) == 1 and name(f[0]) == "Metronome"):
            dump = os.path.join(OUT, "focus2.tsv")
            app.ask("a11y tree dump " + dump, r"A11Y_TREE dump (ok|failed)")
            with open(dump, encoding="utf-8") as fh:
                print("note - focused in the app's tree: %s" % [l.split("\t")[1:5] for l in fh if "focused" in l.split("\t")[5:6]])

    app.send("notify error Could not read the file")
    said = []
    end = time.time() + 15
    while time.time() < end and not said:
        hosts = [o for o in walk(win) if name(o) == "Announcements"]
        said = [hosts[0].get_child_at_index(i) for i in range(hosts[0].get_child_count())] if hosts else []
        said = [o for o in said if o is not None and "Could not read the file" in name(o)]
        if not said:
            time.sleep(0.3)
    ok(len(said) == 1, "the error is a node under Announcements with its words (%d)" % len(said))
    if said:
        ok(Atspi.Action.get_n_actions(said[0]) == 0, "text takes no action")
    if not said:
        hosts = [o for o in walk(win) if name(o) == "Announcements"]
        print("note - Announcements nodes: %d; their children: %s" % (len(hosts), [name(h.get_child_at_index(i)) for h in hosts
                                                                              for i in range(h.get_child_count())]))
        print("note - " + app.ask("a11y tree say", r"(A11Y_SAY[^\n]*|A11Y_TREE[^\n]*)").group(1))

    # K-475 value text: an ImGui drag field (the mixer inspector's input trim)
    trims = [o for o in walk(win) if name(o).startswith("Input gain before the track's effects") and role(o) == Atspi.Role.SLIDER]
    ok(len(trims) == 1, "the mixer inspector's input trim is a slider for the reader (%d)" % len(trims))
    if trims:
        d = trims[0].get_description() or ""
        ok(d.startswith("+0.0 dB"), "and it is heard as shown: %r" % d)

    # K-475 value text: a dB control (the master's compressor, slot 1)
    app.send("fxopen 0 0")
    thr = []
    end = time.time() + 20
    while time.time() < end and not thr:
        thr = [o for o in walk(win) if name(o) == "Threshold" and role(o) == Atspi.Role.SLIDER]
        if not thr:
            time.sleep(0.5)
    ok(len(thr) >= 1, "the master compressor's Threshold, a slider (%d)" % len(thr))
    if thr:
        m = app.ask("a11y tree find Threshold", r"A11Y_TREE node id=\S+ role=slider name=Threshold value=(.*?) states=")
        shown = m.group(1)
        desc = thr[0].get_description() or ""
        ok("dB" in shown and desc.startswith(shown), "it reads its dB text as the app shows it: %r (the app: %r; the number: %g)"
           % (desc, shown, Atspi.Value.get_current_value(thr[0])))

    # K-475 sweep: a menu row read from the menu tree, pressed
    def view_playlist_states():
        m = app.ask("a11y tree find menuBar/view/playlist", r"A11Y_TREE node id=menuBar/view/playlist role=menuItem name=Playlist value=.*? states=(.*)")
        return m.group(1).strip()

    rows = [o for o in walk(win) if name(o) == "Playlist" and role(o) in (Atspi.Role.CHECK_MENU_ITEM, Atspi.Role.MENU_ITEM)]
    ok(len(rows) == 1, "the reader finds View > Playlist, a menu row (%d)" % len(rows))
    if rows:
        before = view_playlist_states()
        n_act = Atspi.Action.get_n_actions(rows[0])
        pressed = False
        try:
            pressed = Atspi.Action.do_action(rows[0], 0)
        except Exception as e:
            print("note - do_action: %s" % e)
        after = before
        end = time.time() + 10
        while time.time() < end and after == before:
            time.sleep(0.3)
            after = view_playlist_states()
        ok(n_act == 1 and pressed and "checked" in before and "checked" not in after,
           "pressing it runs it: the Playlist is hidden (%r, then %r)" % (before, after))
        rows = [o for o in walk(win) if name(o) == "Playlist" and role(o) in (Atspi.Role.CHECK_MENU_ITEM, Atspi.Role.MENU_ITEM)]
        if rows:
            Atspi.Action.do_action(rows[0], 0)
        again = after
        end = time.time() + 10
        while time.time() < end and "checked" not in again:
            time.sleep(0.3)
            again = view_playlist_states()
        ok("checked" in again, "pressed again, it is back (%r)" % again)

    # K-475 sweep: a grid editor, pressed
    def arrangement():
        m = app.ask("a11y tree find playlist/arrangement", r"A11Y_TREE node id=playlist/arrangement role=grid name=Arrangement value=(.*?) states=(.*)")
        return m.group(1), m.group(2).strip()

    def wait_arrangement(cond, seconds=10):
        v = arrangement()
        end = time.time() + seconds
        while time.time() < end and not cond(v):
            time.sleep(0.3)
            v = arrangement()
        return v

    grids = [o for o in walk(win) if name(o) == "Arrangement" and role(o) in (Atspi.Role.TABLE, Atspi.Role.TREE_TABLE)]
    ok(len(grids) == 1, "the reader finds the playlist's Arrangement, a grid (%d)" % len(grids))
    if grids:
        g = grids[0]
        n_act = Atspi.Action.get_n_actions(g)
        ok(n_act == 1 and Atspi.Action.get_action_name(g, 0) == "click", "it offers one action, click (%d)" % n_act)
        Atspi.Component.grab_focus(g)
        val, states = wait_arrangement(lambda v: v[0] != "")  # (focused, the grid's cursor cell carries the focus: A5)
        st = app.ask("a11y state", r"A11Y_STATE on=(\d) pane=(.*?) item=(\d+)")
        ok(st.group(1) == "1" and st.group(2) == "Playlist" and val != "",
           "focus from the reader: the grid has keyboard focus (%s), its cursor at %r" % (st.group(2), val))
        for _ in range(6):  # the app's own keys: the cursor down to a track with nothing in its first bar
            if val.endswith("empty"):
                break
            app.send("key down")
            val, states = wait_arrangement(lambda v, old=val: v[0] != old, 5)
        ok(val.endswith("empty"), "the cursor on an empty cell (%r)" % val)
        empty = val
        pressed = Atspi.Action.do_action(g, 0)
        val, states = wait_arrangement(lambda v: v[0] != empty)
        ok(pressed and val != empty and not val.endswith("empty"),
           "the reader presses it: Enter at the cursor places the current pattern there (%r, then %r)" % (empty, val))
        app.send("undo")
        val, states = wait_arrangement(lambda v: v[0] == empty)
        ok(val == empty, "one undo step takes it out again (%r)" % val)
        app.send("key escape")

    # K-475 A7d: a detached window
    app.send("detach Mixer 1600 120 900 380")
    r = app.wait_reader(lambda r: "windows" in r and r["windows"] == 2, 20)
    ok(r.get("windows") == 2, "the Mixer popped out: a second adapter (%s)" % r.get("windows"))
    mixer = None
    end = time.time() + 20
    while time.time() < end and mixer is None:
        app_obj, _ = gridline_window()
        if app_obj is not None:
            for j in range(app_obj.get_child_count()):
                w = app_obj.get_child_at_index(j)
                if w is not None and name(w) == "Mixer":
                    mixer = w
        if mixer is None:
            time.sleep(0.3)
    ok(mixer is not None, "the reader finds a second window of the app, named Mixer")
    if mixer is not None:
        ok(role(mixer) in (Atspi.Role.FRAME, Atspi.Role.WINDOW), "it is a window (%s)" % role(mixer))
        mnodes = walk(mixer)
        mslider = [o for o in mnodes if role(o) == Atspi.Role.SLIDER and name(o)]
        ok(len(mnodes) > 10 and len(mslider) > 0, "it holds the Mixer's controls (%d nodes, %d named sliders)" % (len(mnodes), len(mslider)))
        main_names = {name(o) for o in walk(win) if role(o) in (Atspi.Role.PANEL, Atspi.Role.FRAME, Atspi.Role.WINDOW)}
        ok("Mixer" not in main_names, "and the main window no longer holds the Mixer pane")
        if mslider:
            target = mslider[0]
            Atspi.Component.grab_focus(target)
            st = None
            end = time.time() + 10
            while time.time() < end:
                st = app.ask("a11y state", r"A11Y_STATE on=(\d) pane=(.*?) item=(\d+)")
                if st.group(2) == "Mixer":
                    break
                time.sleep(0.2)
            ok(st is not None and st.group(1) == "1" and st.group(2) == "Mixer", "focus from the reader lands in the detached Mixer (%s)" % (st.group(0) if st else ""))
            f = []
            end = time.time() + 10
            while time.time() < end and not f:
                f = [o for o in walk(mixer) if o.get_state_set().contains(Atspi.StateType.FOCUSED)]
                time.sleep(0.3)
            ok(len(f) == 1 and name(f[0]) == name(target), "and the reader sees it focused there (%s)" % [name(o) for o in f])
    app.send("dockback Mixer")
    r = app.wait_reader(lambda r: r.get("windows") == 1, 20)
    ok(r.get("windows") == 1, "docked back: its adapter is gone (%s)" % r.get("windows"))
    gone = True
    app_obj, _ = gridline_window()
    if app_obj is not None:
        gone = not any(app_obj.get_child_at_index(j) is not None and name(app_obj.get_child_at_index(j)) == "Mixer" for j in range(app_obj.get_child_count()))
    ok(gone, "and the reader no longer lists a Mixer window")

    a11y_enabled(False)
    r = app.wait_reader(lambda r: r["listening"] == 0)
    ok(r["listening"] == 0, "accessibility off: the bridge stops listening")
    sent = r["sent"]
    app.send("a11y tabknob")
    time.sleep(1.0)
    r = app.reader()
    ok(r["sent"] == sent, "and sends nothing more (%d, then %d)" % (sent, r["sent"]))


if __name__ == "__main__":
    try:
        main()
    except RuntimeError as e:
        ok(False, str(e))
    if failures:
        print("FAILED: %d" % len(failures))
        sys.exit(1)
    print("all passed")
