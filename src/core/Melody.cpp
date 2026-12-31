// Gridline — K-102: the melody generator (see Melody.h).
#include "Melody.h"
#include <algorithm>
#include <cmath>
#include "NoteTools.h"
#include "ClampSafe.h"

namespace gl::melody {

namespace {

constexpr double kPi = 3.14159265358979323846;

// splitmix64: the same numbers on every computer
struct Rng {
  uint64_t s;
  explicit Rng(uint64_t seed) : s(seed * 0x9E3779B97F4A7C15ull + 0x2545F4914F6CDD1Dull) {}
  uint64_t next() {
    uint64_t z = (s += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
  }
  double uni() { return static_cast<double>(next() >> 11) * (1.0 / 9007199254740992.0); }
  int range(int n) { return n <= 1 ? 0 : static_cast<int>(next() % static_cast<uint64_t>(n)); }
};

// Rhythm cells in twelfths of a beat (so triplets and sixteenths both fit).
struct Cell {
  int d[5];
  int n;
  int units() const {
    int u = 0;
    for (int i = 0; i < n; ++i) u += d[i];
    return u;
  }
};
const std::vector<Cell>& cellsOf(Rhythm r) {
  static const std::vector<Cell> straight = {{{12}, 1}, {{6, 6}, 2}, {{3, 3, 6}, 3}, {{6, 3, 3}, 3}, {{3, 3, 3, 3}, 4}, {{24}, 1}, {{48}, 1}};
  static const std::vector<Cell> swing = {{{8, 4}, 2}, {{12}, 1}, {{8, 4, 8, 4}, 4}, {{16, 8}, 2}, {{24}, 1}, {{48}, 1}};
  static const std::vector<Cell> sync = {{{6, 12, 6}, 3}, {{3, 6, 3}, 3}, {{6, 6}, 2}, {{18, 6}, 2}, {{6, 18}, 2}, {{12}, 1}, {{48}, 1}};
  static const std::vector<Cell> dotted = {{{9, 3}, 2}, {{18, 6}, 2}, {{12}, 1}, {{9, 9, 6}, 3}, {{24}, 1}, {{48}, 1}};
  static const std::vector<Cell> triplet = {{{4, 4, 4}, 3}, {{8, 4}, 2}, {{12}, 1}, {{16, 8}, 2}, {{24}, 1}, {{48}, 1}};
  switch (r) {
    case Rhythm::Swing: return swing;
    case Rhythm::Syncopated: return sync;
    case Rhythm::Dotted: return dotted;
    case Rhythm::Triplet: return triplet;
    default: return straight;
  }
}

double notesPerBeatFor(double density) { return 0.25 + 3.75 * std::pow(std::clamp(density, 0.0, 1.0), 1.3); }

double curve(Contour c, double x, double p1, double p2) {
  switch (c) {
    case Contour::Rise: return x;
    case Contour::Fall: return 1.0 - x;
    case Contour::Wave: return 0.5 + 0.5 * std::sin(2 * kPi * x);
    case Contour::Free: return std::clamp(0.5 + 0.3 * std::sin(2 * kPi * (x * 1.3 + p1)) + 0.2 * std::sin(2 * kPi * (x * 2.7 + p2)), 0.0, 1.0);
    default: return std::sin(kPi * x);
  }
}

struct Onset {
  Tick at = 0, len = 0;  // ticks from the phrase start
};

int pc(int p) { return ((p % 12) + 12) % 12; }

}  // namespace

const char* rhythmName(Rhythm r) {
  static const char* const n[] = {"Straight", "Swing", "Syncopated", "Dotted", "Triplet"};
  return n[std::min<int>(static_cast<int>(r), 4)];
}
const char* lengthName(Length l) {
  static const char* const n[] = {"Short", "Mixed", "Long"};
  return n[std::min<int>(static_cast<int>(l), 2)];
}
const char* contourName(Contour c) {
  static const char* const n[] = {"Arch", "Rise", "Fall", "Wave", "Free"};
  return n[std::min<int>(static_cast<int>(c), 4)];
}

std::vector<Note> generate(const Context& cx, const Settings& in) {
  std::vector<Note> out;
  Settings s = in;
  s.low = std::clamp(s.low, 0, 126);
  s.high = gl::clampSafe(s.high, s.low + 1, 127);
  if (s.high - s.low < 5) s.high = std::min(127, s.low + 5);
  s.density = std::clamp(s.density, 0.0, 1.0);
  s.chordTones = std::clamp(s.chordTones, 0.0, 1.0);
  s.leaps = std::clamp(s.leaps, 0.0, 1.0);
  s.repeat = std::clamp(s.repeat, 0.0, 1.0);
  s.phraseBars = s.phraseBars <= 1 ? 1 : s.phraseBars <= 2 ? 2 : s.phraseBars <= 4 ? 4 : 8;
  const Tick beat = std::max<Tick>(1, cx.beat), bar = std::max<Tick>(beat, cx.bar);
  if (cx.end <= cx.start) return out;
  Rng rng(s.seed);
  const double p1 = rng.uni(), p2 = rng.uni();
  const int keyScale = cx.keyScale <= 0 ? 1 : cx.keyScale;
  const double target = notesPerBeatFor(s.density);
  const double gate = s.length == Length::Short ? 0.55 : s.length == Length::Long ? 1.0 : 0.85;
  auto tick12 = [&](int units) { return static_cast<Tick>(std::llround(static_cast<double>(beat) * units / 12.0)); };

  // the chord at a tick (the key's tonic triad where none sounds)
  ChordSpan tonic;
  tonic.root = pc(cx.keyRoot);
  {
    const auto& sc = tools::scales();
    const auto& st = sc[static_cast<size_t>(gl::clampSafe(keyScale, 1, static_cast<int>(sc.size()) - 1))].steps;
    const int third = st.size() >= 3 ? st[2] : 4, fifth = st.size() >= 5 ? st[4] : 7;
    tonic.tones[static_cast<size_t>(tonic.root)] = true;
    tonic.tones[static_cast<size_t>(pc(tonic.root + third))] = true;
    tonic.tones[static_cast<size_t>(pc(tonic.root + fifth))] = true;
    tonic.third = pc(tonic.root + third);
  }
  auto chordAt = [&](Tick t) -> const ChordSpan& {
    for (const ChordSpan& c : cx.chords)
      if (t >= c.start && t < c.end) return c;
    return tonic;
  };
  auto inScale = [&](int p) { return tools::inScale(p, cx.keyRoot, keyScale); };

  // one phrase's rhythm
  const Tick phraseLen = bar * s.phraseBars;
  auto rhythmFor = [&](Tick len) {
    std::vector<Onset> on;
    const auto& cells = cellsOf(s.rhythm);
    const int barUnits = static_cast<int>(std::llround(12.0 * static_cast<double>(bar) / static_cast<double>(beat)));
    for (Tick b0 = 0; b0 < len; b0 += bar) {
      int u = 0;
      while (u < barUnits) {
        double total = 0;
        std::vector<double> w(cells.size(), 0.0);
        for (size_t i = 0; i < cells.size(); ++i) {
          const int cu = cells[i].units();
          if (cu > barUnits - u) continue;
          if (cu == 48 && u != 0) continue;  // a whole-bar note starts the bar
          const double npb = cells[i].n / (cu / 12.0);
          w[i] = std::exp(-2.2 * std::fabs(npb - target));
          total += w[i];
        }
        if (total <= 0) {
          // nothing fits the bar's rest (an odd meter): one note for it
          on.push_back({b0 + tick12(u), tick12(barUnits - u)});
          break;
        }
        double r = rng.uni() * total;
        size_t pick = 0;
        for (size_t i = 0; i < cells.size(); ++i) {
          if (w[i] <= 0) continue;
          pick = i;
          if ((r -= w[i]) <= 0) break;
        }
        int at = u;
        for (int k = 0; k < cells[pick].n; ++k) {
          on.push_back({b0 + tick12(at), tick12(cells[pick].d[k])});
          at += cells[pick].d[k];
        }
        u += cells[pick].units();
      }
    }
    // the phrase ends on a held note and a rest: the last beat is a rest, the note before it is held
    if (len >= 2 * beat && on.size() >= 2) {
      const Tick restAt = len - beat;
      while (on.size() > 1 && on.back().at >= restAt) on.pop_back();
      on.back().len = restAt - on.back().at;
    }
    on.erase(std::remove_if(on.begin(), on.end(), [&](const Onset& o) { return o.at >= len || o.len <= 0; }), on.end());
    return on;
  };

  int prev = -1, prevStep = 0;  // last pitch and the last interval (for leap answers)
  std::vector<Onset> motifRhythm;
  std::vector<int> motifIntervals;
  int phraseIndex = 0;
  for (Tick ph = cx.start; ph < cx.end; ph += phraseLen, ++phraseIndex) {
    const Tick len = std::min(phraseLen, cx.end - ph);
    const bool reuse = phraseIndex > 0 && !motifRhythm.empty() && rng.uni() < s.repeat && len == phraseLen;
    std::vector<Onset> on = reuse ? motifRhythm : rhythmFor(len);
    std::vector<int> pitches;
    for (size_t i = 0; i < on.size(); ++i) {
      const Tick t = ph + on[i].at;
      const ChordSpan& ch = chordAt(t);
      const bool barLine = (t - cx.start) % bar == 0;
      const bool strong = (t - cx.start) % beat == 0;
      const bool last = i + 1 == on.size();
      const double x = static_cast<double>(on[i].at) / static_cast<double>(std::max<Tick>(1, len));
      const double tgt = s.low + (s.high - s.low) * (0.15 + 0.7 * curve(s.contour, x, p1, p2));
      int chosen = -1;
      if (reuse && !last && i > 0 && i - 1 < motifIntervals.size() && prev >= 0) {
        // the motif's interval, kept in the scale and the range
        int p = prev + motifIntervals[i - 1];
        while (p > s.high) p -= 12;
        while (p < s.low) p += 12;
        if (!inScale(p)) p = tools::snapPitchToScale(p, cx.keyRoot, keyScale);
        if (strong && !ch.tones[static_cast<size_t>(pc(p))] && rng.uni() < s.chordTones) {
          int best = -1;
          for (int d = 0; d <= 6 && best < 0; ++d)
            for (int q : {p - d, p + d})
              if (best < 0 && q >= s.low && q <= s.high && ch.tones[static_cast<size_t>(pc(q))]) best = q;
          if (best >= 0) p = best;
        }
        if (p >= s.low && p <= s.high) chosen = p;
      }
      if (chosen < 0 && last) {
        // cadence: the root or the third of the chord, nearest the last note
        int best = -1, bd = 1000;
        const int ref = prev >= 0 ? prev : static_cast<int>(std::lround(tgt));
        for (int p = s.low; p <= s.high; ++p) {
          const int q = pc(p);
          if (q != ch.root && q != ch.third) continue;
          const int d = std::abs(p - ref) + (q == ch.root ? 0 : 1);
          if (d < bd) bd = d, best = p;
        }
        chosen = best;
      }
      if (chosen < 0) {
        const bool needChord = strong && rng.uni() < s.chordTones;
        struct C {
          int p;
          double sc;
        };
        std::vector<C> cands;
        const int reach = prev < 0 ? 24 : 7;
        for (int p = s.low; p <= s.high; ++p) {
          if (prev >= 0 && std::abs(p - prev) > reach) continue;
          const bool tone = ch.tones[static_cast<size_t>(pc(p))];
          if (!inScale(p) && !tone) continue;
          if (needChord && !tone) continue;
          double sc = 0;
          if (tone && strong) sc += 3.0 * s.chordTones;
          sc -= 0.4 * std::fabs(p - tgt);
          if (prev >= 0) {
            const int iv = p - prev, ai = std::abs(iv);
            if (ai >= 1 && ai <= 2) sc += 1.0;
            if (ai > 4) sc -= 2.0 * (1.0 - s.leaps);
            if (std::abs(prevStep) > 4 && !(ai <= 2 && ai >= 1 && (iv > 0) != (prevStep > 0))) sc -= 2.0;
            if (pc(prev) == pc(cx.keyRoot - 1) && iv == 1) sc += 1.0;
            if (ai == 0) sc -= 0.5;
          }
          if (barLine && tone) sc += 0.3;
          cands.push_back({p, sc});
        }
        if (cands.empty()) {
          // nothing within reach: the nearest chord tone in the range
          int best = -1, bd = 1000;
          for (int p = s.low; p <= s.high; ++p)
            if (ch.tones[static_cast<size_t>(pc(p))] && std::abs(p - (prev >= 0 ? prev : static_cast<int>(tgt))) < bd)
              bd = std::abs(p - (prev >= 0 ? prev : static_cast<int>(tgt))), best = p;
          chosen = best >= 0 ? best : gl::clampSafe(static_cast<int>(std::lround(tgt)), s.low, s.high);
        } else {
          std::stable_sort(cands.begin(), cands.end(), [](const C& a, const C& b) { return a.sc > b.sc; });
          const double r = rng.uni();
          const size_t k = cands.size() >= 3 ? (r < 0.6 ? 0 : r < 0.9 ? 1 : 2) : cands.size() == 2 ? (r < 0.7 ? 0 : 1) : 0;
          chosen = cands[k].p;
        }
      }
      prevStep = prev >= 0 ? chosen - prev : 0;
      prev = chosen;
      pitches.push_back(chosen);
      Note n;
      n.start = t;
      const Tick held = on[i].len;
      const double g = (s.length == Length::Mixed && rng.uni() < 0.25) || last ? 1.0 : gate;
      n.length = std::max<Tick>(1, static_cast<Tick>(std::llround(static_cast<double>(held) * g)));
      if (n.start + n.length > cx.end) n.length = std::max<Tick>(1, cx.end - n.start);
      n.pitch = chosen;
      const int base = barLine ? 100 : strong ? 84 : 76;
      n.velocity = std::clamp(base + rng.range(9) - 4, 1, 127);
      out.push_back(n);
    }
    if (phraseIndex == 0) {
      motifRhythm = on;
      motifIntervals.clear();
      for (size_t i = 1; i < pitches.size(); ++i) motifIntervals.push_back(pitches[i] - pitches[i - 1]);
    }
  }
  return out;
}

double strongBeatChordShare(const Context& cx, const std::vector<Note>& notes) {
  const Tick beat = std::max<Tick>(1, cx.beat);
  int strong = 0, onTone = 0;
  for (const Note& n : notes) {
    if ((n.start - cx.start) % beat != 0) continue;
    const ChordSpan* ch = nullptr;
    for (const ChordSpan& c : cx.chords)
      if (n.start >= c.start && n.start < c.end) ch = &c;
    if (!ch) continue;
    ++strong;
    if (ch->tones[static_cast<size_t>(pc(n.pitch))]) ++onTone;
  }
  return strong ? static_cast<double>(onTone) / strong : 1.0;
}

}  // namespace gl::melody
