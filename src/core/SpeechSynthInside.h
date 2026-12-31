// Gridline - K-487 phase 3 / K-603: the inside of Speech engine 2's voice (SpeechSynth.h), shared by the speaking voice and the
// singing one (SingVoice.h): the sounds' targets, how the mouth gets from one to the next, and the throat that makes the sound a
// millisecond at a time. The targets are Gridline's own numbers for a General American voice, chosen by measurement and by ear.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <random>
#include "ClampSafe.h"
#include "SpeechSynth.h"

namespace gl::speech::synth::inside {

constexpr double kPi = 3.14159265358979323846;

enum class Kind { Vowel, Glide, Nasal, Stop, Hiss, Breath, Affricate };
struct Target {
  double f1 = 0, f2 = 0, f3 = 0;
};
struct Phone {
  Kind kind = Kind::Vowel;
  bool voiced = true;
  Target a, b;          // where the mouth stands, and for a diphthong where it goes (b.f1 0: it stays)
  double level = 1;     // of the voice
  double hiss = 0;      // of the noise
  double n1 = 0, g1 = 0, n2 = 0, g2 = 0, flat = 0;  // the noise: two peaks (Hz, amount) and the rest
  double lean = 0;      // a consonant's F2 just beside a vowel: this much of the vowel's, the rest its own
};

inline const std::map<std::string, Phone>& phones() {
  using K = Kind;
  static const std::map<std::string, Phone> m = [] {
    std::map<std::string, Phone> p;
    const auto vowel = [&](const char* n, Target a, Target b = {0, 0, 0}) {
      Phone x;
      x.a = a, x.b = b;
      p[n] = x;
    };
    vowel("IY", {290, 2280, 2960}), vowel("IH", {410, 1950, 2560}), vowel("EH", {560, 1790, 2500}), vowel("AE", {690, 1690, 2430}), vowel("AA", {730, 1110, 2470});
    vowel("AO", {590, 870, 2450}), vowel("UH", {450, 1070, 2260}), vowel("UW", {320, 960, 2250}), vowel("AH", {630, 1210, 2420}), vowel("ER", {480, 1340, 1680});
    vowel("ax", {500, 1430, 2450});  // the weak vowel
    vowel("EY", {490, 1930, 2540}, {340, 2210, 2800}), vowel("OW", {540, 980, 2380}, {370, 830, 2300}), vowel("AY", {720, 1200, 2470}, {390, 2030, 2620});
    vowel("AW", {720, 1290, 2450}, {430, 900, 2330}), vowel("OY", {530, 850, 2400}, {390, 1980, 2560});
    p["IY"].level = p["IH"].level = 1.25, p["UW"].level = p["EY"].level = 1.2;  // closed vowels are softer by nature: less so here
    const auto glide = [&](const char* n, Target a, double level) {
      Phone x;
      x.kind = K::Glide, x.a = a, x.level = level;
      p[n] = x;
    };
    glide("W", {300, 660, 2200}, 0.6), glide("Y", {270, 2220, 2980}, 0.65), glide("R", {330, 1180, 1580}, 0.7), glide("L", {350, 1080, 2700}, 0.65);
    const auto nasal = [&](const char* n, Target a, double lean) {
      Phone x;
      x.kind = K::Nasal, x.a = a, x.level = 0.5, x.lean = lean;
      p[n] = x;
    };
    nasal("M", {280, 950, 2200}, 0.75), nasal("N", {280, 1700, 2620}, 0.45), nasal("NG", {280, 2150, 2700}, 0.8);
    const auto noisy = [&](const char* n, K k, bool voiced, Target a, double lean, double level, double hiss, double n1, double g1, double n2, double g2, double flat) {
      Phone x;
      x.kind = k, x.voiced = voiced, x.a = a, x.lean = lean, x.level = level, x.hiss = hiss, x.n1 = n1, x.g1 = g1, x.n2 = n2, x.g2 = g2, x.flat = flat;
      p[n] = x;
    };
    noisy("P", K::Stop, false, {220, 850, 2150}, 0.75, 0, 0.50, 900, 0.7, 2200, 0.25, 0.10), noisy("B", K::Stop, true, {220, 850, 2150}, 0.75, 0.16, 0.35, 700, 0.8, 1900, 0.25, 0.08);
    noisy("T", K::Stop, false, {220, 1750, 2650}, 0.45, 0, 0.80, 4200, 0.7, 6800, 0.6, 0.06), noisy("D", K::Stop, true, {220, 1720, 2650}, 0.45, 0.16, 0.45, 3700, 0.7, 6000, 0.45, 0.06);
    noisy("K", K::Stop, false, {220, 1950, 2400}, 0.85, 0, 0.75, 1900, 1.0, 4600, 0.18, 0.03), noisy("G", K::Stop, true, {220, 1950, 2400}, 0.85, 0.16, 0.45, 1800, 1.0, 4200, 0.15, 0.03);
    noisy("S", K::Hiss, false, {300, 1700, 2600}, 0.5, 0, 0.60, 5600, 0.75, 8200, 0.85, 0.02), noisy("Z", K::Hiss, true, {280, 1700, 2600}, 0.5, 0.30, 0.22, 5500, 0.75, 8000, 0.8, 0.02);
    noisy("SH", K::Hiss, false, {300, 1850, 2550}, 0.5, 0, 1.0, 2700, 0.95, 4400, 0.38, 0.01), noisy("ZH", K::Hiss, true, {280, 1850, 2550}, 0.5, 0.30, 0.29, 2600, 0.95, 4300, 0.35, 0.01);
    noisy("F", K::Hiss, false, {300, 950, 2150}, 0.7, 0, 0.40, 1500, 0.2, 7500, 0.55, 0.45), noisy("V", K::Hiss, true, {280, 950, 2150}, 0.7, 0.42, 0.05, 1500, 0.25, 7000, 0.4, 0.40);
    noisy("TH", K::Hiss, false, {300, 1400, 2600}, 0.55, 0, 0.40, 1600, 0.15, 6300, 0.6, 0.40), noisy("DH", K::Hiss, true, {280, 1400, 2600}, 0.55, 0.45, 0.035, 1600, 0.15, 6000, 0.45, 0.35);
    noisy("HH", K::Breath, false, {500, 1500, 2500}, 1.0, 0, 0, 1500, 0, 5000, 0, 0);
    noisy("CH", K::Affricate, false, {220, 1850, 2550}, 0.5, 0, 1.0, 2800, 0.95, 4500, 0.38, 0.02), noisy("JH", K::Affricate, true, {220, 1850, 2550}, 0.5, 0.18, 0.50, 2600, 0.85, 4500, 0.45, 0.03);
    return p;
  }();
  return m;
}

// ---- lines over time -----------------------------------------------------------------------------------------------

// Points in time joined by smooth bends; read forwards.
struct Track {
  std::vector<std::pair<double, double>> pts;
  size_t at = 0;
  void put(double t, double v) {
    if (!pts.empty()) t = std::max(t, pts.back().first);
    pts.emplace_back(t, v);
  }
  double last() const { return pts.empty() ? 0 : pts.back().second; }
  double read(double t) {
    if (pts.empty()) return 0;
    while (at + 1 < pts.size() && pts[at + 1].first <= t) ++at;
    const auto& a = pts[at];
    if (at + 1 >= pts.size() || t <= a.first) return a.second;
    const auto& b = pts[at + 1];
    const double x = (t - a.first) / (b.first - a.first);
    return a.second + (b.second - a.second) * (0.5 - 0.5 * std::cos(kPi * x));
  }
};

struct Segment {
  const Phone* p = nullptr;  // nullptr: silence
  double t0 = 0, t1 = 0;
  int stress = 0;
  bool first = false;        // starts a syllable
  bool flap = false;
  bool afterS = false;       // P T K with no breath after them
  bool light = false;        // in a small word
  double semis = 0;          // the word's own offset
  double from = 0, to = 0;
};

template <class T>
struct LinesOf {
  T f1, f2, f3, b1, voice, breath, hiss, n1, g1, n2, g2, flat, zero, pitch;
  double end = 0;
};
using Lines = LinesOf<Track>;

inline bool open(const Segment* s) { return s && s->p && (s->p->kind == Kind::Vowel || s->p->kind == Kind::Glide); }
inline bool closing(const Phone& p) { return p.kind == Kind::Stop || p.kind == Kind::Affricate; }

// How the mouth stands where an open sound meets its neighbour: `v` its own target there, `c` the other one.
inline Target meeting(const Target& v, const Segment* c, bool startOfC) {
  if (!c || !c->p) return v;
  const Phone& p = *c->p;
  if (open(c)) {
    const Target& o = startOfC || p.b.f1 <= 0 ? p.a : p.b;
    return {(v.f1 + o.f1) / 2, (v.f2 + o.f2) / 2, (v.f3 + o.f3) / 2};
  }
  if (p.kind == Kind::Breath) return v;
  Target r;
  const bool back = p.a.f2 == 1950 || p.a.f2 == 2150;  // K G NG: where the tongue meets the roof follows the vowel
  r.f1 = p.a.f1 + (v.f1 - p.a.f1) * (p.kind == Kind::Hiss ? 0.45 : 0.35);
  r.f2 = back ? std::min(2450.0, v.f2 * 1.12 + 120) : p.lean * v.f2 + (1 - p.lean) * p.a.f2;
  r.f3 = back ? std::max(r.f2 + 280, std::min(v.f3 - 150, 2500.0)) : 0.5 * v.f3 + 0.5 * p.a.f3;
  return r;
}
inline double glideTime(const Segment* c) {  // how long the mouth takes to or from a neighbour
  if (!c || !c->p) return 0.02;
  switch (c->p->kind) {
    case Kind::Vowel: return 0.06;
    case Kind::Glide: return 0.065;
    case Kind::Breath: return 0.02;
    default: return c->p->lean > 0.8 ? 0.06 : c->p->lean > 0.65 ? 0.038 : 0.05;
  }
}

// How clearly it says its consonants. As it is here, it is the speaking voice; the singing one sets its own.
struct Say {
  double move = 1;       // the way between a consonant and an open sound: its length
  double burst = 1, breath = 1, late = 1;  // P T K B D G: the burst, the breath after it and how long the voice waits
  double endBurst = 0.45;                  // a last one's burst
  double hiss = 1, nasal = 1, glide = 1, bar = 1;  // levels: S and its like, M N NG, W Y R L, the voice behind a closed mouth
  double faintHiss = 1, faintVoice = 1;            // V and DH: their noise, the voice in them
};

// The lines of one sound after another. An open sound can be put down in two parts, its beginning when it starts and its end
// once that is known (a held note); every other sound is put down whole.
enum class Part { Whole, Start, End };
template <class T>
struct Drawer {
  LinesOf<T>& l;
  Say say = {};
  double q = 1;              // ramps go with the speed, within reason
  Target now = {500, 1500, 2500};
  double lateVoice = 0;      // breath after P T K: the next sound's voice starts this much later

