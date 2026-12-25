// Gridline — K-478 L3: "Fits this song" (LibraryFit.h).
#include "LibraryFit.h"
#include <cmath>
#include <cstdio>
#include <vector>
#include "Automation.h"
#include "ClampSafe.h"
#include "HarmonySpan.h"
#include "Song.h"
#include "SongTools.h"

namespace gl::fit {

namespace {
int bits(uint16_t m) {
  unsigned n = m & 0x0FFFu;  // in pairs, fours, then all: no steps that depend on the notes
  n -= (n >> 1) & 0x555u;
  n = (n & 0x333u) + ((n >> 2) & 0x333u);
  return static_cast<int>((n + (n >> 4) + (n >> 8)) & 0xFu);
}
}  // namespace

uint16_t transposeMask(uint16_t mask, int semis) {
  const int s = ((semis % 12) + 12) % 12;
  const unsigned m = mask & 0x0FFFu;
  return static_cast<uint16_t>(((m << s) | (m >> (12 - s))) & 0x0FFFu);
}

int clashes(uint16_t keyMask, uint16_t pcMask) { return bits(static_cast<uint16_t>(pcMask & ~keyMask)); }

bool transposeToFit(uint16_t keyMask, uint16_t pcMask, int& semis) {
  semis = 0;
  if (fitsKey(keyMask, pcMask)) return true;
  if (keyMask == 0) return false;
  // Every move at once, then the first that fits: over a whole library the way out of a loop is a guess the processor
  // often gets wrong. The notes twice over, an octave apart: shifted down by k they are the notes k semitones lower, by
  // 12 - k as many higher.
  const unsigned twice = (pcMask & 0x0FFFu) * 0x1001u, out = ~static_cast<unsigned>(keyMask) & 0x0FFFu;
  unsigned fits = 0;  // bit 2k - 2: k down, bit 2k - 1: k up
  for (int k = 1; k <= kMaxTranspose; ++k)
    fits |= (static_cast<unsigned>(((twice >> k) & out) == 0) << (2 * k - 2)) | (static_cast<unsigned>(((twice >> (12 - k)) & out) == 0) << (2 * k - 1));
  if (fits == 0) return false;
  int first = 0;
  while (!(fits & 1u)) fits >>= 1, ++first;
  semis = first % 2 == 0 ? -(first / 2 + 1) : first / 2 + 1;
  return true;
}

float tempoCost(double soundBpm, double songBpm, double* ratio) {
  if (ratio) *ratio = 1;
  if (!(soundBpm > 0) || !(songBpm > 0) || !std::isfinite(soundBpm) || !std::isfinite(songBpm)) return 0;
  // The stretch that plays it at the song's tempo, then the half / double time nearest to none.
  double best = songBpm / soundBpm;
  const bool near = best > 0.71 && best < 1.41;  // (nearer to none than twice or half of it can be: no need to look)
  double d = near && best > 0.97 && best < 1.03 ? 0.0 : std::fabs(std::log(best));  // (inside kTempoFree: free whatever it is)
  if (!near)
    for (double r : {songBpm / soundBpm * 2.0, songBpm / soundBpm * 0.5}) {
      const double far = std::fabs(std::log(r));
      if (far < d) {
        best = r;
        d = far;
      }
    }
  if (ratio) *ratio = best;
  const double free = std::log(1.0 + kTempoFree);
  const double full = best >= 1 ? std::log(kTempoFastEnd) : -std::log(kTempoSlowEnd);
  return static_cast<float>(clampSafe((d - free) / (full - free), 0.0, 1.0));
}

Result fit(const Sound& s, const SongContext& ctx, bool withWhy) {
  Result r;
  float cost = 0, factor = 1;
  std::string keyWhy, tempoWhy;
  uint16_t notes = static_cast<uint16_t>(s.pcMask & 0x0FFF);
  // 1. Key.
  if (ctx.keyMask != 0 && notes != 0) {
    int t = 0;
    if (transposeToFit(ctx.keyMask, notes, t)) {
      r.transpose = t;
      cost += kPerSemitone * static_cast<float>(std::abs(t));
      notes = transposeMask(notes, t);
      if (withWhy) {
        char b[48];
        std::snprintf(b, sizeof b, "Fits after %s%d st", t < 0 ? "\xE2\x88\x92" : "+", std::abs(t));
        keyWhy = t == 0 ? "Fits as is" : b;
      }
    } else {
      r.inKey = false;
      cost += kOutOfKey + kPerClash * static_cast<float>(clashes(ctx.keyMask, notes));
      if (withWhy) keyWhy = "Out of key";
    }
    if (s.keyHeard) factor *= kHeardKey;
  }
  // 2. Chord: the share of the chord's notes the sound covers (after the move).
  if (ctx.chordMask != 0 && notes != 0 && r.inKey) {
    const int chord = bits(ctx.chordMask);
    const int covered = bits(static_cast<uint16_t>(ctx.chordMask & notes));
    cost += kChordWeight * (1.0f - static_cast<float>(covered) / static_cast<float>(chord));
    if (ctx.keyMask == 0 && s.keyHeard) factor *= kHeardKey;
  }
  // 3. Tempo (loops only).
  if (s.loop && s.bpm > 0 && ctx.bpm > 0) {
    double ratio = 1;
    cost += tempoCost(s.bpm, ctx.bpm, &ratio);
    r.tempoRatio = ratio;
    if (withWhy) {
      char b[48];
      const double raw = ctx.bpm / s.bpm;  // the stretch before half / double time
      const char* how = std::fabs(std::log(raw / ratio)) < 1e-9 ? "" : raw > ratio ? " (half time)" : " (double time)";
      std::snprintf(b, sizeof b, "%.0f BPM%s", s.bpm, how);
      tempoWhy = b;
    }
    if (s.bpmHeard) factor *= kHeardTempo;
  }
  r.score = static_cast<float>(clampSafe(static_cast<double>((1.0f - cost) * factor), 0.0, 1.0));
  if (!withWhy) return r;
  r.why = keyWhy;
  if (!tempoWhy.empty()) r.why += (r.why.empty() ? "" : " \xC2\xB7 ") + tempoWhy;
  if (r.why.empty()) r.why = "Fits";
  return r;
}

SongContext contextAt(const Song& s, Tick t) {
  SongContext c;
  const ops::KeyAt k = ops::keyAt(s, t);
  if (k.found()) c.keyMask = ops::keyMask(k.root, k.scale);
  const std::vector<HarmonySpan> spans = ops::harmonyTimeline(s, t + 1);
  if (const HarmonySpan* h = harmonySpanAt(spans.data(), static_cast<int>(spans.size()), static_cast<double>(t))) {
    if (h->keyMask != 0) c.keyMask = h->keyMask;  // the harmony's own key wins over a marker
    if (h->hasChord()) c.chordMask = static_cast<uint16_t>(h->pcMask & 0x0FFF);
  }
  TempoMap tm;
  tm.build(s);
  c.bpm = tm.bpmAt(static_cast<double>(t));
  return c;
}

}  // namespace gl::fit
