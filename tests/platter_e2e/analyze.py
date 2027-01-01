"""Gridline platter end-to-end test: analyses a platter tape against the reference loop model.
python3 -I analyze.py <dir> <trace> [--wav out.wav] [--csv out.csv]
Prints one line of metrics (key=value)."""
import array
import bisect
import math
import os
import struct
import sys
import wave

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import model as refmodel  # noqa: E402

SRC = 44100.0  # the test track's rate
SEC_PER_REV = 1.8
UNEVEN_MS = 5.0  # rms distance of the callbacks from an even clock


def load(d, name):
    raw = open(os.path.join(d, name + ".recs"), "rb").read()
    recs = [struct.unpack('<QdddBBBxH2x', raw[i:i + 40]) for i in range(0, len(raw) - 39, 40)]
    frames = []
    for line in open(os.path.join(d, name + ".frames.txt")):
        p = line.split()
        frames.append((int(p[0]), int(p[1]), float(p[2]), float(p[3]), int(p[4]), float(p[5]), float(p[6])))
    audio = array.array('f')
    with open(os.path.join(d, name + ".f32"), "rb") as fp:
        audio.frombytes(fp.read())
    return recs, frames, audio


def clock_map(recs):
    """sample clock <-> hub ns, from the first sub-block of every callback burst"""
    bl = [r for r in recs if r[4] == 1]
    pts = [(bl[0][1], bl[0][0])]
    for i in range(1, len(bl)):
        if bl[i][1] - bl[i - 1][1] > 1e6:
            pts.append((bl[i][1], bl[i][0]))
    n = len(pts)
    mx = sum(p[0] for p in pts) / n
    my = sum(p[1] for p in pts) / n
    sxx = sum((p[0] - mx) ** 2 for p in pts)
    sxy = sum((p[0] - mx) * (p[1] - my) for p in pts)
    k = sxy / sxx  # samples per ns
    # offset: the median (robust to a callback that runs early after a stall)
    offs = sorted(p[1] - k * p[0] for p in pts)
    off = offs[len(offs) // 2]
    # K-654: a sound driver whose clock does not run evenly (SDL's dummy driver on a busy machine: slower before the
    # grab than after it) is off the line by many ms, and the hand then lands too early or late on the sample clock.
    # Then every place comes from the callbacks round it; an even clock (a real device) keeps the line.
    if rms([(p[1] - off - k * p[0]) / k * 1e-6 for p in pts]) > UNEVEN_MS:
        xs, ys = [p[0] for p in pts], [float(p[1]) for p in pts]
        return (lambda ns: interp(xs, ys, ns) + k * (min(0.0, ns - xs[0]) + max(0.0, ns - xs[-1]))), k * 1e9
    return (lambda ns: off + k * ns), k * 1e9


def interp(xs, ys, x):
    i = bisect.bisect_left(xs, x)
    if i <= 0:
        return ys[0]
    if i >= len(xs):
        return ys[-1]
    x0, x1 = xs[i - 1], xs[i]
    return ys[i - 1] + (ys[i] - ys[i - 1]) * ((x - x0) / (x1 - x0) if x1 > x0 else 0.0)


def rms(a):
    return math.sqrt(sum(x * x for x in a) / max(1, len(a)))


def analyse(d, name, wav=None, csv=None, model_buf=1024):
    recs, frames, audio = load(d, name)
    to_clock, sr = clock_map(recs)
    steps = [r for r in recs if r[4] == 0]
    st_t = [r[0] + r[7] for r in steps]  # end of step (samples)
    st_pos = [r[1] for r in steps]
    st_vel = [r[2] for r in steps]
    held = [r[6] for r in steps]
    if 1 not in held:
        return {"name": name, "error": "never held"}
    g = held.index(1)
    rel = len(held) - 1 - held[::-1].index(1)
    t_grab = steps[g][0]
    pos0 = steps[g - 1][1] if g > 0 else steps[g][1]
    v_grab = steps[g - 1][2] if g > 0 else 0.0
    t_rel = st_t[rel]
    # the hand as the interface sent it (turns since the grab) at the frame's time
    fr = [(to_clock(f[1]), f[5] * SEC_PER_REV * SRC, f[4]) for f in frames]
    # (the drag starts on the frame the grab went in; sent turns are 0 before)
    # (c080 round 4: the editor sends every pointer place of a frame, each heard one frame interval
    # later so they keep their spacing: the frame's last place reaches the engine that much later)
    hand_t = [f[0] + (min(max(f[0] - fr[i - 1][0], 0.004 * sr), 0.034 * sr) if i else 0.0167 * sr) for i, f in enumerate(fr)]
    hand_x = [f[1] for f in fr]
    hand_on = [f[2] for f in fr]
    # playing before the grab?
    play_rate = 1.0 if abs(v_grab - 1.0) < 0.05 else 0.0
    # model: driven by the same hand (latest value the engine could see: sent at its frame time)
    span = (t_rel - t_grab) / sr + 1.0

    def hand_fn(t):
        c = t_grab + t * sr
        i = bisect.bisect_right(hand_t, c) - 1
        if i < 0:
            return (True, 0.0)
        on = c < t_rel
        return (on, hand_x[i] / SRC)
    model = refmodel.simulate(hand_fn, span, sr=sr, buf=model_buf, play_rate=play_rate, start_rate=v_grab)
    m_t = [t_grab + m[0] * sr for m in model]
    m_x = [m[1] * SRC for m in model]  # record travel (frames)
    m_v = [m[2] for m in model]
    # metrics while held (after the grab, up to the release)
    err, err_m, dif, rough, dv_max = [], [], [], [], 0.0
    stalls = m_stalls = 0
    win = max(1, int(0.023 * sr / 32))
    vel_held = st_vel[g:rel + 1]
    for i in range(g, rel + 1):
        t = st_t[i]
        travel = st_pos[i] - pos0
        hx = interp(hand_t, hand_x, t) if t >= hand_t[0] else 0.0
        mx = interp(m_t, m_x, t)
        err.append((hx - travel) / SRC * 1000)
        err_m.append((hx - mx) / SRC * 1000)
        dif.append((mx - travel) / SRC * 1000)
        if i > g:
            dv_max = max(dv_max, abs(st_vel[i] - st_vel[i - 1]))
        j0, j1 = max(g, i - win // 2), min(rel, i + win // 2)
        avg = sum(st_vel[j0:j1 + 1]) / (j1 - j0 + 1)
        rough.append(st_vel[i] - avg)
        # a stall: the record at rest while the hand moved in the last 60 ms
        h0 = interp(hand_t, hand_x, t - 0.06 * sr) if t - 0.06 * sr >= hand_t[0] else 0.0
        hv = abs(hx - h0) / SRC / 0.06
        if hv > 0.05 and abs(st_vel[i]) < 0.005:
            stalls += 1
        if hv > 0.05 and abs(interp(m_t, m_v, t)) < 0.005:
            m_stalls += 1

    hand_speed = []
    for i in range(g, rel + 1):
        t = st_t[i]
        h0 = interp(hand_t, hand_x, t - 0.05 * sr)
        h1 = interp(hand_t, hand_x, t)
        hand_speed.append(abs(h1 - h0) / SRC / 0.05)
    hs = max(0.05, rms(hand_speed))
    # turns: speed sign changes (with a small dead band)
    def turns(vs, dead=0.02):
        s, n = 0, 0
        for v in vs:
            if abs(v) < dead:
                continue
            sg = 1 if v > 0 else -1
            if s != 0 and sg != s:
                n += 1
            s = sg
        return n
    m_held = [m_v[k] for k in range(len(m_t)) if t_grab <= m_t[k] <= t_rel]
    # creep: travel in the last 250 ms of the hold when the hand was still for 300 ms before the release
    creep = None
    still_from = None
    for i in range(len(hand_t) - 1, 0, -1):
        if hand_t[i] > t_rel:
            continue
        if abs(hand_x[i] - hand_x[-1]) > 0.5 and hand_on[i]:
            still_from = hand_t[i]
            break
    # (from 300 ms after the hand stopped: the loop has settled by then; c080 round 4 lets go on the
    # period start after the release, so the hold runs a little longer than the hand's)
    if still_from is not None and t_rel - still_from > 0.35 * sr:
        a = interp(st_t, st_pos, max(t_rel - 0.25 * sr, still_from + 0.3 * sr))
        b = interp(st_t, st_pos, t_rel - 0.01 * sr)
        creep = abs(b - a) / SRC * 1000
    # audio clicks, on the right channel (a pure 220 Hz sine at 0.4 on the track): per 1 ms, the largest
    # second difference against what a smooth sine at the fastest nearby speed can have
    n = len(audio) // 2
    blk = int(sr / 1000)
    w = 2 * math.pi * 220.0 / 44100.0
    clicks = 0
    lo = int(t_grab - 0.2 * sr)
    hi = min(n - 1, int(t_rel + 0.5 * sr))
    si = 0
    for k in range(max(1, lo), hi - blk, blk):
        while si + 1 < len(st_t) and st_t[si + 1] < k - 3 * 32:
            si += 1
        vmax = 0.0
        j = si
        while j < len(st_t) and st_t[j] <= k + blk + 3 * 32:
            vmax = max(vmax, abs(st_vel[j]))
            j += 1
        # (+ 8e-3: a kink of 2 % of the sine's amplitude in one sample; the level curve's per-step
        # changes near a stop stay under it, a real discontinuity does not)
        bound = 3 * 0.4 * (w * max(vmax, 0.05)) ** 2 + 8e-3
        worst, wj = 0.0, k
        for jj in range(k, k + blk):
            dd = audio[2 * (jj + 1) + 1] - 2 * audio[2 * jj + 1] + audio[2 * (jj - 1) + 1]
            if abs(dd) > worst:
                worst, wj = abs(dd), jj
        if worst > bound:
            clicks += 1
            if os.environ.get("CLICK_DBG"):
                print("click at %.4f s after grab (sample %d): worst %.4f bound %.4f vmax %.3f" % ((k - t_grab) / sr, wj, worst, bound, vmax))
    # visual: drawn angle against the position played at that frame, with the best constant latency
    # between the two clocks taken out (vis_lat_ms); what is left is the drawing's own unevenness
    fsel = [f for f in frames if t_grab - 0.2 * sr <= to_clock(f[1]) <= t_rel + 0.3 * sr]
    best = None
    for lat in range(-80, 81, 2):
        e = []
        for f in fsel:
            c = to_clock(f[1]) + lat * 1e-3 * sr
            if c < st_t[0] or c > st_t[-1]:
                continue
            dtn = f[6] - interp(st_t, st_pos, c) / (SRC * SEC_PER_REV)
            dtn -= round(dtn)
            e.append(dtn * 360)
        if e and (best is None or rms(e) < best[0]):
            best = (rms(e), lat, max(abs(x) for x in e))
    vis = [] if best is None else [best[0]]
    # the frame interval while held (median, ms): the hand reaches the engine once a frame, so the
    # precision limits are for 60 frames a second and run.py scales them on a slower machine
    ft = sorted(to_clock(f[1]) for f in frames if t_grab <= to_clock(f[1]) <= t_rel)
    gaps = sorted((b - a) / sr * 1000 for a, b in zip(ft, ft[1:]))
    frame_ms = gaps[len(gaps) // 2] if gaps else None
    # release: speed 150 ms after the release against where it goes
    after = [st_vel[i] for i in range(len(st_t)) if t_rel + 0.12 * sr <= st_t[i] <= t_rel + 0.15 * sr]
    res = {
        "name": name,
        "held_s": (t_rel - t_grab) / sr,
        "err_rms_ms": rms(err), "err_max_ms": max(abs(x) for x in err),
        "model_err_rms_ms": rms(err_m),
        "vs_model_rms_ms": rms(dif), "vs_model_max_ms": max(abs(x) for x in dif),
        "dv_step_max": dv_max, "rough_pct": 100 * rms(rough) / hs,
        "stalls": stalls, "model_stalls": m_stalls, "turns": turns(vel_held), "model_turns": turns(m_held),
        "creep_ms": creep, "clicks": clicks,
        "vis_rms_deg": best[0] if best else None, "vis_max_deg": best[2] if best else None, "vis_lat_ms": best[1] if best else None,
        "after_release_speed": sum(after) / len(after) if after else None,
        "frame_ms": frame_ms,
    }
    if csv:
        with open(csv, "w") as fp:
            fp.write("t_s,hand_ms,record_ms,model_ms,speed,model_speed\n")
            for i in range(max(0, g - 50), min(len(steps), rel + 400)):
                t = st_t[i]
                hx = interp(hand_t, hand_x, t)
                fp.write("%.5f,%.3f,%.3f,%.3f,%.4f,%.4f\n" % ((t - t_grab) / sr, hx / SRC * 1000, (st_pos[i] - pos0) / SRC * 1000,
                                                             interp(m_t, m_x, t) / SRC * 1000, st_vel[i], interp(m_t, m_v, t)))
    if wav:
        a0 = max(0, int(t_grab - 0.5 * sr))
        a1 = min(n, int(t_rel + 1.0 * sr))
        out = array.array('h', [0]) * (2 * (a1 - a0))
        for i in range(a0, a1):
            m = int(max(-1.0, min(1.0, audio[2 * i])) * 32000)  # (the music side, on both)
            out[2 * (i - a0)] = m
            out[2 * (i - a0) + 1] = m
        with wave.open(wav, "wb") as w:
            w.setnchannels(2)
            w.setsampwidth(2)
            w.setframerate(44100)
            w.writeframes(out.tobytes())
    return res


def fmt(r):
    return " ".join("%s=%s" % (k, ("%.3f" % v) if isinstance(v, float) else v) for k, v in r.items())


if __name__ == "__main__":
    d, name = sys.argv[1], sys.argv[2]
    wav = sys.argv[sys.argv.index("--wav") + 1] if "--wav" in sys.argv else None
    csv = sys.argv[sys.argv.index("--csv") + 1] if "--csv" in sys.argv else None
    print(fmt(analyse(d, name, wav, csv)))
