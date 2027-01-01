#!/usr/bin/env python3
"""Gridline - K-536 (user 2026-12-22): plugin switches show their whole names and one height.

Sub Focus, Analyzer and Tracer are drawn in English, German, Spanish, French, Japanese and Brazilian Portuguese at 100 and
200 %. The toggle draw-log says for every On/Off control whether its name is drawn whole ("fit ... ok|cut"), and how
high each Off | On pair is, so:
  - no On/Off name is cut (Tracer: in English; its longer names in de, es and fr need a wider section, K-536 step B);
  - every Off | On pair of the Analyzer's bottom section is as high as the others;
  - Tracer's filter options are drawn as parts of one joined switch (its cells touch), not as separate buttons.
  python3 k536_switch_rows_app.py <gridline-app> <out dir>
"""
import os
import re
import shutil
import subprocess
import sys

LANGS = ["en", "de", "es", "fr", "ja", "pt_BR"]


def run(app, out, ty, lang, scale):
    d = os.path.join(out, f"{ty}_{lang}_{scale}")
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, "home"))
    keys = os.path.join(d, "keys.txt")
    with open(keys, "w") as f:
        f.write("30 togglelog shot\n34 quit discard\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_PLUGIN_WINDOW_SIZE="1", GRIDLINE_LANG=lang,
               GRIDLINE_CONFIG_HOME=d, HOME=os.path.join(d, "home"))
    r = subprocess.run([app, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--frames", "60", "--size", "1440x900",
                        "--scale", str(scale), "--plugin", ty, "--dev-input", keys], env=env, capture_output=True, text=True, timeout=300)
    with open(os.path.join(d, "run.out"), "w") as f:
        f.write(r.stdout + r.stderr)
    return r.stdout + r.stderr


def main():
    app, out = sys.argv[1], sys.argv[2]
    bad = 0

    def expect(ok, what):
        nonlocal bad
        print(("ok - " if ok else "FAIL - ") + what)
        bad += not ok

    for ty in ("gl.lowlift", "gl.analyzer", "gl.delay"):
        for lang in LANGS:
            for scale in (1, 2) if lang in ("en", "de") else (1,):
                log = run(app, out, ty, lang, scale)
                fits = re.findall(r'^\s+fit dusk::onOff "(.*)" (ok|cut)\b', log, re.M)
                name = f"{ty} {lang} {scale * 100} %"
                expect(len(fits) >= 2, f"{name}: the switches are drawn ({len(fits)} names)")
                cut = [f[0] for f in fits if f[1] == "cut"]
                if ty != "gl.delay" or lang == "en":
                    expect(not cut, f"{name}: every name is whole" + (f" (cut: {', '.join(cut)})" if cut else ""))
                hs = {float(m) for m in re.findall(r"^\s+pairheight dusk::onOff ([\d.]+)$", log, re.M)}
                expect(hs and max(hs) <= 26 * scale + 0.5, f"{name}: every Off | On pair has the normal height ({sorted(hs)})")
                if ty == "gl.delay":
                    m = re.search(r"^togglelog shot: (.*)$", log, re.M)
                    n = re.search(r"\[dusk::lg::face:(\d+)", m[1]) if m else None
                    expect(bool(m) and not n, f"{name}: no choice drawn as separate buttons ({n[1] if n else 0})")
    print("k536 switch rows:", "all passed" if not bad else f"{bad} failed")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
