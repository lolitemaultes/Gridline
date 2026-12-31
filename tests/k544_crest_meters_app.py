#!/usr/bin/env python3
"""Gridline - K-544 (coordinator 12-18): Crest's band tabs carry each band's gain-reduction meter under the name.
The meter's empty track must read as a meter on every tab, chosen or not, in both themes, with a like contrast
against the tab face: it was the field colour (a dark bar in Dark, all but invisible in Light), so it read as the
underline the user asked to remove.

For each band tab, compares the track's middle with the tab face just beside the track on the same row (WCAG contrast
ratio), in Dark and Light, at 200 %.

    python3 k544_crest_meters_app.py <gridline-app> <outdir>
"""
import os
import re
import shutil
import subprocess
import sys

MIN_RATIO = 1.25    # the track stands off the face
MAX_SPREAD = 1.5    # Dark and Light within a factor 1.5 of each other (like contrast)


def read_ppm(path):
    with open(path, 'rb') as f:
        data = f.read()
    m = re.match(rb'P6\s+(\d+)\s+(\d+)\s+(\d+)\s', data)
    return int(m.group(1)), int(m.group(2)), data[m.end():]


def px(img, x, y):
    w, _, raw = img
    i = (y * w + x) * 3
    return raw[i], raw[i + 1], raw[i + 2]


def lum(c):
    def ch(v):
        v = v / 255.0
        return v / 12.92 if v <= 0.03928 else ((v + 0.055) / 1.055) ** 2.4
    return 0.2126 * ch(c[0]) + 0.7152 * ch(c[1]) + 0.0722 * ch(c[2])


def ratio(a, b):
    la, lb = sorted((lum(a), lum(b)), reverse=True)
    return (la + 0.05) / (lb + 0.05)


def main(argv):
    app, out = argv[1], argv[2]
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    fails, worst = 0, {}
    for theme in ('dark', 'light'):
        d = os.path.join(out, theme)
        os.makedirs(os.path.join(d, 'cfg', 'gridline'))
        os.makedirs(os.path.join(d, 'home'))
        with open(os.path.join(d, 'cfg', 'gridline', 'settings.json'), 'w') as f:
            f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true}}\n')
        ppm = os.path.join(d, 'x.ppm')
        env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_EDITOR_GEO='1',
                   GRIDLINE_CONFIG_HOME=os.path.join(d, 'cfg'), HOME=os.path.join(d, 'home'))
        cmd = [app, '--hidden', '--no-ui-sounds', '--no-update-check', '--plugin', 'gl.master', '--size', '1920x1200', '--scale', '2',
               '--frames', '30', '--screenshot', ppm] + (['--light'] if theme == 'light' else [])
        r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=180)
        rect = canvas = None
        for line in r.stderr.splitlines():
            m = re.match(r'editorrect (\S+) (\S+) (\S+) (\S+)', line)
            if m:
                rect = [float(v) for v in m.groups()]
            m = re.match(r'editorgeo canvas canvas (\S+) (\S+) (\S+) (\S+)', line)
            if m:
                canvas = [float(v) for v in m.groups()]
        if r.returncode != 0 or not os.path.exists(ppm) or not rect or not canvas:
            print(f'FAIL {theme}: gridline-app failed ({r.returncode}) or no canvas trace')
            return 1
        img = read_ppm(ppm)
        win = img[0] / 1920.0                                   # screen px per window px
        k = (rect[2] - rect[0]) / (canvas[2] - canvas[0])       # window px per design px
        sx = lambda v: int(round((rect[0] + v * k) * win))
        sy = lambda v: int(round((rect[1] + v * k) * win))
        tw = 80.0
        ratios = []
        for band in range(4):
            x0 = 22 + band * tw
            track = px(img, sx(x0 + tw * 0.5), sy(98))
            face = px(img, sx(x0 + 5), sy(98))
            ratios.append(ratio(track, face))
        try:  # a marked crop of the tabs for a person to check the sample points (when PIL is there)
            from PIL import Image, ImageDraw
            im = Image.open(ppm).convert('RGB')
            dr = ImageDraw.Draw(im)
            for band in range(4):
                x0 = 22 + band * tw
                for (x, y) in ((sx(x0 + tw * 0.5), sy(98)), (sx(x0 + 5), sy(98))):
                    dr.rectangle((x - 3, y - 3, x + 3, y + 3), outline=(255, 0, 255))
            im.crop((sx(12), sy(60), sx(352), sy(112))).save(os.path.join(d, 'samples.png'))
        except ImportError:
            pass
        worst[theme] = min(ratios)
        ok = worst[theme] >= MIN_RATIO
        print(f'{"PASS" if ok else "FAIL"} {theme}: every band tab\'s meter track stands off its face '
              f'(ratios {", ".join(f"{v:.2f}" for v in ratios)}; at least {MIN_RATIO})')
        fails += 0 if ok else 1
    if len(worst) == 2:
        spread = max(worst.values()) / min(worst.values())
        ok = spread <= MAX_SPREAD
        print(f'{"PASS" if ok else "FAIL"} the meter track\'s contrast is alike in Dark and Light '
              f'(weakest {worst["dark"]:.2f} / {worst["light"]:.2f}, spread {spread:.2f}; at most {MAX_SPREAD})')
        fails += 0 if ok else 1
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
