#!/usr/bin/env python3
"""K-480: the checks of tests/packs/test_k480_hrir_data.cpp on an HRIR set, in Python (stdlib only).

Same methods, same thresholds, same order, so a computer without the C++ build (or without the file in
its tree) gets the numbers the test would. Run with `python3 -I`:

    python3 -I tools/hrir_check.py <set>.bin [--sha <expected sha256>]

Prints one line per check (value, threshold, ok / FAIL) and exits 1 when any check fails.
"""
import argparse
import hashlib
import math
import struct
import sys

SOUND = 343.0          # m/s, engine/Spatial.cpp kSoundSpeed
RADIUS = 0.1056        # m, Listener{} (HeadSize::Medium)


def energy(x):
    return sum(v * v for v in x)


def db(p):
    return 10.0 * math.log10(max(p, 1e-30))


def band(x, rate, f0, f1):
    """The energy of x in [f0, f1] Hz: a direct DFT on 64 bins (bin k at f0 + (f1 - f0)(k + 0.5)/64)."""
    e = 0.0
    for k in range(64):
        f = f0 + (f1 - f0) * (k + 0.5) / 64.0
        w = 2.0 * math.pi * f / rate
        re = sum(v * math.cos(w * i) for i, v in enumerate(x))
        im = -sum(v * math.sin(w * i) for i, v in enumerate(x))
        e += re * re + im * im
    return e


def lag(l, r):
    """How many samples the left ear lags the right: the cross-correlation peak over -60..60 (the first
    of equal peaks, scanning upward, as the test does)."""
    n, best, best_c = len(l), 0, -1e30
    for k in range(-60, 61):
        c = 0.0
        for i in range(n):
            if 0 <= i + k < n:
                c += r[i] * l[i + k]
        if c > best_c:
            best_c, best = c, k
    return best


def woodworth_ms(az_deg):
    lat = abs(az_deg) % 360.0
    if lat > 180.0:
        lat = 360.0 - lat
    if lat > 90.0:
        lat = 180.0 - lat
    t = lat * math.pi / 180.0
    return RADIUS / SOUND * (t + math.sin(t)) * 1000.0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("bin")
    ap.add_argument("--sha", default="")
    a = ap.parse_args()
    blob = open(a.bin, "rb").read()
    results = []

    def check(ok, name):
        results.append(ok)
        print(("ok   " if ok else "FAIL ") + name)

    sha = hashlib.sha256(blob).hexdigest()
    check(bool(a.sha) and sha == a.sha, "the set is the pinned file (%s)" % sha)
    if len(blob) < 32 or blob[:8] != b"GLHRIR\0\0":
        check(False, "it loads (not an HRIR set)")
        return 1
    ver, rate, taps, count, step, _ = struct.unpack_from("<IIIIfI", blob, 8)
    ok = ver == 1 and len(blob) == 32 + count * 2 * taps * 4
    check(ok, "it loads")
    if not ok:
        return 1
    flo = struct.unpack_from("<%df" % (count * 2 * taps), blob, 32)

    def ear(d, e):
        o = (d * 2 + e) * taps
        return flo[o:o + taps]

    check(rate == 48000 and taps == 256 and count == 72 and step == 5.0, "48 kHz, 256 taps, 72 directions 5 degrees apart (%d, %d, %d, %g)" % (rate, taps, count, step))
    sounding, worst = True, 0.0
    for d in range(count):
        m = (count - d) % count
        sounding = sounding and energy(ear(d, 0)) > 1e-6 and energy(ear(d, 1)) > 1e-6
        worst = max(worst, abs(db(energy(ear(d, 0))) - db(energy(ear(m, 1)))))
    check(sounding, "every direction carries sound in both ears")
    check(worst <= 3.0, "left and right mirror each other within 3 dB (worst %.6f dB)" % worst)
    right = int(round(90.0 / step))
    ild = db(energy(ear(right, 1))) - db(energy(ear(right, 0)))
    check(ild > 6.0, "90 right: the right ear louder by more than 6 dB (%.6f dB)" % ild)
    itd = lag(ear(right, 0), ear(right, 1)) * 1000.0 / rate
    light = woodworth_ms(90.0)
    check(0.55 <= itd <= 0.8, "90 right: the left ear late by 0.55-0.8 ms (%.6f ms)" % itd)
    check(abs(itd - light) <= 0.1, "within 0.1 ms of the Light mode's delay (%.6f ms; Light %.6f ms)" % (itd, light))
    back = int(round(180.0 / step))
    diffs = [abs(db(band(ear(0, e), rate, 4000, 10000)) - db(band(ear(back, e), rate, 4000, 10000))) for e in range(2)]
    check(max(diffs) > 3.0, "front and behind differ in the 4-10 kHz band (%.6f dB; left %.6f, right %.6f)" % (max(diffs), diffs[0], diffs[1]))
    bad = results.count(False)
    print("%d checks, %d failed" % (len(results), bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
