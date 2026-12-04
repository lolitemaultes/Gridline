"""Gridline platter end-to-end test: hand traces (GRIDLINE_PLATTER_HAND format).

Each trace: a list of (ms, angle_deg, radius, button) at a mouse report rate of 125 Hz with a little
timing jitter, plus optional stalls. 360 degrees of hand = 1.8 s of record (33 1/3 rpm): 1x = 200 deg/s.
Usage: python3 traces.py <out dir>   (writes <name>.hand for every trace)
"""
import math
import os
import random
import sys

DEG_PER_S_1X = 200.0
RAD = 0.5


def path(name, fn, dur_s, play=0, stalls=(), seed=1, hz=125.0, pre_ms=100.0, post_ms=300.0):
    rng = random.Random(seed)
    ev = []
    t = 0.0
    a0 = fn(0.0)
    ev.append((0.0, a0, RAD, 0))
    ev.append((pre_ms, a0, RAD, 1))
    t = pre_ms
    while t < pre_ms + dur_s * 1000.0:
        t += 1000.0 / hz + rng.uniform(-1.0, 1.0)
        tt = min((t - pre_ms) / 1000.0, dur_s)
        ev.append((t, fn(tt), RAD, 1))
    ev.append((t + post_ms, fn(dur_s), RAD, 0))
    lines = ["play %d" % play]
    st = sorted(stalls)
    for e in ev:
        while st and st[0][0] <= e[0]:
            lines.append("stall %.1f %.1f" % st.pop(0))
        lines.append("%.2f %.4f %.3f %d" % e)
    return name, "\n".join(lines) + "\n"


def human(base_speed_x, wobble=0.06, f=1.3):
    """angle(t) for a steady hand at base_speed_x with a slow human speed wobble"""
    w = DEG_PER_S_1X * base_speed_x
    return lambda t: w * t + (wobble * w / (2 * math.pi * f)) * math.sin(2 * math.pi * f * t)


def hold_then(fn_move, move_s, hold_s):
    return lambda t: fn_move(min(t, move_s))


def baby(amp_deg, hz):
    return lambda t: amp_deg * (1 - math.cos(2 * math.pi * hz * t)) * 0.5


def throw_fn(speed_x, dur):
    w = DEG_PER_S_1X * speed_x
    # accelerate over the first 40 % then steady
    def f(t):
        ta = dur * 0.4
        if t < ta:
            return 0.5 * w / ta * t * t
        return 0.5 * w * ta + w * (t - ta)
    return f


TRACES = [
    path("slow_drag_0_3x", hold_then(human(0.3), 2.0, 0.6), 2.6),
    path("very_slow_0_1x", hold_then(human(0.1), 2.0, 0.6), 2.6, seed=2),
    path("drag_1x", hold_then(human(1.0), 1.6, 0.6), 2.2, seed=3),
    path("back_and_forth", baby(70.0, 2.0), 2.5, seed=4),
    path("fast_scratch", baby(110.0, 4.0), 2.0, seed=5),
    path("hold_playing", lambda t: 0.0, 1.2, play=1, seed=6),
    path("ride_playing_1x", human(1.0, wobble=0.03), 1.6, play=1, seed=7),
    path("push_pull_playing", lambda t: DEG_PER_S_1X * t + 50.0 * math.sin(2 * math.pi * 1.5 * t), 2.0, play=1, seed=8),
    path("throw_4x", throw_fn(4.0, 0.5), 0.5, seed=9, post_ms=0.0),
    path("slow_drag_frame_drops", hold_then(human(0.3), 2.0, 0.6), 2.6, seed=10,
         stalls=[(400 + 300 * k, 45.0 + 20 * (k % 3)) for k in range(7)]),
]

if __name__ == "__main__":
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    for name, text in TRACES:
        with open(os.path.join(out, name + ".hand"), "w") as fp:
            fp.write(text)
    print(" ".join(n for n, _ in TRACES))