  void put(const Segment* prev, const Segment& s, const Segment* next, Part part = Part::Whole) {
    const auto mouth = [&](double t, const Target& x) { l.f1.put(t, x.f1), l.f2.put(t, x.f2), l.f3.put(t, x.f3), now = x; };
    const auto noise = [&](double t, const Phone& p) { l.n1.put(t, p.n1), l.g1.put(t, p.g1), l.n2.put(t, p.n2), l.g2.put(t, p.g2), l.flat.put(t, p.flat); };
    const double len = s.t1 - s.t0;
    l.end = s.t1;
    if (!s.p) {
      l.voice.put(s.t0 + 0.012, 0), l.breath.put(s.t0 + 0.02, 0), l.hiss.put(s.t0 + 0.01, 0), l.b1.put(s.t0 + 0.02, 80);
      l.voice.put(s.t1, 0), l.breath.put(s.t1, 0), l.hiss.put(s.t1, 0);
      if (open(next)) mouth(s.t1, next->p->a);
      lateVoice = 0;
      return;
    }
    const Phone& p = *s.p;
    if (open(&s)) {
      const Target from = p.a, to = p.b.f1 > 0 ? p.b : p.a;
      const double in = std::min(glideTime(prev) * q * say.move, len * 0.45), out = std::min(glideTime(next) * q * say.move, len * 0.45);
      // Short and light vowels do not quite arrive.
      const double miss = p.kind == Kind::Vowel && s.stress == 0 ? std::min(0.25, 0.02 / std::max(0.02, len)) : 0;
      const Target start = meeting(from, prev, false), stop = meeting(to, next, true);
      const auto lazy = [&](const Target& x) {
        return Target{x.f1 + miss * ((start.f1 + stop.f1) / 2 - x.f1), x.f2 + miss * ((start.f2 + stop.f2) / 2 - x.f2), x.f3 + miss * ((start.f3 + stop.f3) / 2 - x.f3)};
      };
      if (part != Part::End) {
        mouth(s.t0, start);
        mouth(s.t0 + (p.b.f1 > 0 ? std::min(in, len * 0.3) : in), lazy(from));
      }
      if (part == Part::Start) {
      } else if (p.b.f1 > 0) {
        mouth(part == Part::End ? std::max(s.t0 + len * 0.38, s.t1 - 0.19) : s.t0 + len * 0.38, lazy(from));  // (held: it turns at the end)
        mouth(std::max(s.t0 + len * 0.72, s.t1 - out), lazy(to));
      } else {
        mouth(s.t1 - out, lazy(to));
      }
      if (part != Part::Start) mouth(s.t1, stop);
      const double strong = p.level * (p.kind == Kind::Vowel ? (s.stress == 1 ? 1.0 : s.stress == 2 ? 0.85 : 0.72) : 0.9 * say.glide) * (s.light ? 0.85 : 1.0);
      const bool fresh = !prev || !prev->p;
      if (part == Part::End) {
      } else if (lateVoice > 0) {
        const double late = std::min(lateVoice, len * 0.5);
        l.breath.put(s.t0, 0.5 * say.breath), l.breath.put(s.t0 + late * 0.7, 0.42 * say.breath), l.breath.put(s.t0 + late + 0.02, 0);
        l.b1.put(s.t0, 240), l.b1.put(s.t0 + late, 240), l.b1.put(s.t0 + late + 0.015, 80);
        l.voice.put(s.t0 + late - 0.004, 0), l.voice.put(s.t0 + late + 0.014, strong);
      } else {
        l.b1.put(s.t0, l.b1.last()), l.b1.put(s.t0 + 0.012, 80);
        l.breath.put(s.t0 + 0.02, 0);
        const double ramp = fresh ? 0.03 : prev && prev->p && closing(*prev->p) ? 0.010 : 0.02;
        l.voice.put(s.t0, l.voice.last()), l.voice.put(s.t0 + std::min(ramp, len * 0.4), strong);
      }
      if (part != Part::End) {
        lateVoice = 0;
        l.hiss.put(s.t0 + 0.012, 0), l.zero.put(s.t0 + 0.012, 0);
      }
      if (part == Part::Start) return;
      const bool last = !next || !next->p;
      if (last) l.voice.put(s.t1 - std::min(0.16, len * 0.6), strong);
      l.voice.put(s.t1 - (last ? std::min(0.07, len * 0.5) : 0.012), strong * (last ? 0.85 : 1.0));
      if (last) l.voice.put(s.t1, 0), l.breath.put(s.t1 - 0.05, 0), l.breath.put(s.t1 - 0.01, 0.06);
      else if (next->p->kind == Kind::Breath || (!next->p->voiced && next->p->kind == Kind::Hiss)) l.voice.put(s.t1 + 0.004, 0);
      else if (closing(*next->p)) l.voice.put(s.t1 + 0.002, next->p->voiced ? next->p->level : 0.0);
      else l.voice.put(s.t1, open(next) ? strong * 0.5 + 0.5 * next->p->level * 0.8 : strong * 0.75);
      l.hiss.put(s.t1 - 0.012, 0);
      const double nz = next && next->p && next->p->kind == Kind::Nasal ? 0.35 : 0;
      l.zero.put(std::max(s.t0 + 0.012, s.t1 - 0.05), 0), l.zero.put(s.t1 - 0.006, nz);
      return;
    }
    // A consonant: the mouth goes from how the last sound left it to how the next one takes it.
    const Target leaves = open(prev) ? now : p.kind == Kind::Breath && open(next) ? next->p->a : meeting({500, 1450, 2450}, &s, true);
    const Target takes = open(next) ? meeting(next->p->a, &s, false) : p.kind == Kind::Breath ? leaves : meeting({500, 1450, 2450}, &s, false);
    if (p.kind == Kind::Nasal) {
      const Target hold = {p.a.f1, (leaves.f2 + takes.f2) / 2, (leaves.f3 + takes.f3) / 2};
      mouth(s.t0 + 0.004, hold), mouth(s.t1 - 0.004, hold);
      l.voice.put(s.t0 + 0.008, p.level * say.nasal), l.voice.put(s.t1 - 0.01, p.level * say.nasal);
      if (!next || !next->p) l.voice.put(s.t1 - std::min(0.05, len * 0.4), p.level * 0.8 * say.nasal), l.voice.put(s.t1, 0);
      l.zero.put(s.t0 + 0.006, 1), l.zero.put(s.t1 - 0.006, 1), l.zero.put(s.t1 + 0.02, open(next) ? 0.25 : 1);
      l.b1.put(s.t0, 80), l.b1.put(s.t1, 90), l.hiss.put(s.t0 + 0.01, 0), l.breath.put(s.t0 + 0.01, 0);
      return;
    }
    mouth(s.t0, open(prev) ? now : leaves), mouth(s.t1, takes);
    l.zero.put(s.t0 + 0.01, 0), l.zero.put(s.t1, 0);
    if (s.flap) {
      l.voice.put(s.t0 + len * 0.5, 0.22), l.b1.put(s.t0, 90), l.hiss.put(s.t1, 0), l.breath.put(s.t1, 0);
      return;
    }
    if (p.kind == Kind::Breath) {
      const bool between = open(prev);  // "ahead": the voice does not quite stop
      l.b1.put(s.t0, 160), l.b1.put(s.t0 + 0.015, 260), l.b1.put(s.t1, 260);
      l.breath.put(s.t0, 0), l.breath.put(s.t0 + 0.025, 0.42 * say.breath), l.breath.put(s.t1 - 0.01, 0.42 * say.breath), l.breath.put(s.t1 + 0.02, 0);
      l.voice.put(s.t0 + 0.015, between ? 0.18 : 0), l.voice.put(s.t1 - 0.01, between ? 0.18 : 0), l.hiss.put(s.t1, 0);
      return;
    }
    const auto spectrum = [&](double t) {
      Phone k = p;
      if (p.lean > 0.8) k.n1 = std::clamp(open(next) ? takes.f2 * 1.02 : leaves.f2, 1100.0, 3000.0);  // K G: where the tongue is
      noise(t, k);
    };
    l.b1.put(s.t0 + 0.01, p.voiced ? 90 : 160), l.b1.put(s.t1, p.voiced ? 90 : 160), l.breath.put(s.t0 + 0.02, 0);
    if (p.kind == Kind::Hiss) {
      const double r = std::min(p.voiced ? 0.02 : 0.03, len * 0.35);
      const bool faint = p.voiced && p.hiss < 0.06;  // V and DH
      const double soft = faint ? say.faintHiss : 1, hum = faint ? say.faintVoice : 1;
      const double loud = p.hiss * (s.first ? 1.0 : 0.7) * say.hiss * soft;
      l.hiss.put(s.t0 - 0.004, l.hiss.last());
      if (prev && prev->p && prev->p->kind == Kind::Hiss) noise(s.t0 - 0.012, *prev->p);
      spectrum(s.t0);
      l.hiss.put(s.t0 + r, loud), l.hiss.put(s.t1 - r * 0.7, loud);
      spectrum(s.t1);
      if (!next || !next->p || !(next->p->kind == Kind::Hiss)) l.hiss.put(s.t1 + 0.006, 0);
      const bool dying = !next || !next->p || !next->p->voiced;
      l.voice.put(s.t0 + 0.012, p.voiced ? p.level * hum : 0), l.voice.put(s.t1 - (dying ? len * 0.45 : 0.008), p.voiced ? p.level * hum : 0);
      if (dying) l.voice.put(s.t1 - 0.01, 0);
      return;
    }
    // P T K B D G CH JH: shut, then a burst; P T K breathe out before the voice comes back.
    const bool affricate = p.kind == Kind::Affricate;
    const bool end = !next || !next->p;
    const bool opens = open(next);
    const double burst = affricate ? 0 : (p.lean > 0.8 ? 0.020 : p.lean > 0.65 ? 0.009 : 0.014);
    const bool heard = affricate || opens || end || (next->p->kind == Kind::Breath) || (next->p->kind == Kind::Hiss);
    const double let = affricate ? s.t0 + len * 0.42 : heard ? std::max(s.t0 + len * 0.35, s.t1 - burst - (p.voiced ? 0.004 : 0.018)) : s.t1;
    l.hiss.put(s.t0 + 0.004, 0), l.hiss.put(let, 0);
    spectrum(let - 0.004), spectrum(s.t1);
    l.voice.put(s.t0 + 0.012, p.voiced ? p.level * say.bar : 0), l.voice.put(let - 0.004, p.voiced ? p.level * 0.6 * say.bar : 0), l.voice.put(let + 0.004, p.voiced && opens ? p.level : 0), l.voice.put(s.t1, p.voiced && opens ? p.level : 0);
    if (!heard) return;
    const double loud = p.hiss * (end ? say.endBurst : s.first ? 1.0 : 0.75) * say.burst;
    if (affricate) {
      l.hiss.put(let + 0.010, loud), l.hiss.put(s.t1 - 0.02, loud * 0.9), l.hiss.put(s.t1 + 0.004, 0);
      return;
    }
    l.hiss.put(let + 0.002, loud), l.hiss.put(let + burst * 0.6, loud * 0.8), l.hiss.put(let + burst + 0.010, opens && !p.voiced && !s.afterS ? loud * 0.18 : 0);
    if (!p.voiced && opens) {
      lateVoice = s.afterS ? 0 : (next->stress ? 0.038 : 0.018) * q * say.late * (p.lean > 0.8 ? 1.25 : 1.0);
      if (s.afterS) l.breath.put(s.t1, 0);
      else l.breath.put(let + 0.002, 0), l.breath.put(s.t1, 0.5 * say.breath), l.b1.put(s.t1, 240);
      l.hiss.put(s.t1 + 0.006, 0);
    } else {
      l.hiss.put(s.t1 + 0.004, 0);
    }
  }
};
inline Lines lines(const std::vector<Segment>& seg, const Voice& v) {
  Lines l;
  Drawer<Track> d{l};
  d.q = 1.0 / std::clamp(static_cast<double>(v.speed), 0.7, 2.5);
  for (size_t i = 0; i < seg.size(); ++i) d.put(i ? &seg[i - 1] : nullptr, seg[i], i + 1 < seg.size() ? &seg[i + 1] : nullptr);
  return l;
}


// ---- the sound -----------------------------------------------------------------------------------------------------

struct Resonator {
  double a = 1, b = 0, c = 0, y1 = 0, y2 = 0;
  void set(double f, double bw, double sr) {
    f = gl::clampSafe(f, 20.0, sr * 0.47);
    const double r = std::exp(-kPi * bw / sr);
    c = -r * r, b = 2 * r * std::cos(2 * kPi * f / sr), a = 1 - b - c;
  }
  double run(double x) {
    const double y = a * x + b * y1 + c * y2;
    y2 = y1, y1 = y;
    return y;
  }
};
struct AntiResonator {  // the same, turned inside out
  double a = 1, b = 0, c = 0, x1 = 0, x2 = 0;
  void set(double f, double bw, double sr) {
    Resonator r;
    r.set(f, bw, sr);
    a = 1 / r.a, b = -r.b / r.a, c = -r.c / r.a;
  }
  double run(double x) {
    const double y = a * x + b * x1 + c * x2;
    x2 = x1, x1 = x;
    return y;
  }
};
struct Band {  // a noise peak: 1 at its middle, whatever the rate
  double b0 = 0, a1 = 0, a2 = 0, x1 = 0, x2 = 0, y1 = 0, y2 = 0;
  void set(double f, double q, double sr) {
    const double w = 2 * kPi * std::min(f, sr * 0.47) / sr, al = std::sin(w) / (2 * q), a0 = 1 + al;
    b0 = al / a0, a1 = -2 * std::cos(w) / a0, a2 = (1 - al) / a0;
  }
  double run(double x) {
    const double y = b0 * (x - x2) - a1 * y1 - a2 * y2;
    x2 = x1, x1 = x, y2 = y1, y1 = y;
    return y;
  }
};

// One period of the throat's pulse: it opens slowly and shuts at once. `p` 0..1, `d` the step per sample. The corner where it
// shuts is rounded off by what the steps between the samples would alias.
inline double pulse(double p, double d, double open) {
  const auto shape = [&](double x) { return x < open ? (2 - 3 * x / open) * x / open : 0.0; };
  double y = shape(p);
  const auto step = [&](double t) {  // t: samples from the corner
    if (t < 0 && t > -1) return 0.5 * (t + 1) * (t + 1);
    if (t >= 0 && t < 1) return -0.5 * (1 - t) * (1 - t);
    return 0.0;
  };
  const auto bend = [&](double t) {
    if (t < 0 && t > -1) return (t + 1) * (t + 1) * (t + 1) / 6;
    if (t >= 0 && t < 1) return (1 - t) * (1 - t) * (1 - t) / 6;
    return 0.0;
  };
  const double shut = (p - open) / d;
  y += 1.0 * step(shut) + (4 / open) * d * bend(shut);
  const double begin = p < 0.5 ? p / d : (p - 1) / d;
  y += (2 / open) * d * bend(begin);
  return y;
}

// One moment of the lines (a millisecond): what the throat and the mouth do until the next.
struct Frame {
  double f1 = 500, f2 = 1500, f3 = 2500, b1 = 80;
  double n1 = 0, n2 = 0, zero = 0;
  double voice = 0, breath = 0, hiss = 0, g1 = 0, g2 = 0, flat = 0;
  double semis = 0;                          // of Voice::pitch
  double size = 1, breathy = 0, rough = 0;   // the character
  double effort = 0;                         // -1 soft .. 1 loud: how the throat closes, not how loud it is
  // Singing (K-603). `folds` 0: the speaking voice's plain pulse, and nothing below is read.
  double folds = 0;    // how the vocal folds close: 0.3 pressed .. 2.7 breathy (Folds)
  double cluster = 0;  // 0..1: the third to fifth resonance drawn together, which is what carries over a band
  double loose = 0;    // 0..1: how unlike one another the pulses are
};

// One pulse of the vocal folds, as the air's flow changes. The shape is the one of Fant, Liljencrants and Lin (1985) with Fant's
// single parameter (1995): 0.3 closes fast and early and is bright, 2.7 never quite closes and is nearly a pure tone.
struct Folds {
  static constexpr double kLow = 0.3, kHigh = 2.7;
  static constexpr int kRows = 49, kPartials = 16;
  struct Row {
    double te, tp, ta, alpha, eps, e0;  // in periods; the open part's growth, the closing's, the open part's height
    double power[kPartials];            // of its partials, the closing's steepness being 1
  };
  static const std::array<Row, kRows>& rows() {
    static const std::array<Row, kRows> table = [] {
      std::array<Row, kRows> t{};
      for (int i = 0; i < kRows; ++i) t[static_cast<size_t>(i)] = solve(kLow + (kHigh - kLow) * i / (kRows - 1));
      return t;
    }();
    return table;
  }
  static Row solve(double rd) {
    Row r{};
    const double ra = (-1 + 4.8 * rd) / 100, rk = (22.4 + 11.8 * rd) / 100, rg = rk / (4 * (0.11 * rd / (0.5 + 1.2 * rk) - ra));
    r.tp = 1 / (2 * rg), r.te = std::min(r.tp * (1 + rk), 0.98), r.ta = ra;
    const double rest = 1 - r.te;
    r.eps = 1 / r.ta;
    for (int i = 0; i < 60; ++i) r.eps = (1 - std::exp(-r.eps * rest)) / r.ta;
    // The flow comes back to where it was: as much rising as falling.
    const double back = (1 / (r.eps * r.ta)) * ((1 - std::exp(-r.eps * rest)) / r.eps - rest * std::exp(-r.eps * rest));
    const double w = kPi / r.tp;
    const auto area = [&](double a) {
      const double e0 = -1 / (std::exp(a * r.te) * std::sin(w * r.te));
      return e0 * (std::exp(a * r.te) * (a * std::sin(w * r.te) - w * std::cos(w * r.te)) + w) / (a * a + w * w) - back;
    };
    double lo = -30, hi = 200;
    for (int i = 0; i < 80; ++i) {
      const double mid = (lo + hi) / 2;
      (area(mid) > 0 ? lo : hi) = mid;
    }
    r.alpha = (lo + hi) / 2, r.e0 = -1 / (std::exp(r.alpha * r.te) * std::sin(w * r.te));
    constexpr int kN = 2048;
    for (int k = 1; k <= kPartials; ++k) {
      double re = 0, im = 0;
      for (int i = 0; i < kN; ++i) {
        const double x = (i + 0.5) / kN, y = at(r, x);
        re += y * std::cos(2 * kPi * k * x), im += y * std::sin(2 * kPi * k * x);
      }
      r.power[k - 1] = 4 * (re * re + im * im) / (static_cast<double>(kN) * kN);
    }
    return r;
  }
  static double at(const Row& r, double x) {
    if (x < r.te) return r.e0 * std::exp(r.alpha * x) * std::sin(kPi * x / r.tp);
    return -(std::exp(-r.eps * (x - r.te)) - std::exp(-r.eps * (1 - r.te))) / (r.eps * r.ta);
  }
  // Between two rows. `partials`: their power too.
  static Row row(double rd, bool partials) {
    const std::array<Row, kRows>& t = rows();
    const double p = std::clamp((rd - kLow) / (kHigh - kLow), 0.0, 1.0) * (kRows - 1);
    const int i = std::min(static_cast<int>(p), kRows - 2);
    const Row &a = t[static_cast<size_t>(i)], &b = t[static_cast<size_t>(i) + 1];
    const double x = p - i;
    const auto mix = [&](double u, double v) { return u + (v - u) * x; };
    Row r{};
    r.te = mix(a.te, b.te), r.tp = mix(a.tp, b.tp), r.ta = mix(a.ta, b.ta), r.alpha = mix(a.alpha, b.alpha), r.eps = mix(a.eps, b.eps);
    r.e0 = -1 / (std::exp(r.alpha * r.te) * std::sin(kPi * r.te / r.tp));
    if (partials)
      for (int k = 0; k < kPartials; ++k) r.power[k] = mix(a.power[k], b.power[k]);
    return r;
  }
};
template <class T>
Frame frameAt(LinesOf<T>& l, double t) {
  Frame f;
  f.f1 = l.f1.read(t), f.f2 = l.f2.read(t), f.f3 = l.f3.read(t), f.b1 = l.b1.read(t), f.n1 = l.n1.read(t), f.n2 = l.n2.read(t), f.zero = l.zero.read(t);
  f.voice = l.voice.read(t), f.breath = l.breath.read(t), f.hiss = l.hiss.read(t), f.g1 = l.g1.read(t), f.g2 = l.g2.read(t), f.flat = l.flat.read(t);
  return f;
}

// The third to fifth resonance drawn together by `c`, around 3 kHz for a middle-sized singer.
struct Cluster {
  double f[3], w[3];
  static double lift(double c) { return 1.2 + 2.2 * c; }  // above them, against what they take away there
  static Cluster of(double f2, double f3, double plain3, double size, double c) {
    Cluster u{};
    u.f[0] = plain3 > 2150 ? f3 + (std::max(2620 * size, f2 + 150) - f3) * 0.7 * c : f3;
    u.f[1] = std::max(u.f[0] + 160, (3450 - 800 * c) * size), u.f[2] = std::max(u.f[1] + 200, (4500 - 1400 * c) * size);
    u.w[0] = (115 - 25 * c) * size, u.w[1] = (170 - 70 * c) * size, u.w[2] = (240 - 80 * c) * size;
    return u;
  }
};

// The sound itself, a moment at a time. No memory is taken after it is made.
class Throat {
 public:
  // `sr`: the inner rate. `breathy`: at the start.
  explicit Throat(const Voice& voice = {}, double sr = 88200, double breathy = 0.1) : sr_(sr) { start(voice, breathy); }
  void rate(double sr) { sr_ = sr; }  // start() after it
  void start(const Voice& voice, double breathy, uint32_t seed = 48723) {
    v = voice, robot = v.robot, age = v.age, this->breathy = breathy;
    for (Resonator& r : chain) r = {};
    pole = {}, zero = {}, peak1 = {}, peak2 = {};
    rng.seed(seed), uneven.seed(seed == 48723 ? 20103 : seed * 31 + 7);
    beat = 1, weak = 1, tremble = 0, trembleTo = 0, shake = 0, second = false, still = 0;
    phase = 0, vib = 0, ring = 0, tilt = 0, soft = 0, wander = 0, wanderTo = 0, shimmer = 1;
    fold = {}, thin = 0, sheen = 0, uneasy = 0, foldShut = 0, foldScale = 1;
    this->voice = 0, breath = 0, hiss = 0, g1 = 0, g2 = 0, flat = 0, effort = 0, blocks = 0;
    // A soft voice is darker; a robot's pulse is shorter and brighter.
    shape(breathy, 0);
  }
  // Writes `n` samples; 1 / 1000 s but for the last one.
  void run(const Frame& f, double* out, size_t n) {
    const double sr = sr_;
    const double size = f.size, rough = f.rough;
    const bool sings = f.folds > 0;
    if (!sings && (f.breathy != breathy || f.effort != effort)) shape(f.breathy, effort = f.effort);
    const double f1 = f.f1 * size, f2 = std::max(f.f2 * size, f1 + 80), f3 = std::max(f.f3 * size, f2 + 80);
    chain[0].set(f1, f.b1 * std::sqrt(size), sr), chain[1].set(f2, 80 * size, sr), chain[2].set(f3, 115 * size, sr);
    for (int k = 3; k < kChain; ++k) chain[k].set(std::max((3450 + 1050 * (k - 3)) * size, k == 3 ? f3 + 200 : 0.0), (170 + 70 * (k - 3)) * size, sr);
    if (sings && f.cluster > 0) {
      const Cluster u = Cluster::of(f2, f3, f.f3, size, f.cluster);
      chain[2].set(u.f[0], u.w[0], sr), chain[3].set(u.f[1], u.w[1], sr), chain[4].set(u.f[2], u.w[2], sr);
    }
    const double nz = f.zero;
    pole.set(270 * size, 100, sr), zero.set((270 + 420 * nz) * size, 100 + 60 * nz, sr);
    peak1.set(f.n1 * (0.6 + 0.4 * size), 2.2, sr), peak2.set(f.n2 * (0.6 + 0.4 * size), 2.0, sr);
    const double toVoice = f.voice, toBreath = f.breath, toHiss = f.hiss, to1 = f.g1, to2 = f.g2, toFlat = f.flat;
    const double dbr = (f.breathy - breathy) / static_cast<double>(n);
    const double step = 1.0 / static_cast<double>(n);
    const double dv = (toVoice - voice) * step, db = (toBreath - breath) * step, dh = (toHiss - hiss) * step, d1 = (to1 - g1) * step, d2 = (to2 - g2) * step, df = (toFlat - flat) * step;
    // No voice is a machine: its pitch wavers a little.
    vib += 5.5 * static_cast<double>(n) / sr, wander += (wanderTo - wander) * 0.06;
    if (blocks % 17 == 0) wanderTo = noise() * 0.12 * (1 - robot);
    // An old voice trembles about five times a second, never twice alike.
    if (age > 0) {
      shake += (4.6 + 0.8 * trembleTo) * static_cast<double>(n) / sr;
      if (blocks % 90 == 0) trembleTo = odd();
      tremble += (age * (0.75 + 0.25 * trembleTo) * std::sin(2 * kPi * shake) - tremble) * 0.1;
    }
    ++blocks;
    const double f0 = v.pitch * std::pow(2.0, (f.semis + wander + 0.45 * tremble + v.vibrato * std::sin(2 * kPi * vib)) / 12.0);
    const double even = std::min(f0 / sr, 0.45);
    double d = std::min(even * beat, 0.45);
    if (sings) {  // no closing is faster than the sound card's rate can carry, and the shape goes there within a few pulses
      fold = Folds::row(f.folds, false);
      if (const double least = std::min(1.6 * even, 0.12); fold.ta < least) fold.eps *= fold.ta / least, fold.ta = least;
      foldShut = std::exp(-fold.eps * (1 - fold.te));
      foldScale = 1 / std::max(fold.eps * fold.ta, 1e-6);
    }
    const double loudNoise = std::sqrt(sr / 88200.0), kn = 1 - std::exp(-2 * kPi * 5000 / sr), kStill = 1 - std::exp(-2 * kPi * 12 / sr), kThin = 1 - std::exp(-2 * kPi * 900 / sr), kSheen = 1 - std::exp(-2 * kPi * 4500 / sr), lift = Cluster::lift(f.cluster);
    for (size_t s = 0; s < n; ++s) {
      voice += dv, breath += db, hiss += dh, g1 += d1, g2 += d2, flat += df, breathy += dbr;
      phase += d;
      if (phase >= 1) {
        phase -= 1, shimmer = 1 + noise() * 0.03 * (1 - robot);
        if (rough > 0) {
          second = !second;
          beat = 1 + 0.035 * rough * odd(), weak = (second ? 1 - 0.45 * rough * (0.75 + 0.25 * odd()) : 1.0) * (1 + 0.15 * rough * odd());
        } else {
          beat = weak = 1;
        }
        if (sings && f.loose > 0) {  // (each pulse a little like the one before it)
          uneasy += (odd() - uneasy) * 0.35;
          beat *= 1 + 0.012 * f.loose * uneasy;
        }
        d = std::min(even * beat, 0.45);
        shimmer *= weak * (1 + 0.14 * tremble);
      }
      const double white = noise() * loudNoise;
      soft += (white - soft) * kn;
      const double air = soft * (phase < openPart ? 1.0 : 0.45);  // breath comes through while the throat is open
      double source;
      if (sings) {
        const double y = phase < fold.te ? fold.e0 * std::exp(fold.alpha * phase) * std::sin(kPi * phase / fold.tp)
                                         : -(std::exp(-fold.eps * (phase - fold.te)) - foldShut) * foldScale;
        // The breath belongs to the pulse: most of it goes through while the folds are apart, the rest leaks.
        const double open = phase < fold.te ? std::sin(kPi * phase / fold.te) : 0.0, leak = 0.12 + 0.88 * open * open;
        thin += (white - thin) * kThin;
        const double wind = (soft - thin) * leak;
        source = voice * ((1 - 0.8 * breathy) * y * shimmer * 0.5 + breathy * 0.4 * wind) + 0.16 * breath * (breathy > 0.9 ? soft : air);
      } else {
        tilt += (pulse(phase, d, openPart) * shimmer - tilt) * kt;
        source = voice * ((1 - breathy) * tilt + breathy * 0.55 * soft) + 0.16 * breath * (breathy > 0.9 ? soft : air);
      }
      double y = zero.run(source);
      y = pole.run(y);
      for (Resonator& r : chain) y = r.run(y);
      if (sings) sheen += (y - sheen) * kSheen, y += lift * (y - sheen);  // (resonances drawn together leave less above them: given back)
      const double gate = voice > 0.02 && breathy < 0.9 ? (phase < openPart ? 1.0 : 0.5) : 1.0;
      const double h = hiss * white * gate;
      y += 1.2 * (g1 * peak1.run(h) + g2 * peak2.run(h) + 0.30 * flat * h);
      if (robot > 0) {
        ring += (v.ringRatio > 0 ? v.ringRatio * d : v.ring / sr);  // (with a ratio it keeps step with the pitch, wherever that goes)
        if (ring >= 1) ring -= std::floor(ring);
        y *= (1 - 0.6 * robot) + 0.6 * robot * std::sin(2 * kPi * ring) * 1.4;
        // A ring in step with the pitch turns one partial into a standing offset: that is taken off.
        if (v.ringRatio > 0) still += (y - still) * kStill, y -= still;
      }
      out[s] = y;
    }
  }

