"""Gridline platter end-to-end test: a reference model of the studied scratch position loop (the
open source DJ software Mixxx's PositionScratchController, GPL-2.0-or-later, re-modelled from its
behaviour only), used as the oracle the app's output is compared with.

simulate(hand, sr, buf, play_rate, p_gain, use_d) -> list of (t, pos_sec, rate) per buffer end
hand: function t -> (held: bool, target_sec) where target_sec is the hand's travel in seconds of
record since the grab (absolute angle mapping at 33 1/3 rpm), sampled when the engine reads it.
Rates are in x normal speed; positions in seconds of record.
"""
import math

K_INTERVAL = 0.016
K_MOVE_DELAY_MAX = 0.04
K_THROW = 2.5
K_MAXV = 100.0
K_STOP = 1.0
MIN_SEEK = 0.010


def simulate(hand, t_end, sr=44100.0, buf=1024, play_rate=1.0, p=0.3, use_d=False, start_rate=None,
             fine=32):
    dt = buf / sr
    cpd = math.ceil(K_INTERVAL / dt)
    d = -p / 2 if use_d else 0.0
    f = 0.4 if dt <= 2 * K_INTERVAL else 1.0
    calls_to_stop = dt / K_STOP
    pos = 0.0
    rate_old = start_rate if start_rate is not None else play_rate
    scratching = False
    inertia = False
    m_rate = 0.0
    sum_ = 0.0
    last_target = None
    move_delay = 0.0
    win = 0.0
    ef = 0.0
    out_last = 0.0
    cur_d = d
    prev_pos = 0.0
    start_pos_target = 0.0
    t = 0.0
    out = []
    while t < t_end:
        held, target = hand(t)
        rate = play_rate
        # controller
        if scratching:
            if inertia:
                thr = max(abs(play_rate), MIN_SEEK)
                m_rate *= (thr / K_MAXV) ** calls_to_stop
                if abs(m_rate) < thr or held:
                    inertia = False
                    scratching = False
            elif held:
                sum_ += (pos - prev_pos) / (dt)  # normalized to one buffer (rate units)
                win += dt
                if win >= K_INTERVAL:
                    win = 0.0
                    tgt = (target - start_pos_target) / dt
                    calc = True
                    if last_target is not None and tgt == last_target:
                        move_delay += dt * cpd
                        if move_delay < K_MOVE_DELAY_MAX:
                            calc = False
                        else:
                            cur_d = 0.0
                            if tgt == 0:
                                out_last = 0.0
                                ef = 0.0
                                sum_ = 0.0
                    else:
                        move_delay = 0.0
                        last_target = tgt
                    if calc:
                        e = tgt - sum_
                        if abs(e) - abs(ef) > -0.1:
                            ef = ef * (1 - f) + e * f
                        else:
                            ef = e
                        out_last = p * ef + cur_d * (ef - out_last)
                        m_rate = out_last / cpd
                        if abs(m_rate) < MIN_SEEK:
                            m_rate = 0.0
            else:
                if abs(m_rate) > K_THROW:
                    inertia = True
                else:
                    scratching = False
        elif held:
            scratching = True
            inertia = False
            move_delay = 0.0
            m_rate = rate_old
            sum_ = -(rate_old / p) * cpd
            out_last = -sum_
            ef = -sum_
            start_pos_target = target
            win = 0.0
            last_target = None  # (first window after a grab always computes)
        if scratching:
            rate = m_rate
        prev_pos = pos
        # scaler: linear ramp across the buffer, split at a direction change
        r0, r1 = rate_old, rate
        n = buf
        if r0 * r1 < 0:
            half = n // 2
            pos += sum((r0 + (0 - r0) * (i / half)) for i in range(half)) / sr
            pos += sum((0 + r1 * (i / (n - half))) for i in range(n - half)) / sr
        else:
            pos += (r0 * n + (r1 - r0) * (n - 1) / 2.0) / sr
        rate_old = rate
        t += dt
        out.append((t, pos, rate, held, target))
    return out
