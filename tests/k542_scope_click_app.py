"""K-542: in the Tracker a click acts on what lies on top: a menu item, a right-click menu, a choice list or a floating window over the
scopes never mutes, solos or marks the channel behind it, nor does a click that only closes a menu. A plain click still works. The same for
the Tempo fields, the channel window's header and the smoothing switch in a graph.
argv: app, work dir, song."""
import json, os, re, shutil, subprocess, sys

app, work, song = sys.argv[1:4]
only = sys.argv[4:]
bad = 0


def ok(cond, what):
    global bad
    print("[%s] %s" % ("ok" if cond else "FAIL", what))
    bad += 0 if cond else 1


def run(name, events, plugin=None):
    d = os.path.join(work, name)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d + "/gridline")
    os.makedirs(d + "/home")
    shutil.copy(song, d + "/song.gridline.json")
    with open(d + "/gridline/settings.json", "w", encoding="utf-8") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": "tracker", "theme.mode": "dark", "tracker.multiEdit": True}}, f)
    with open(d + "/in.txt", "w", encoding="utf-8") as f:
        f.write("5 toasts clear\n" + events + ("112 popuplabels\n" if name in OTHERS else "104 closepopups\n106 closeplugins\n") + "108 move 700 700\n122 docstate\n124 save \"%s/out.gridline.json\"\n" % d)
    env = dict(os.environ, CI="1", SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=d, HOME=d + "/home")
    r = subprocess.run([app] + (["--plugin", plugin] if plugin else [d + "/song.gridline.json"]) + ["--hidden", "--no-ui-sounds", "--no-update-check", "--size", "1440x900", "--frames", "140", "--fixed-dt", "16",
                        "--dev-input", d + "/in.txt", "--screenshot", d + "/x.ppm"], env=env, capture_output=True, text=True, timeout=240)
    with open(d + "/log.txt", "w", encoding="utf-8") as f:
        f.write(r.stdout + r.stderr)
    if "zorder" in events:
        ok(re.search(r"zorder .*front-last \[[^\]]", r.stdout) is not None, name + ": the window lies over the scopes")
    m = re.search(r"docstate modified (\d)", r.stdout)
    ok(r.returncode == 0 and m is not None, name + ": the app ran")
    muted = [i + 1 for i, c in enumerate(json.load(open(d + "/out.gridline.json", encoding="utf-8"))["channels"]) if c.get("muted")]
    if name in OTHERS:
        return d + "/x.ppm", r.stdout + "tempo %g\n" % json.load(open(d + "/out.gridline.json", encoding="utf-8"))["tempo"]
    # a track on for multichannel edit has a red tag at its scope's lower left (12 scopes in the first row, 11 in the second); all are on at first
    with open(d + "/x.ppm", "rb") as f:
        _, size, _, px = f.read().split(b"\n", 3)
    w = int(size.split()[0])
    off = []
    for i in range(23):
        x0, y0 = 7 + 53 * (i % 12), (155, 199)[i // 12]
        red = 0
        for y in range(y0 + 20, y0 + 42):
            for x in range(x0, x0 + 30):
                p = px[3 * (y * w + x) : 3 * (y * w + x) + 3]
                red += p[0] > 180 and p[1] < 110 and p[2] < 110
        if red <= 40 and i + 1 not in muted:
            off.append(i + 1)
    return muted, m is not None and m.group(1) == "1", off


def press(frame, x, y, button=0, hold=3):
    return "%d move %d %d\n%d down %d\n%d up %d\n" % (frame, x, y, frame + 4, button, frame + 4 + hold, button)


def both(frame, x, y):
    return "%d move %d %d\n%d down 0\n%d down 1\n%d up 0\n%d up 1\n" % (frame, x, y, frame + 4, frame + 6, frame + 9, frame + 11)


VIEW = press(10, 203, 11)  # its item Browser lies over scope 5, its empty right side too
WINDOW = VIEW + press(24, 250, 232) + "50 zorder\n"  # the first channel's settings, over scopes 7 to 12 and 19 to 23
# name: (events, what must be muted, taken out of multichannel edit, the project counts as changed (None: the item itself changes it))
CASES = {
    "menu_item": (VIEW + press(40, 230, 181), [], [], False),
    "menu_item_right": (VIEW + press(40, 230, 181, 1), [], [], False),
    "menu_item_both": (VIEW + both(40, 230, 181), [], [], False),
    "context_menu_item": (press(10, 600, 144, 1) + press(40, 635, 186), [], [], False),
    "context_menu_item_right": (press(10, 600, 144, 1) + press(40, 635, 186, 1), [], [], False),
    "choice_list_item": (WINDOW + press(56, 620, 82) + press(76, 620, 186), [], [], None),
    "window_left": (WINDOW + press(60, 380, 195), [], [], False),
    "window_right": (WINDOW + press(60, 380, 195, 1), [], [], False),
    "window_both": (WINDOW + both(60, 380, 195), [], [], False),
    "beside_menu": (VIEW + press(40, 85, 220), [], [], False),
    "beside_menu_right": (VIEW + press(40, 85, 220, 1), [], [], False),
    "beside_menu_both": (VIEW + both(40, 85, 220), [], [], False),
    "beside_context_menu": (press(10, 600, 144, 1) + press(40, 85, 220), [], [], False),
    # and what must go on working
    "plain": (press(40, 137, 180), [3], [], True),
    "after_menu": (VIEW + press(40, 85, 220) + press(60, 137, 180), [3], [], True),
    "same_frame": ("30 move 700 600\n40 move 137 180\n40 down 0\n43 up 0\n", [3], [], True),
    "unfocused": ("20 move 137 180\n24 focuslost\n40 focusgained\n40 down 0\n43 up 0\n", [3], [], True),
    "still_unfocused": ("20 move 137 180\n24 focuslost\n40 down 0\n43 up 0\n", [3], [], True),
    "twice": (press(40, 137, 180) + press(80, 137, 180), [], [], True),
    "right": (press(40, 137, 180, 1), [], [3], False),
    "both": (both(40, 137, 180), [n for n in range(1, 24) if n != 3], [], True),
}


def twice(frame, x, y):
    return "%d move %d %d\n%d down 0\n%d up 0\n%d down 0\n%d up 0\n" % (frame, x, y, frame + 4, frame + 6, frame + 8, frame + 10)


OPEN = VIEW + press(24, 250, 232)
SONG = OPEN + press(50, 97, 259)
MENU, HEADER = '"Type a value..."', '"Hide this header"'
# name: (events, what opens over the page on a plain click, whether it may open here)
OTHERS = {
    "tempo_menu": (VIEW + press(40, 270, 79, 1), MENU, False),
    "tempo_menu_plain": (press(40, 270, 79, 1), MENU, True),
    # the box for typing the tempo, seen in the picture
    "tempo": ("", None, None),
    "tempo_type": (VIEW + twice(40, 270, 79), None, None),
    "tempo_type_plain": (twice(40, 270, 79), None, None),
    "song_tempo_menu": (SONG + press(70, 1112, 402, 1), MENU, False),
    "song_tempo_menu_plain": (press(20, 97, 259) + press(70, 1112, 402, 1), MENU, True),
    "header_menu": (OPEN + press(50, 203, 11) + press(70, 400, 79, 1), HEADER, False),
    "header_menu_plain": (OPEN + press(70, 400, 79, 1), HEADER, True),
    # typed by keyboard in the box a double click opens
    "tempo_typed": (twice(40, 270, 79) + "60 text 151.5\n66 key enter\n", None, None),
    # the smoothing switch of Keyboard Mod's graph, at its place in the window that --plugin opens
    "smooth": ("", None, None),
    "smooth_beside_menu": (VIEW + press(40, 1068, 268), None, None),
    "smooth_plain": (press(40, 1068, 268), None, None),
}


def other(name):
    path, out = run(name, OTHERS[name][0], "gl.keyctl" if name.startswith("smooth") else None)
    m = re.search(r"popuplabels frame \d+ -:(.*)", out)
    with open(path, "rb") as f:
        _, size, _, px = f.read().split(b"\n", 3)
    w = int(size.split()[0])
    x0, x1, y0, y1 = (1058, 1079, 262, 275) if name.startswith("smooth") else (280, 340, 118, 140)
    return (m.group(1) if m else "") + re.search(r"^tempo .*", out, re.M).group(0), b"".join(px[3 * (y * w + x0) : 3 * (y * w + x1)] for y in range(y0, y1))


from concurrent.futures import ThreadPoolExecutor

names = [n for n in only or CASES if n in CASES]
with ThreadPoolExecutor(int(os.environ.get("J", "2"))) as pool:
    for name, (muted, changed, off) in zip(names, pool.map(lambda n: run(n, CASES[n][0]), names)):
        _, want, wantOff, wantChanged = CASES[name]
        ok(muted == want, "%s: muted channels %s (wanted %s)" % (name, muted, want))
        ok(off == wantOff, "%s: taken out of multichannel edit %s (wanted %s)" % (name, off, wantOff))
        ok(wantChanged is None or changed == wantChanged, "%s: the project counts as %s" % (name, "changed" if changed else "unchanged"))
names = [n for n in only or OTHERS if n in OTHERS]
face = {}
with ThreadPoolExecutor(int(os.environ.get("J", "2"))) as pool:
    for name, (rows, chip) in zip(names, pool.map(other, names)):
        _, what, may = OTHERS[name]
        face[name] = chip
        if name == "tempo_typed":
            ok(rows.endswith("tempo 151.5"), "tempo_typed: 151.5 typed, Enter: " + rows)
        if what:
            ok((what in rows) == may, "%s: %s %s" % (name, what, "opened" if what in rows else "stayed shut"))
if "tempo" in face:
    ok(face["tempo_type"] == face["tempo"], "tempo_type: a double click on a menu item opens no box for the tempo behind it")
    ok(face["tempo_type_plain"] != face["tempo"], "tempo_type_plain: a double click on the name opens the box")
if "smooth" in face:
    ok(face["smooth_beside_menu"] == face["smooth"], "smooth_beside_menu: the click that closes the menu leaves the smoothing switch alone")
    ok(face["smooth_plain"] != face["smooth"], "smooth_plain: a plain click turns the switch")
print("%d failed" % bad)
sys.exit(1 if bad else 0)
