#!/usr/bin/env python3
# Gridline - K-808: a damaged DAWproject file, whose directory claims an enormous project, is refused with a message and Gridline
# stays open. (It asked for that much memory at once and closed with a crash report.)
#   python3 k808_damaged_dawproject_app.py <gridline-app> <out dir>
import io
import os
import shutil
import struct
import subprocess
import sys
import zipfile

APP, OUT = sys.argv[1:3]
fails = 0


def ok(cond, what):
    global fails
    print(("ok: " if cond else "FAIL: ") + what)
    fails += not cond


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(os.path.join(OUT, "gridline"))
with open(os.path.join(OUT, "gridline", "settings.json"), "w") as f:
    f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "studio"}}\n')

# One small stored entry; the directory's ZIP64 sizes say 2^62 bytes.
b = io.BytesIO()
with zipfile.ZipFile(b, "w", zipfile.ZIP_STORED) as z:
    z.writestr(zipfile.ZipInfo("project.xml"), b'<Project version="1.0"/>')
d = b.getvalue()
at, end = d.find(b"PK\x01\x02"), d.find(b"PK\x05\x06")
rec, tail = bytearray(d[at:end]), bytearray(d[end:])
extra = struct.pack("<HHQQ", 1, 16, 1 << 62, (1 << 62) // 1032)
struct.pack_into("<II", rec, 20, 0xFFFFFFFF, 0xFFFFFFFF)
struct.pack_into("<H", rec, 30, len(extra))
rec += extra
struct.pack_into("<I", tail, 12, len(rec))
song = os.path.join(OUT, "damaged.dawproject")
with open(song, "wb") as f:
    f.write(d[:at] + rec + tail)

dump, keys = os.path.join(OUT, "after.tsv"), os.path.join(OUT, "keys.txt")
with open(keys, "w") as f:
    f.write("6 a11y tree on\n40 a11y tree dump %s\n60 quit discard\n" % dump)
env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_NO_SCREEN_READER="1", GRIDLINE_NO_NETWORK="1", GRIDLINE_CONFIG_HOME=OUT, HOME=OUT)
r = subprocess.run([APP, song, "--hidden", "--no-draw", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x900", "--dev-input", keys, "--frames", "100"],
                   env=env, capture_output=True, text=True, timeout=280)
ok(r.returncode == 0, "Gridline stays open (exit %s)" % r.returncode)
text = open(dump, encoding="utf-8").read() if os.path.exists(dump) else ""
ok(text != "", "the window is there after opening the file")
ok("Could not open damaged.dawproject" in text, "a message names the file")
if fails:
    print(r.stdout[-1500:] + r.stderr[-1500:])
sys.exit(1 if fails else 0)