 private:
  void shape(double b, double e) {
    openPart = std::clamp(0.58 + 0.25 * b - 0.22 * robot - 0.13 * e, 0.3, 0.85);
    bright = gl::clampSafe((9000 - 6000 * b + 9000 * robot) * std::exp2(1.3 * e), 900.0, sr_ * 0.4);
    kt = 1 - std::exp(-2 * kPi * bright / sr_);
  }
  double noise() { return static_cast<double>(rng()) * (2.0 / 4294967295.0) - 1.0; }
  // The throat's own unevenness: a sequence of its own, so a clear voice is not touched by it.
  double odd() { return static_cast<double>(uneven()) * (2.0 / 4294967295.0) - 1.0; }

  static constexpr int kChain = 9;
  Voice v;
  double sr_, robot = 0, age = 0, breathy = 0;
  Resonator chain[kChain], pole;
  AntiResonator zero;
  Band peak1, peak2;
  std::mt19937 rng, uneven;
  double beat = 1, weak = 1, tremble = 0, trembleTo = 0, shake = 0, still = 0;
  bool second = false;
  double phase = 0, vib = 0, ring = 0, tilt = 0, soft = 0, wander = 0, wanderTo = 0, shimmer = 1;
  double voice = 0, breath = 0, hiss = 0, g1 = 0, g2 = 0, flat = 0, effort = 0;
  double openPart = 0.58, bright = 9000, kt = 0.5;
  uint64_t blocks = 0;
  Folds::Row fold{};  // singing only
  double thin = 0, sheen = 0, uneasy = 0, foldShut = 0, foldScale = 1;
};

}  // namespace gl::speech::synth::inside
