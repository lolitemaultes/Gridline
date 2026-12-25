#!/usr/bin/env python3
"""Gridline - layout audit frame clock (GSF G5 (b), coordinator 12-18): two audit runs of the same binary, with
--fixed-dt (the app clock then counts frames), draw every editor's first page identically, pixel for pixel, except
the live audio-engine elements listed (masked) in tests/audit_live_states.tsv.

  python3 audit_still_check.py <run 1 full/ dir> <run 2 full/ dir> <live states tsv> | --self-test
No third-party modules: the PNGs are decoded here (8-bit RGB / RGBA, non-interlaced, as png::writeFile writes them).
"""
import os
import re
import struct
import sys
import zlib

BOX = re.compile(r"^(\d+),(\d+) (\d+)x(\d+)$")


def read_png(path):
    with open(path, "rb") as fh:
        data = fh.read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path}: not a PNG")
    pos, idat, w = 8, b"", 0
    h = ch = 0
    while pos < len(data):
        n = struct.unpack(">I", data[pos:pos + 4])[0]
        kind = data[pos + 4:pos + 8]
        body = data[pos + 8:pos + 8 + n]
        if kind == b"IHDR":
            w, h, depth, ctype, _, _, inter = struct.unpack(">IIBBBBB", body)
            if depth != 8 or ctype not in (2, 6) or inter:
                raise ValueError(f"{path}: unsupported PNG (depth {depth}, type {ctype}, interlace {inter})")
            ch = 3 if ctype == 2 else 4
        elif kind == b"IDAT":
            idat += body
        pos += 12 + n
    raw = zlib.decompress(idat)
    stride = w * ch
    out = bytearray(h * stride)
    prev = bytearray(stride)
    i = 0
    for y in range(h):
        f = raw[i]
        line = bytearray(raw[i + 1:i + 1 + stride])
        i += 1 + stride
        for x in range(stride):
            a = line[x - ch] if x >= ch else 0
            b = prev[x]
            c = prev[x - ch] if x >= ch else 0
            if f == 1:
                line[x] = (line[x] + a) & 255
            elif f == 2:
                line[x] = (line[x] + b) & 255
            elif f == 3:
                line[x] = (line[x] + ((a + b) >> 1)) & 255
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        out[y * stride:(y + 1) * stride] = line
        prev = line
    # to RGB
    if ch == 4:
        rgb = bytearray(w * h * 3)
        rgb[0::3], rgb[1::3], rgb[2::3] = out[0::4], out[1::4], out[2::4]
        out = rgb
    return w, h, bytes(out)


def read_masks(path):
    masks = {}
    with open(path, encoding="utf-8") as fh:
        for line in fh:
            if not line.strip() or line.startswith("#"):
                continue
            cols = line.rstrip("\n").split("\t")
            m = BOX.match(cols[1]) if len(cols) > 1 else None
            if not m:
                raise ValueError(f"{path}: bad row {line!r}")
            x, y, w, h = map(int, m.groups())
            masks.setdefault(cols[0], []).append((x, y, x + w, y + h))
    return masks


def differing(w, a, b, boxes):
    """(count outside the masks, bounding box of those pixels or None)."""
    n, bb = 0, None
    for i in range(0, len(a), 3):
        if a[i:i + 3] == b[i:i + 3]:
            continue
        p = i // 3
        x, y = p % w, p // w
        if any(x0 <= x < x1 and y0 <= y < y1 for x0, y0, x1, y1 in boxes):
            continue
        n += 1
        bb = (x, y, x + 1, y + 1) if bb is None else (min(bb[0], x), min(bb[1], y), max(bb[2], x + 1), max(bb[3], y + 1))
    return n, bb


def check(dir1, dir2, masks_path):
    masks = read_masks(masks_path)
    names = sorted(f for f in os.listdir(dir1) if f.endswith(".png"))
    problems = []
    if not names:
        problems.append("no editor pictures in " + dir1)
    for f in names:
        p2 = os.path.join(dir2, f)
        if not os.path.exists(p2):
            problems.append(f"{f}: missing in the second run")
            continue
        w1, h1, a = read_png(os.path.join(dir1, f))
        w2, h2, b = read_png(p2)
        if (w1, h1) != (w2, h2):
            problems.append(f"{f}: size {w1}x{h1} vs {w2}x{h2}")
            continue
        if a == b:
            continue
        n, bb = differing(w1, a, b, masks.get(f[:-4], []))
        if n:
            problems.append(f"{f}: {n} px differ outside the live-state masks, in {bb}")
    print(f"audit still check: {len(names)} editors, {len(problems)} problems")
    for p in problems:
        print("  " + p)
    return 1 if problems else 0


def self_test():
    import tempfile

    def write_png(path, w, h, rgb):
        raw = b"".join(b"\x00" + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))
        def chunk(k, d):
            return struct.pack(">I", len(d)) + k + d + struct.pack(">I", zlib.crc32(k + d) & 0xFFFFFFFF)
        with open(path, "wb") as fh:
            fh.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))

    fails = []
    with tempfile.TemporaryDirectory() as t:
        d1, d2 = os.path.join(t, "a"), os.path.join(t, "b")
        os.makedirs(d1), os.makedirs(d2)
        base = bytes([20, 30, 40]) * (16 * 8)
        moved = bytearray(base)
        moved[(2 * 16 + 3) * 3] = 255  # pixel (3, 2)
        write_png(os.path.join(d1, "gl.x.png"), 16, 8, base)
        write_png(os.path.join(d2, "gl.x.png"), 16, 8, bytes(moved))
        m = os.path.join(t, "m.tsv")
        with open(m, "w") as fh:
            fh.write("# c\ngl.y\t0,0 16x8\tanother editor's mask\n")
        if check(d1, d2, m) != 1:
            fails.append("a changed pixel outside any mask fails")
        with open(m, "w") as fh:
            fh.write("gl.x\t2,1 3x3\tits live element\n")
        if check(d1, d2, m) != 0:
            fails.append("the same pixel inside the editor's mask passes")
        with open(m, "w") as fh:
            fh.write("gl.x\t4,1 3x3\tbeside it\n")
        if check(d1, d2, m) != 1:
            fails.append("a mask beside the pixel does not hide it")
        if read_png(os.path.join(d2, "gl.x.png"))[2] != bytes(moved):
            fails.append("the PNG reader returns the pixels written")
    for f in fails:
        print("FAIL - " + f)
    print(f"audit still check self-test: {4 - len(fails)} of 4 pass")
    return 1 if fails else 0


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--self-test":
        sys.exit(self_test())
    if len(sys.argv) != 4:
        print(__doc__)
        sys.exit(2)
    sys.exit(check(sys.argv[1], sys.argv[2], sys.argv[3]))
