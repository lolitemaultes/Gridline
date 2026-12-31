"""K-654: the platter test's clock. Two made-up tapes, no app: a record that follows the reference loop exactly, once
with the audio clock even, once with it slow until the grab and faster after it (as SDL's dummy driver runs on a busy
machine). Both have to come out as "on the reference", and a
record 40 ms late as past run.py's limit for that drag; how fast this computer is plays no part.
python3 -I clock_check.py <out dir>"""
import os
import struct
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import analyze  # noqa: E402
import model as refmodel  # noqa: E402
import run  # noqa: E402

BUF, STEP, FRAME = 256, 32, 0.0167
GRAB, HELD, END = 2.0, 1.5, 4.0  # s, wall time


def tape(out, name, before, after, late=0.0):
    """late: the record behind the reference, s; before, after: samples made per second of wall time until and from the grab"""
    def clock(t):
        return before * min(t, GRAB) + after * max(0.0, t - GRAB)

    def wall(c):
        g = before * GRAB
        return c / before if c <= g else GRAB + (c - g) / after

    total = (before * GRAB + after * (END - GRAB)) / END
    grab_c = int(clock(GRAB)) // BUF * BUF + BUF
    rel_c = grab_c + int(HELD * after)
    frames = []
    k = 0
    while k * FRAME < END:
        t = k * FRAME
        on = GRAB - 1e-9 <= t < GRAB + HELD
        frames.append((k, t, 1 if on else 0, min(max(0.0, t - GRAB), 1.2) / analyze.SEC_PER_REV))
        k += 1
    # what the engine sees: a frame's last place, one frame later, by the wall time of the block it is in
    def hand(t):
        c = grab_c + t * total
        w = wall(c)
        x = 0.0
        for f in frames:
            if f[1] + FRAME > w:
                break
            x = f[3] * analyze.SEC_PER_REV
        return (c < rel_c, x)
    m = refmodel.simulate(hand, (END - GRAB), sr=total, buf=1024, play_rate=0.0, start_rate=0.0)
    mt, mx = [0.0] + [a[0] * total for a in m], [0.0] + [a[1] * analyze.SRC for a in m]
    with open(os.path.join(out, name + ".recs"), "wb") as fp:
        prev = 0.0
        for c in range(0, int(clock(END)) // BUF * BUF, BUF):
            fp.write(struct.pack("<QdddBBBxH2x", c, wall(c) * 1e9 + 1e9, 0, 0, 1, 0, 0, BUF))
            for s in range(c, c + BUF, STEP):
                e = s + STEP
                at = e - grab_c - late * total
                pos = analyze.interp(mt, mx, at) if at > 0 else 0.0
                fp.write(struct.pack("<QdddBBBxH2x", s, pos, (pos - prev) / STEP, 0, 0, 0, 1 if grab_c <= s < rel_c else 0, STEP))
                prev = pos
    with open(os.path.join(out, name + ".frames.txt"), "w") as fp:
        for f in frames:
            fp.write("%d %d 0 0 %d %.9f 0\n" % (f[0], int(f[1] * 1e9 + 1e9), f[2], f[3]))
    with open(os.path.join(out, name + ".f32"), "wb") as fp:
        fp.write(b"\0" * 8 * int(clock(END)))


def main():
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    failed = 0
    for name, before, after in (("even", 44100.0, 44100.0), ("uneven", 37600.0, 41300.0)):
        tape(out, name, before, after)
        r = analyze.analyse(out, name)
        ok = r["vs_model_rms_ms"] < 5.0
        failed += not ok
        print("%s - %s clock: a record on the reference reads as on it (%.1f ms < 5)" % ("ok" if ok else "not ok", name, r["vs_model_rms_ms"]))
        limit = run.LIMITS["drag_1x"][0]
        tape(out, name + "_late", before, after, 0.040)
        r = analyze.analyse(out, name + "_late")
        ok = r["vs_model_rms_ms"] > limit
        failed += not ok
        print("%s - %s clock: a record 40 ms late is past the limit (%.1f ms > %.0f)" % ("ok" if ok else "not ok", name, r["vs_model_rms_ms"], limit))
    print("%d failed" % failed)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
