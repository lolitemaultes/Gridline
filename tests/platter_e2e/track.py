"""Gridline platter end-to-end test: a 20 s test track, 44.1 kHz stereo 16-bit: on the left music-like (120 BPM kick, hats, bass, chord),
on the right a pure 220 Hz sine at 0.4 (the click metric reads it).
python3 -I track.py out.wav"""
import array
import math
import random
import sys
import wave

SR = 44100
DUR = 20.0
BPM = 120.0
rng = random.Random(7)
n = int(SR * DUR)
L = array.array('f', [0.0]) * n
R = array.array('f', [0.0]) * n
beat = 60.0 / BPM
notes = [55.0, 55.0, 65.41, 49.0]
chord = [220.0, 261.63, 329.63]
for i in range(n):
    t = i / SR
    b = t / beat
    pb = b - math.floor(b)
    tb = pb * beat
    bar = int(b // 4) % 4
    # kick
    k = math.sin(2 * math.pi * (50 * tb + 60 * (1 - math.exp(-tb * 30)) / 30)) * math.exp(-tb * 9) * 0.8
    # hat on the off beat
    hb = (b + 0.5) - math.floor(b + 0.5)
    h = (rng.random() * 2 - 1) * math.exp(-hb * beat * 60) * 0.15
    # bass
    f = notes[bar]
    bs = 0.25 * math.sin(2 * math.pi * f * t) * (0.6 + 0.4 * math.exp(-tb * 4))
    # chord stab every second beat
    c = 0.0
    if int(b) % 2 == 1:
        c = sum(math.sin(2 * math.pi * fr * t) for fr in chord) * 0.07 * math.exp(-tb * 6)
    L[i] = k + h + bs + c
    R[i] = 0.4 * math.sin(2 * math.pi * 220.0 * t)
with wave.open(sys.argv[1], 'wb') as w:
    w.setnchannels(2)
    w.setsampwidth(2)
    w.setframerate(SR)
    out = array.array('h', [0]) * (2 * n)
    for i in range(n):
        out[2 * i] = int(max(-1, min(1, L[i])) * 32000)
        out[2 * i + 1] = int(max(-1, min(1, R[i])) * 32000)
    w.writeframes(out.tobytes())
