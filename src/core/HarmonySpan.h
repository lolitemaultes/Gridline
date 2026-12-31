// Gridline — K-477 H1: the song's harmony as the engine reads it. Plain data, no allocation: the UI
// thread builds the spans (ops::harmonyTimeline, core/SongTools.h) when it builds a Program; the audio
// thread only searches them (harmonySpanAt). Shared with the library's key filter (K-478: fitsKey).
#pragma once
#include <cstdint>
#include "Types.h"

namespace gl {

// One stretch of the song with the same chord and the same key. Spans are sorted, do not overlap and
// cover the song from the first chord or key change on; a stretch with a key and no chord has
// pcMask 0 and root -1, a stretch with a chord and no key has keyRoot -1 and keyMask 0.
struct HarmonySpan {
  Tick start = 0, end = 0;  // song ticks [start, end)
  int8_t root = -1;         // the chord's root, 0..11 (C = 0); -1: no chord here
  int8_t bass = -1;         // the slash bass (or the root), 0..11; -1: no chord
  uint16_t pcMask = 0;      // the chord's pitch classes, bit k = pitch class k (bass included)
  int8_t keyRoot = -1;      // the key in effect, 0..11; -1: none
  int8_t keyScale = 0;      // its tools::scales() index (0: none)
  uint16_t keyMask = 0;     // the key's pitch classes, bit k = pitch class k
  bool hasChord() const { return pcMask != 0; }
  bool hasKey() const { return keyRoot >= 0 && keyMask != 0; }
  bool operator==(const HarmonySpan& o) const {
    return start == o.start && end == o.end && root == o.root && bass == o.bass && pcMask == o.pcMask && keyRoot == o.keyRoot &&
           keyScale == o.keyScale && keyMask == o.keyMask;
  }
};

// The span at song tick `t` (binary search; nullptr: before the first span or past the last).
inline const HarmonySpan* harmonySpanAt(const HarmonySpan* spans, int count, double t) {
  if (!spans || count <= 0) return nullptr;
  int lo = 0, hi = count - 1;
  while (lo <= hi) {
    const int mid = (lo + hi) / 2;
    const HarmonySpan& s = spans[mid];
    if (t < static_cast<double>(s.start))
      hi = mid - 1;
    else if (t >= static_cast<double>(s.end))
      lo = mid + 1;
    else
      return &s;
  }
  return nullptr;
}

// The span after the one at `t` that starts a different chord (for next-chord hints); nullptr: none.
inline const HarmonySpan* harmonyNextChord(const HarmonySpan* spans, int count, double t) {
  if (!spans || count <= 0) return nullptr;
  const HarmonySpan* at = harmonySpanAt(spans, count, t);
  int i = 0;
  if (at) {
    i = static_cast<int>(at - spans) + 1;
  } else {
    while (i < count && static_cast<double>(spans[i].end) <= t) ++i;
  }
  for (; i < count; ++i)
    if (spans[i].hasChord() && (!at || spans[i].pcMask != at->pcMask || spans[i].root != at->root || spans[i].bass != at->bass)) return &spans[i];
  return nullptr;
}

// K-477 H2: the nearest pitch whose pitch class is in `pcMask` (bit k = pitch class k), at most 6
// semitones away, ties down (as harmonyui::snapToChordTone); unchanged when none is that close.
inline int snapToPcMask(int pitch, uint16_t pcMask) {
  if ((pcMask & 0x0FFF) == 0) return pitch;
  auto in = [&](int p) { return p >= 0 && p <= 127 && ((pcMask >> (p % 12)) & 1u); };
  for (int d = 0; d <= 6; ++d) {
    if (in(pitch - d)) return pitch - d;
    if (in(pitch + d)) return pitch + d;
  }
  return pitch;
}

// K-478 shares this: every pitch class of `pcMask` is in the key's pitch classes.
inline bool fitsKey(uint16_t keyMask, uint16_t pcMask) { return keyMask != 0 && (pcMask & ~keyMask & 0x0FFF) == 0; }

// The VST3 chord field for a span (Steinberg::Vst::Chord): keyNote = the chord's root, rootNote = its
// lowest note (the slash bass), chordMask = its other pitch classes above the root (bit 0 = a minor second).
struct HostChord {
  bool valid = false;
  uint8_t keyNote = 0, rootNote = 0;
  uint16_t chordMask = 0;
};
inline HostChord hostChordOf(const HarmonySpan* s) {
  HostChord c;
  if (!s || !s->hasChord() || s->root < 0) return c;
  c.valid = true;
  c.keyNote = static_cast<uint8_t>(s->root);
  c.rootNote = static_cast<uint8_t>(s->bass >= 0 ? s->bass : s->root);
  for (int k = 1; k < 12; ++k)
    if (s->pcMask & (1u << ((s->root + k) % 12))) c.chordMask = static_cast<uint16_t>(c.chordMask | (1u << (k - 1)));
  return c;
}

}  // namespace gl
