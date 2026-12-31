#!/usr/bin/env python3
"""K-480: pack the SADIE II D1 horizontal-plane HRIRs into Gridline's raw HRIR set.

Standard library only; run with `python3 -I`. Reads nothing but the WAV files (and the names of
the small text files, for the head's model) under the extracted D1 directory given as the first
argument, and writes one file, the second argument. The measurements are copied as measured: no
filtering, no resampling, no normalising (Gridline equalises and resamples at load time, in its own
code, engine/HrirSet.h).

    python3 -I tools/hrir_pack.py <extracted>/D1 <out>/sadie2_ku100_h0_48k.bin [--step 5] [--taps 256]

Input:  D1/D1_HRIR_WAV/48K_24bit/azi_<a>,<d>_ele_<e>,<d>.wav  (decimal commas; SADIE's azimuth runs
        anti-clockwise from the front; 2 channels: left ear, right ear; 24-bit PCM, 48 kHz)
Output (little-endian):
        0  char[8]  "GLHRIR\\0\\0"
        8  u32      version (1)
       12  u32      sample rate
       16  u32      taps per ear
       20  u32      directions
       24  f32      degrees between directions (clockwise from the front, Gridline's sense: + right)
       28  u32      0 (reserved)
       32  f32[directions][2][taps]   direction d at d * step degrees, left ear then right ear
A summary (sha256, size, peak / RMS per ear, the largest angle snap, any samples cut) goes to stdout
as JSON.
"""
import argparse
import hashlib
import json
import math
import os
import re
import struct
import sys

NAME = re.compile(r"^azi_(\d+),(\d+)_ele_(-?\d+),(\d+)\.wav$")
PCM_GUID_TAIL = bytes.fromhex("000000001000800000aa00389b71")


def fail(msg):
    sys.stderr.write("hrir_pack: " + msg + "\n")
    sys.exit(1)


def read_wav(path):
    """(rate, channels, frames as lists of floats per channel) of a 24-bit PCM WAV."""
    with open(path, "rb") as f:
        data = f.read()
    if len(data) < 12 or data[0:4] != b"RIFF" or data[8:12] != b"WAVE":
        fail(path + ": not a RIFF WAVE file")
    pos, fmt, pcm = 12, None, None
    while pos + 8 <= len(data):
        cid, size = data[pos:pos + 4], struct.unpack_from("<I", data, pos + 4)[0]
        body = data[pos + 8:pos + 8 + size]
        if cid == b"fmt ":
            if len(body) < 16:
                fail(path + ": short fmt chunk")
            tag, ch, rate, _, align, bits = struct.unpack_from("<HHIIHH", body, 0)
            if tag == 0xFFFE:
                if len(body) < 40 or body[26:40] != PCM_GUID_TAIL or struct.unpack_from("<H", body, 24)[0] != 1:
                    fail(path + ": extensible format that is not PCM")
            elif tag != 1:
                fail(path + ": format %d is not PCM" % tag)
            fmt = (ch, rate, align, bits)
        elif cid == b"data":
            pcm = body
        pos += 8 + size + (size & 1)
    if fmt is None or pcm is None:
        fail(path + ": no fmt or data chunk")
    ch, rate, align, bits = fmt
    if bits != 24 or align != 3 * ch:
        fail(path + ": %d-bit, expected 24-bit" % bits)
    frames = len(pcm) // align
    out = [[0.0] * frames for _ in range(ch)]
    for i in range(frames):
        for c in range(ch):
            o = i * align + 3 * c
            v = pcm[o] | (pcm[o + 1] << 8) | (pcm[o + 2] << 16)
            if v & 0x800000:
                v -= 1 << 24
            out[c][i] = v / 8388608.0
    return rate, ch, out


def gap(a, b):
    d = abs(a - b) % 360.0
    return 360.0 - d if d > 180.0 else d


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("d1", help="the extracted D1 directory")
    ap.add_argument("out", help="the .bin to write")
    ap.add_argument("--step", type=float, default=5.0)
    ap.add_argument("--taps", type=int, default=256)
    ap.add_argument("--rate", default="48K_24bit")
    a = ap.parse_args()
    if a.step <= 0 or (360.0 / a.step) != int(360.0 / a.step):
        fail("the step must divide 360")
    wavdir = os.path.join(a.d1, "D1_HRIR_WAV", a.rate)
    if not os.path.isdir(wavdir):
        fail("no directory " + wavdir)
    plane = {}  # SADIE azimuth (anti-clockwise) -> file, elevation 0 only
    for n in os.listdir(wavdir):
        m = NAME.match(n)
        if m and float(m.group(3) + "." + m.group(4)) == 0.0:
            plane[float(m.group(1) + "." + m.group(2))] = os.path.join(wavdir, n)
    if not plane:
        fail("no elevation-0 files in " + wavdir)
    count = int(round(360.0 / a.step))
    rate0, body, worst_snap, cut_worst, longest = None, [], 0.0, 0.0, 0
    peak, sumsq = [0.0, 0.0], [0.0, 0.0]
    for d in range(count):
        want = (360.0 - d * a.step) % 360.0  # Gridline clockwise -> SADIE anti-clockwise
        got = min(plane, key=lambda x: gap(x, want))
        worst_snap = max(worst_snap, gap(got, want))
        rate, ch, chans = read_wav(plane[got])
        if ch != 2:
            fail(plane[got] + ": %d channels, expected 2" % ch)
        if rate0 is None:
            rate0 = rate
        if rate != rate0:
            fail(plane[got] + ": rate %d differs from %d" % (rate, rate0))
        longest = max(longest, len(chans[0]))
        for e in range(2):
            x = chans[e]
            total = sum(v * v for v in x)
            kept = x[:a.taps] + [0.0] * max(0, a.taps - len(x))
            if total > 0:
                cut_worst = max(cut_worst, 1.0 - sum(v * v for v in kept) / total)
            peak[e] = max(peak[e], max(abs(v) for v in kept))
            sumsq[e] += sum(v * v for v in kept)
            body.append(struct.pack("<%df" % a.taps, *kept))
    head = b"GLHRIR\0\0" + struct.pack("<IIIIfI", 1, rate0, a.taps, count, a.step, 0)
    blob = head + b"".join(body)
    with open(a.out, "wb") as f:
        f.write(blob)
    # The head's model, as the archive's own small text files name it (none found: say so).
    named = []
    for root, _, files in os.walk(a.d1):
        for n in files:
            p = os.path.join(root, n)
            if "ku100" in n.lower():
                named.append(os.path.relpath(p, a.d1))
            elif n.lower().endswith((".txt", ".md", ".csv", ".json")) and os.path.getsize(p) < 1 << 20:
                with open(p, "rb") as f:
                    if b"ku100" in f.read().lower():
                        named.append(os.path.relpath(p, a.d1))
    n = count * a.taps
    print(json.dumps({
        "sha256": hashlib.sha256(blob).hexdigest(), "bytes": len(blob), "rate": rate0, "taps": a.taps,
        "directions": count, "step": a.step, "files_in_plane": len(plane), "largest_snap_deg": worst_snap,
        "taps_in_files": longest, "largest_energy_cut": cut_worst,
        "peak": {"left": peak[0], "right": peak[1]},
        "rms": {"left": math.sqrt(sumsq[0] / n), "right": math.sqrt(sumsq[1] / n)},
        "ku100_named_in": named[:20],
    }, indent=2))


if __name__ == "__main__":
    main()
