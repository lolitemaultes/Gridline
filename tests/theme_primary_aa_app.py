#!/usr/bin/env python3
"""Gridline - "theme: Light primary buttons take dark text (AA)": every control style's primary button, at rest,
hovered and held, in Dark and Light, drawn by the app's own painters (the dev style gallery, --gallery <style>),
measured from the frame: the label reads at WCAG AA (4.5:1) on its face.

For each button the face is the most common colour inside it (away from its edge), the label the pixel with the
highest contrast to that face (a glyph's core); the ratio of the two is what a reader sees.
Usage: theme_primary_aa_app.py <gridline-app> <out dir>
"""
import collections
import os
import re
import shutil
import subprocess
import sys

STYLES = ["slate", "graphite", "hairline", "lumen", "classic"]


def read_ppm(path):
    with open(path, "rb") as f:
        data = f.read()
    fields, i = [], 0
    while len(fields) < 4:
        while data[i:i + 1].isspace():
            i += 1
        j = i
        while not data[j:j + 1].isspace():
            j += 1
        fields.append(data[i:j])
        i = j
    i += 1
    return int(fields[1]), int(fields[2]), data[i:]


def lum(c):
    def ch(v):
        v /= 255.0
        return v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4
    return 0.2126 * ch(c[0]) + 0.7152 * ch(c[1]) + 0.0722 * ch(c[2])


def ratio(a, b):
    la, lb = sorted((lum(a), lum(b)), reverse=True)
    return (la + 0.05) / (lb + 0.05)


def measure(img, scale, rect):
    w, h, px = img
    x0, y0, x1, y1 = [int(v) * scale for v in rect]
    pix = []
    for y in range(y0 + 3 * scale, y1 - 3 * scale):
        for x in range(x0 + 3 * scale, x1 - 3 * scale):
            o = (y * w + x) * 3
            pix.append((px[o], px[o + 1], px[o + 2]))
    face = collections.Counter(pix).most_common(1)[0][0]
    text = max(pix, key=lambda p: ratio(p, face))
    return face, text, ratio(face, text)


def main():
    app, out = sys.argv[1], sys.argv[2]
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    fails, worst = [], (99.0, "")
    for style in STYLES:
        for theme in ("dark", "light"):
            tag = "%s_%s" % (style, theme)
            cfg = os.path.join(out, "cfg_" + tag)
            os.makedirs(cfg)
            env = dict(os.environ, GRIDLINE_CONFIG_HOME=cfg, HOME=cfg, GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all",
                       SDL_AUDIODRIVER="dummy")
            ppm = os.path.join(out, tag + ".ppm")
            args = [app, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "1440x900", "--frames", "8", "--gallery", style,
                    "--screenshot", ppm] + (["--light"] if theme == "light" else [])
            r = subprocess.run(args, env=env, capture_output=True, text=True, timeout=300, stdin=subprocess.DEVNULL)
            m = re.search(r"gallery primary (\d+) (\d+) (\d+) (\d+) pressed (\d+) (\d+) (\d+) (\d+) on .*? hovered (\d+) (\d+) (\d+) (\d+)", r.stdout)
            if r.returncode != 0 or not m or not os.path.exists(ppm):
                fails.append("%s: the gallery did not draw (rc %d)" % (tag, r.returncode))
                continue
            g = [int(v) for v in m.groups()]
            img = read_ppm(ppm)
            scale = max(1, img[0] // 1440)
            for state, rect in (("rest", g[0:4]), ("held", g[4:8]), ("hovered", g[8:12])):
                face, text, c = measure(img, scale, rect)
                line = "%s %s: label #%02X%02X%02X on face #%02X%02X%02X, %.2f:1" % (tag, state, *text, *face, c)
                print(("ok " if c >= 4.5 else "FAIL: ") + line)
                if c < worst[0]:
                    worst = (c, line)
                if c < 4.5:
                    fails.append(line)
    print("worst: %s" % worst[1])
    print("primary label contrast: %d failures" % len(fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
