"""K-544: the small words at the right of Loupe's cards are whole. The last letter of "selection" is an n: its right stem has as
much ink as its left one, at 100 and 200 %, in Dark and Light, measured in the picture. argv: app, work dir, song."""
import json, os, shutil, subprocess, sys

app, work, song = sys.argv[1:4]
bad = 0


def ok(cond, what):
    global bad
    print("[%s] %s" % ("ok" if cond else "FAIL", what))
    bad += 0 if cond else 1


for mode in ("dark", "light"):
    for scale in (1, 2):
        d = os.path.join(work, "%s_%d" % (mode, scale))
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(d + "/gridline")
        os.makedirs(d + "/home")
        shutil.copyfile(song, d + "/song.gridline.json")
        with open(d + "/gridline/settings.json", "w", encoding="utf-8") as f:
            json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": "studio", "theme.mode": mode, "ui.darkTheme": mode == "dark"}}, f)
        with open(d + "/in.txt", "w", encoding="utf-8") as f:
            f.write("6 toasts clear\n14 move 20 880\n")
        env = dict(os.environ, CI="1", SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_NO_NETWORK="1", GRIDLINE_CONFIG_HOME=d,
                   HOME=d + "/home", GRIDLINE_CRASH_TEST_SENTINEL=d + "/sentinel", GRIDLINE_EDISON_DEMO="1")
        r = subprocess.run([app, d + "/song.gridline.json", "--plugin", "gl.edison", "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size",
                            "%dx%d" % (1440 * scale, 900 * scale), "--ui-scale", str(scale), "--frames", "60", "--dev-input", d + "/in.txt", "--screenshot", d + "/x.ppm",
                            "--align-audit", d + "/a.tsv"], env=env, capture_output=True, text=True, timeout=300)
        rows = []
        if os.path.exists(d + "/a.tsv.texts.tsv"):
            with open(d + "/a.tsv.texts.tsv", encoding="utf-8") as f:
                rows = [c for c in (line.split("\t") for line in f.read().splitlines()) if len(c) >= 9 and "Loupe" in c[0] and c[8] == "selection"]
        what = "%s, %d %%" % (mode, 100 * scale)
        ok(r.returncode == 0 and len(rows) == 1 and os.path.exists(d + "/x.ppm"), "%s: Loupe shows a selected part" % what)
        if len(rows) != 1 or not os.path.exists(d + "/x.ppm"):
            continue
        with open(d + "/x.ppm", "rb") as f:
            _, size, _, px = f.read().split(b"\n", 3)
        w = int(size.split()[0])
        os.remove(d + "/x.ppm")
        x, y, tw, th = (float(v) * scale for v in rows[0][1:5])
        grey = lambda u, v: sum(px[3 * (v * w + u) : 3 * (v * w + u) + 3])
        x1, ys = int(x + tw) + 3 * scale, range(int(y), int(y + th) + scale)
        ground = grey(x1, ys[0])
        ink = [sum(abs(grey(u, v) - ground) for v in ys) for u in range(int(x + tw - tw / 9), x1)]  # the n, column by column
        half = len(ink) // 2 - scale // 2
        left, right = max(ink[:half]), max(ink[half:])
        ok(right >= 0.8 * left, "%s: the n's right stem is whole (%.2f of the left one's ink)" % (what, right / max(1, left)))
print("%d failed" % bad)
sys.exit(1 if bad else 0)
