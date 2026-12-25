// Gridline - K-603: see SingVoice.h.
#include "SingVoice.h"
#include "ClampSafe.h"

namespace gl::singing {

using namespace speech::synth::inside;

namespace {

// A consonant's length when there is time for it: longer than in speech, as a held vowel beside it asks for.
double natural(const Phone& p) {
  switch (p.kind) {
    case Kind::Hiss: return p.voiced ? 0.090 : 0.147;
    case Kind::Stop: return p.voiced ? 0.090 : 0.119;
    case Kind::Affricate: return 0.133;
    case Kind::Nasal: return 0.137;
    case Kind::Breath: return 0.105;
    default: return 0.090;
  }
}
double total(const std::array<const Phone*, SungNote::kMax>& a, int n) {
  double s = 0;
  for (int i = 0; i < n; ++i) s += natural(*a[static_cast<size_t>(i)]);
  return n > 1 ? s * 0.85 : s;
}
// After P T K the breath goes on before the voice comes in. That belongs before the beat: on it stands the voice.
constexpr double kPuff = 1.5;  // against speech
const Phone* hissS() {
  static const Phone* p = &phones().at("S");
  return p;
}
double puff(const SungNote& s) {
  if (s.holds || !s.onsets) return 0;
  const Phone& p = *s.onset[static_cast<size_t>(s.onsets) - 1];
  if (p.kind != Kind::Stop || p.voiced || (s.onsets > 1 && s.onset[static_cast<size_t>(s.onsets) - 2] == hissS())) return 0;
  return 0.038 * kPuff * (p.lean > 0.8 ? 1.25 : 1.0);
}
// The consonants of a singer: more air in P T K H than in speech, and V and TH (as in "the") with a noise of their own.
constexpr speech::synth::inside::Say kSay = [] {
  speech::synth::inside::Say s;
  s.late = kPuff, s.breath = 2, s.faintHiss = 4;
  return s;
}();
// A held vowel is heard for what it is when "ee" and "ih" are further from the middle than in speech.
Target clear(const Target& v) {
  return {v.f1 < 500 ? v.f1 * std::pow(v.f1 / 500, 0.25) : v.f1, v.f2 > 1450 ? v.f2 * std::pow(v.f2 / 1450, 0.25) : v.f2, v.f3};
}
double smooth(double x) {
  x = std::clamp(x, 0.0, 1.0);
  return x * x * (3 - 2 * x);
}
constexpr double kJoin = 0.12;     // a shorter gap than this between two notes is no rest
constexpr double kLevel = 0.2;    // of a full note
constexpr double kLean = 0.01;    // a vowel starts this much before the beat, so that it is there on it
constexpr double kEarly = 0.2;     // how long before a vowel ends its end is drawn
constexpr double kInhale = 0.34;   // a breath and the stillness after it, before the first consonant
constexpr double kStill = 0.10;    // that stillness: air going in is a noise too, and would be taken for a consonant
constexpr double kLead = 0.58;     // no phrase begins earlier than this before its note, whatever it starts with
constexpr double kShortInhale = 0.24;
constexpr double kOpening = 0.17;  // the resonances of a mouth that opens for high notes: up by this for an octave above A3
constexpr double kLast = 1.4;     // the consonants a phrase ends with are longer by this
constexpr double kNoise = 0.7;     // of S, T and the breath, against a vowel; whatever the vowel and its height
// The pulse's partials, as power.
double partial(int k) { return 1.0 / (k * k); }

}  // namespace

SungNote prepared(const Sung& s) {
  SungNote n;
  const auto fill = [](const std::vector<speech::front::Sound>& from, std::array<const Phone*, SungNote::kMax>& to, uint8_t& count) {
    for (const auto& x : from)
      if (const auto it = phones().find(x.name); it != phones().end() && count < SungNote::kMax) to[count++] = &it->second;
  };
  fill(s.onset, n.onset, n.onsets), fill(s.body, n.body, n.bodies), fill(s.coda, n.coda, n.codas);
  n.holds = s.holds;
  if (!n.holds && !n.bodies && !n.onsets) return plainNote();
  return n;
}
SungNote plainNote() {
  SungNote n;
  n.body[0] = &phones().at("AA"), n.bodies = 1;
  return n;
}
double Singer::onsetSeconds(const SungNote& s) { return total(s.onset, s.onsets) + puff(s); }
double Singer::quickOnset(const SungNote& s) { return s.holds ? 0 : std::min(onsetSeconds(s) * 0.55, 0.13) + 0.004; }

Singer::Singer(uint32_t seed) : seed_(seed) {
  s_ = hissS();
  Folds::rows();  // (worked out here, not while it sounds)
  prepare(44100);
}

void Singer::prepare(double sampleRate) {
  sr_ = std::clamp(sampleRate, 8000.0, 384000.0);
  k_ = std::max(1, static_cast<int>(std::ceil(88200.0 / sr_)));
  step_ = std::max(1, static_cast<int>(sr_ / 1000));
  while (step_ * k_ > static_cast<int>(buf_.size())) --step_;
  throat_.rate(sr_ * k_);
  reset();
}

void Singer::reset() {
  count_ = 0, on_ = false, open_ = closed_ = false, have_ = taken_ = 0, lastEnd_ = INT64_MIN / 2;
  lastVowel_ = nullptr, fade_ = 1;
}

void Singer::drop(int n) {
  for (int i = n; i < count_; ++i) notes_[static_cast<size_t>(i - n)] = notes_[static_cast<size_t>(i)], bends_[static_cast<size_t>(i - n)] = bends_[static_cast<size_t>(i)];
  count_ -= n, word_ -= n;
}

// Where the sound of a note that starts a phrase begins.
int64_t Singer::phraseStart(const Coming& n, int64_t now) const {
  if (n.id) return now;
  const double on = n.sung.holds ? 0 : onsetSeconds(n.sung);
  const bool rested = static_cast<double>(n.at - lastEnd_) / sr_ > on + kInhale + 0.1;
  const double lead = rested && m_.breaths > 0 && m_.robot < 0.5 ? std::max(on + 0.012, std::min(on + kInhale, kLead)) : on + 0.012;
  return n.at - static_cast<int64_t>(lead * sr_);
}

bool Singer::add(const Coming& n, int64_t now) {
  if (leaving() || count_ == static_cast<int>(notes_.size())) return false;
  // The one before ends where this one starts.
  if (count_) {
    Coming& b = notes_[static_cast<size_t>(count_ - 1)];
    if (b.end < 0 || b.end > n.at) b.end = n.at;
  }
  notes_[static_cast<size_t>(count_)] = n;
  bends_[static_cast<size_t>(count_)] = {};
  Coming& c = notes_[static_cast<size_t>(count_)];
  if (c.end >= 0) c.end = std::max(c.end, c.at + static_cast<int64_t>(0.03 * sr_));
  c.told = c.end;
  if (c.id && !c.sung.holds) {  // it starts now, unannounced: the consonants first, quickly, and the vowel after them
    c.at = now + static_cast<int64_t>(quickOnset(c.sung) * sr_);
    if (c.end >= 0) c.end = c.told = std::max(c.end, c.at + static_cast<int64_t>(0.05 * sr_));
    if (count_) notes_[static_cast<size_t>(count_ - 1)].end = notes_[static_cast<size_t>(count_ - 1)].told = now;
  }
  ++count_;
  return true;
}

Singer::Coming* Singer::find(uint32_t id) {
  for (int i = 0; i < count_; ++i)
    if (id && notes_[static_cast<size_t>(i)].id == id) return &notes_[static_cast<size_t>(i)];
  return nullptr;
}
Singer::Coming* Singer::unstarted(int64_t at, double pitch) {
  for (int i = 0; i < count_; ++i) {
    Coming& n = notes_[static_cast<size_t>(i)];
    if (!n.id && std::llabs(n.at - at) <= 2 && std::fabs(n.pitch - pitch) < 1.5) return &n;
  }
  return nullptr;
}
const Singer::Coming* Singer::waiting(int64_t at, double pitch) const {
  for (int i = 0; i < count_; ++i)
    if (const Coming& n = notes_[static_cast<size_t>(i)]; std::llabs(n.at - at) <= 2 && std::fabs(n.pitch - pitch) < 1e-4) return &n;
  return nullptr;
}
// The notes' ends, after one of them has changed or gone.
void Singer::fit() {
  for (int i = 0; i < count_; ++i) {
    Coming& n = notes_[static_cast<size_t>(i)];
    if (n.id == UINT32_MAX) continue;
    n.end = n.told;
    if (i + 1 < count_ && (n.end < 0 || n.end > notes_[static_cast<size_t>(i) + 1].at)) n.end = notes_[static_cast<size_t>(i) + 1].at;
  }
}
bool Singer::again(const Coming& c) {
  for (int i = 0; i < count_; ++i) {
    Coming& n = notes_[static_cast<size_t>(i)];
    if (n.id || std::llabs(n.at - c.at) > 2 || std::fabs(n.pitch - c.pitch) >= 1e-4) continue;
    n.seen = c.seen;
    if (!on_ || i > word_) {
      const int64_t to = std::max(c.end, n.at + static_cast<int64_t>(0.03 * sr_));
      n.sung = c.sung, n.loud = c.loud, n.strength = c.strength;
      if (to != n.told) n.told = to, fit();
    }
    return true;
  }
  return false;
}
void Singer::forget(uint32_t seen, int64_t now) {
  for (int i = 0; i < count_; ++i) {
    const Coming& n = notes_[static_cast<size_t>(i)];
    if (n.id || n.at < now || static_cast<int32_t>(n.seen - seen) >= 0) continue;
    if (on_ && !closed_ && i <= word_) {  // it is on its way: out at once; what else is coming is announced again
      if (fade_ >= 1) fade_ = 1 - 1e-9;
      return;
    }
    for (int j = i + 1; j < count_; ++j) notes_[static_cast<size_t>(j) - 1] = notes_[static_cast<size_t>(j)], bends_[static_cast<size_t>(j) - 1] = bends_[static_cast<size_t>(j)];
    --count_, --i;
    fit();
  }
}
void Singer::cancelLate(int64_t now) {
  for (int i = 0; i < count_; ++i) {
    Coming& n = notes_[static_cast<size_t>(i)];
    if (n.id || n.at + 2 >= now) continue;
    if (i == 0 && !on_) {
      drop(1), --i;
      continue;
    }
    n.end = std::min(n.end < 0 ? now : n.end, now);
    n.id = UINT32_MAX;
    count_ = i + 1;  // (what was to follow it will not come either)
  }
}
void Singer::end(uint32_t id, int64_t now) {
  if (Coming* n = find(id)) {
    if (n->end >= 0 && std::llabs(n->end - now) <= 4) return;  // as it was said
    if (n->end < 0 || now < n->end) n->end = n->told = std::max(now, n->at + static_cast<int64_t>(0.05 * sr_));
  }
}
void Singer::stop(int64_t now) {
  for (int i = 0; i < count_; ++i) {
    Coming& n = notes_[static_cast<size_t>(i)];
    if (n.id && n.id != UINT32_MAX) {
      if (n.end < 0 || now < n.end) n.end = std::max(now, n.at);
      continue;
    }
    if (n.id) continue;
    if (on_ && !closed_ && i <= word_) {  // its consonants are heard already: it ends with them
      n.id = UINT32_MAX, n.end = std::max(now, n.at);
      count_ = i + 1;
    } else {
      count_ = i;
    }
    return;
  }
}
void Singer::glide(uint32_t id, double pitch, double seconds, int64_t now) {
  for (int i = 0; i < count_; ++i)
    if (notes_[static_cast<size_t>(i)].id == id) {
      const double t = timeOf(now);
      const double from = notePitch(i, t);
      bends_[static_cast<size_t>(i)] = {from, t, std::max(seconds, 1e-6), true};
      notes_[static_cast<size_t>(i)].pitch = pitch;
    }
}

// ---- the plan ------------------------------------------------------------------------------------------------------

void Singer::begin(int64_t at) {
  const double was = start_ ? static_cast<double>(start_) : 0;
  start_ = at, blocks_ = 0, on_ = true, open_ = closed_ = false, hasBefore_ = false, word_ = 0;
  for (Bend& b : bends_) b.t0 += (was - static_cast<double>(at)) / sr_;
  for (Line* l : {&lines_.f1, &lines_.f2, &lines_.f3, &lines_.b1, &lines_.voice, &lines_.breath, &lines_.hiss, &lines_.n1, &lines_.g1, &lines_.n2, &lines_.g2, &lines_.flat, &lines_.zero, &lines_.pitch, &inhale_, &vow1_, &vow2_, &vow3_})
    l->clear();
  draw_.say = kSay;
  draw_.now = {500, 1500, 2500}, draw_.lateVoice = 0, draw_.q = 1;
  const Coming& n = notes_[0];
  base_ = n.pitch;
  const uint32_t s = seed_ * 7919u + static_cast<uint32_t>(std::lround(n.pitch * 100)) * 31u + 17u;
  rng_.seed(s % 2147483000u + 1);
  speech::Voice v;
  v.pitch = 261.625565f, v.vibrato = 0, v.robot = static_cast<float>(std::clamp(m_.robot, 0.0, 1.0)), v.ringRatio = 1, v.style = speech::Style::Sing;
  if (v.robot <= 0) v.ringRatio = 0;
  breathyNow_ = m_.breathy, sizeNow_ = m_.size;
  throat_.start(v, breathyNow_, s);
  effort_ = n.strength + m_.strength, vibPhase_ = 0, vibRate_ = 1, drift_ = driftTo_ = swell_ = swellTo_ = 0;
  const double vowel = timeOf(n.at) - (n.id ? 0 : kLean) - puff(n.sung), on = n.sung.holds ? 0 : total(n.sung.onset, n.sung.onsets);
  double t = 0.004;
  const double room = vowel - t;
  if (room > on + kShortInhale) {  // a breath first
    const double a = room - on - kStill;
    inhale_.put(0, 0), inhale_.put(a * 0.55, m_.breaths), inhale_.put(a, 0);
    t = vowel - on;
  } else if (room > on) {
    t = vowel - on;
  }
  before_ = {}, hasBefore_ = false;
  lines_.voice.put(t, 0);
  SungNote& g = notes_[0].sung;
  if (g.holds) {  // nothing to go on from: the last vowel again
    const Phone* p = lastVowel_;
    g = ah_;
    if (p) g.body[0] = p;
  }
  const double f = on > 0 ? std::max(0.0, vowel - t) / total(g.onset, g.onsets) * (g.onsets > 1 ? 0.85 : 1.0) : 0;
  for (int i = 0; i < g.onsets; ++i) {
    const Phone* p = g.onset[static_cast<size_t>(i)];
    const double len = natural(*p) * f;
    putWhole(p, t, t + len, i + 1 < g.onsets ? g.onset[static_cast<size_t>(i) + 1] : g.bodies ? g.body[0] : nullptr);
    t += len;
  }
  openNote(0, vowel);
}

void Singer::putWhole(const Phone* p, double t0, double t1, const Phone* next) {
  Segment s, n;
  s.p = p, s.t0 = t0, s.t1 = t1, s.stress = 1, s.first = true;
  s.afterS = hasBefore_ && before_.p && p && p->kind == Kind::Stop && !p->voiced && before_.p == s_;
  n.p = next, n.t0 = t1, n.t1 = t1 + 0.1, n.stress = 1;
  draw_.put(hasBefore_ ? &before_ : nullptr, s, &n);
  vowelLine(p, t0, t1, Part::Whole);
  before_ = s, hasBefore_ = true;
}

// The note's own sounds from its vowel on: all but the last one whole, the last one held.
void Singer::openNote(int i, double vowelAt) {
  Coming& n = notes_[static_cast<size_t>(i)];
  word_ = i, sung_ = n.sung;
  if (!sung_.bodies) {  // consonants alone: nothing to hold
    open_ = false;
    held_ = {}, held_.t0 = vowelAt;
  }
  int vowels = 0;
  for (int b = 0; b < sung_.bodies; ++b) vowels += sung_.body[static_cast<size_t>(b)]->kind == Kind::Vowel;
  double room = n.end >= 0 ? timeOf(n.end) - vowelAt : 0.5;
  double t = vowelAt;
  if (vowels > 1) {
    double cons = 0;
    for (int b = 0; b + 1 < sung_.bodies; ++b)
      if (const Phone* p = sung_.body[static_cast<size_t>(b)]; p->kind != Kind::Vowel) cons += natural(*p);
    const double f = std::min(1.0, room * 0.45 / std::max(cons, 1e-3));
    const double each = std::clamp((room - cons * f) / vowels, 0.05, 0.3);
    for (int b = 0; b + 1 < sung_.bodies; ++b) {
      const Phone* p = sung_.body[static_cast<size_t>(b)];
      const double len = p->kind == Kind::Vowel ? each : natural(*p) * f;
      putWhole(p, t, t + len, sung_.body[static_cast<size_t>(b) + 1]);
      t += len;
    }
    room -= t - vowelAt;
  }
  if (sung_.bodies) {
    held_ = {};
    held_.p = sung_.body[static_cast<size_t>(sung_.bodies) - 1], held_.t0 = t, held_.t1 = t + std::clamp(room * 0.6, 0.05, 0.4), held_.stress = 1, held_.first = true;
    draw_.put(hasBefore_ ? &before_ : nullptr, held_, nullptr, Part::Start);
    vowelLine(held_.p, held_.t0, held_.t1, Part::Start);
    if (held_.p->kind == Kind::Vowel) lastVowel_ = held_.p;
    open_ = true;
  }
}

void Singer::closeVowel(double, double ve, const Phone* next) {
  Segment n;
  held_.t1 = std::max(ve, held_.t0 + 0.02);
  n.p = next, n.t0 = held_.t1, n.t1 = n.t0 + 0.1, n.stress = 1;
  draw_.put(hasBefore_ ? &before_ : nullptr, held_, &n, Part::End);
  vowelLine(held_.p, held_.t0, held_.t1, Part::End);
  before_ = held_, hasBefore_ = true, open_ = false;
}

// Called for every block: draws what has to be known by now.
void Singer::plan(double t) {
  for (int guard = 0; guard < 12 && !closed_; ++guard) {
    if (word_ < 0 || word_ >= count_) return;
    // The notes that hold this vowel, and what comes after them.
    int last = word_;
    const auto joined = [&](int i) {
      const Coming &a = notes_[static_cast<size_t>(i)], &b = notes_[static_cast<size_t>(i) + 1];
      return a.end < 0 || static_cast<double>(b.at - a.end) < (kJoin + (b.sung.holds ? 0 : onsetSeconds(b.sung) * 0.5)) * sr_;
    };
    while (last + 1 < count_ && joined(last) && notes_[static_cast<size_t>(last) + 1].sung.holds) ++last;
    const Coming& cur = notes_[static_cast<size_t>(last)];
    const bool more = last + 1 < count_ && joined(last);
    double coda = total(sung_.coda, sung_.codas);
    const double from = held_.t0;
    if (more) {
      const Coming& next = notes_[static_cast<size_t>(last) + 1];
      const double beat = timeOf(next.at) - kLean - puff(next.sung), on = total(next.sung.onset, next.sung.onsets);
      const double f = std::min(1.0, std::max(0.0, beat - from) * 0.6 / std::max(coda + on, 1e-3));
      const double ve = beat - (coda + on) * f;
      if (t < ve - kEarly) return;
      const SungNote ns = next.sung;
      const Phone* first = sung_.codas ? sung_.coda[0] : ns.onsets ? ns.onset[0] : ns.bodies ? ns.body[0] : nullptr;
      if (open_) closeVowel(t, std::max(ve, t + 0.01), first);
      double at = std::max(before_.p ? before_.t1 : 0.0, open_ ? 0.0 : held_.t0);
      const double g = coda + on > 0 ? std::max(0.0, beat - at) / (coda + on) : 0;
      const double gc = g * (sung_.codas > 1 ? 0.85 : 1.0), go = g * (ns.onsets > 1 ? 0.85 : 1.0);
      for (int i = 0; i < sung_.codas; ++i) {
        const Phone* p = sung_.coda[static_cast<size_t>(i)];
        const double e = at + natural(*p) * gc;
        putWhole(p, at, e, i + 1 < sung_.codas ? sung_.coda[static_cast<size_t>(i) + 1] : ns.onsets ? ns.onset[0] : ns.bodies ? ns.body[0] : nullptr);
        at = e;
      }
      for (int i = 0; i < ns.onsets; ++i) {
        const Phone* p = ns.onset[static_cast<size_t>(i)];
        const double e = at + natural(*p) * go;
        putWhole(p, at, e, i + 1 < ns.onsets ? ns.onset[static_cast<size_t>(i) + 1] : ns.bodies ? ns.body[0] : nullptr);
        at = e;
      }
      openNote(last + 1, std::max(beat, at));
      continue;
    }
    if (cur.end < 0) return;  // still held
    const double e = timeOf(cur.end);
    const bool known = cur.end - cur.at > 0;
    coda *= kLast;
    const double f = known ? std::min(1.0, std::max(0.0, e - from) * 0.5 / std::max(coda, 1e-3)) : 1.0;
    double ve = e - coda * std::max(f, 0.45);
    if (t < ve - kEarly) return;
    ve = std::max(ve, t + (sung_.codas ? 0.03 : 0.06));
    if (open_) closeVowel(t, ve, sung_.codas ? sung_.coda[0] : nullptr);
    double at = before_.p ? before_.t1 : held_.t0;
    for (int i = 0; i < sung_.codas; ++i) {
      const Phone* p = sung_.coda[static_cast<size_t>(i)];
      const double x = at + std::max(0.035, natural(*p) * kLast * std::max(f, 0.45) * (sung_.codas > 1 ? 0.85 : 1.0));
      putWhole(p, at, x, i + 1 < sung_.codas ? sung_.coda[static_cast<size_t>(i) + 1] : nullptr);
      at = x;
    }
    putWhole(nullptr, at, at + 0.03, nullptr);
    closed_ = true, doneAt_ = at + 0.09;
    lastEnd_ = start_ + static_cast<int64_t>(at * sr_);
  }
}

void Singer::vowelLine(const Phone* p, double t0, double t1, Part part) {
  if (!p || p->kind != Kind::Vowel) return;
  const auto put = [&](double t, const Target& plain) { const Target x = clear(plain); vow1_.put(t, x.f1), vow2_.put(t, x.f2), vow3_.put(t, x.f3); };
  const double len = t1 - t0;
  if (part != Part::End) put(t0, p->a);
  if (part == Part::Start) return;
  if (p->b.f1 > 0) put(std::max(t0 + len * 0.38, t1 - 0.19), p->a), put(std::max(t0 + len * 0.72, t1 - 0.05), p->b), put(t1, p->b);
  else put(t1, p->a);
}

// What makes this vowel as loud at this height as any other: a mouth whose resonance meets the tone or one of its partials
// carries much further than one whose does not. Taken back for the most part; a rest of it is what singing sounds like.
double Singer::evenness(double t, double hz, double size, double folds, double cluster, double wide) {
  const double f1 = std::max(vow1_.read(t) * size, hz * 1.02), f2 = std::max(vow2_.read(t) * size, f1 + 150 * size), f3 = std::max(vow3_.read(t) * size, f2 + 80);
  double f[5] = {f1, f2, f3, std::max(3450 * size, f3 + 200), 4500 * size};
  double w[5] = {wide * std::sqrt(size), 80 * size, 115 * size, 170 * size, 240 * size};
  const int resonances = cluster > 0 ? 5 : 4;
  if (cluster > 0) {
    const Cluster u = Cluster::of(f2, f3, vow3_.read(t), size, cluster);
    for (int i = 0; i < 3; ++i) f[i + 2] = u.f[i], w[i + 2] = u.w[i];
  }
  const Folds::Row source = Folds::row(folds, true);
  double sum = 0;
  for (int k = 1; k <= Folds::kPartials; ++k) {
    const double x = hz * k;
    double h = folds > 0 ? source.power[k - 1] * 2.6 : partial(k);
    for (int i = 0; i < resonances; ++i) {
      const double a = f[i] * f[i] - x * x, b = x * w[i];
      h *= f[i] * f[i] * f[i] * f[i] / (a * a + b * b);
    }
    if (cluster > 0) {  // (Throat's shelf)
      const double q = x * x / (x * x + 4500.0 * 4500.0), up = Cluster::lift(cluster);
      h *= 1 + (2 * up + up * up) * q;
    }
    sum += h;
  }
  return std::clamp(std::pow(sum / 4.0, -0.5 * (folds > 0 ? 0.93 : 0.85)), 1e-4, 6.0);
}

// How long the way to note `i` takes. A wide jump takes longer than a step, a quick note leaves less for it.
double Singer::glideTime(int i) const {
  const double g = std::max(m_.slide, 0.002);
  if (!m_.folds) return g;
  const Coming &a = notes_[static_cast<size_t>(i) - 1], &b = notes_[static_cast<size_t>(i)];
  double x = g * std::clamp(0.8 + 0.05 * std::fabs(b.pitch - a.pitch), 0.8, 1.6);
  for (const Coming* n : {&a, &b})
    if (n->end >= 0) x = std::min(x, 0.45 * static_cast<double>(n->end - n->at) / sr_);
  return std::max(x, 0.002);
}

// A phrase leans into its high and long notes and lets go at its end: -1 .. 1, for the strength and a little for the level.
double Singer::swellAt(int cur, double t) const {
  double low = 1e9, high = -1e9;
  for (int i = 0; i < count_; ++i) low = std::min(low, notes_[static_cast<size_t>(i)].pitch), high = std::max(high, notes_[static_cast<size_t>(i)].pitch);
  const Coming& n = notes_[static_cast<size_t>(cur)];
  double x = high > low + 0.5 ? ((n.pitch - low) / (high - low) - 0.5) * std::min(1.0, (high - low) / 7) : 0;
  if (cur + 1 == count_ && n.end >= 0) {
    const double len = static_cast<double>(n.end - n.at) / sr_;
    x -= 1.1 * smooth(1 - (timeOf(n.end) - t) / std::clamp(len * 0.5, 0.12, 0.6));
  }
  return std::clamp(x, -1.2, 1.0);
}

double Singer::notePitch(int i, double t) const {
  const Bend& b = bends_[static_cast<size_t>(i)];
  const double p = notes_[static_cast<size_t>(i)].pitch;
  if (!b.on || t >= b.t0 + b.dur) return p;
  return b.from + (p - b.from) * std::max(0.0, (t - b.t0) / b.dur);
}

double Singer::pitchAt(double t) {
  const double alive = m_.robot >= 0.5 ? 0 : m_.natural;
  shake_ = 0;
  double p = count_ ? notePitch(0, t) : base_;
  int cur = 0;
  double over = 0;
  for (int i = 1; i < count_; ++i) {
    const double g = glideTime(i);
    const double at = timeOf(notes_[static_cast<size_t>(i)].at) - 0.4 * g;
    if (t < at) {
      // Before a jump the voice gives way a little to the other side.
      if (m_.folds && at - t < 0.09 && notes_[static_cast<size_t>(i)].at - notes_[static_cast<size_t>(i) - 1].at > static_cast<int64_t>(0.25 * sr_)) {
        const double step = notes_[static_cast<size_t>(i)].pitch - notes_[static_cast<size_t>(i) - 1].pitch;
        if (std::fabs(step) > 2.5) over = -std::clamp(step * 0.05, -0.25, 0.25) * alive * std::sin(kPi * (at - t) / 0.09);
      }
      break;
    }
    // (a rest between them: no way from one to the other)
    const Coming& b = notes_[static_cast<size_t>(i) - 1];
    const bool rest = b.end >= 0 && static_cast<double>(notes_[static_cast<size_t>(i)].at - b.end) >= kJoin * sr_ * 2;
    const double to = notePitch(i, t), a = rest ? 1 : smooth((t - at) / g), step = to - p;
    p += step * a;
    // A little past it and back.
    const double y = t - at - g * 0.8;
    over = y > 0 && y < 0.3 ? std::clamp(step * 0.12, -0.3, 0.3) * alive * std::sin(kPi * std::min(1.0, y / 0.16)) * std::exp(-y / 0.1) : 0;
    cur = i;
  }
  base_ = p;
  const Coming* n = count_ ? &notes_[static_cast<size_t>(cur)] : nullptr;
  if (!n) return p;
  const double since = t - timeOf(n->at);
  if (cur == 0 && alive > 0) {  // into the first note from below
    const bool scoop = m_.folds && m_.start == Manner::Scooped;
    const double deep = scoop ? 3.0 : m_.folds && m_.start == Manner::Hard ? 0.3 : 1.4 * alive;
    p -= deep * (1 - smooth((since + 0.05) / (scoop ? 0.26 : 0.17)));
  }
  // The vibrato comes late and grows; short notes have none.
  const double long1 = n->end >= 0 ? static_cast<double>(n->end - n->at) / sr_ : 9;
  const double grow = smooth((since - m_.vibratoAfter) / 0.45) * (long1 > m_.vibratoAfter + 0.25 ? 1 : 0);
  const double fade = n->end >= 0 ? smooth((timeOf(n->end) - t) / 0.12) : 1;
  const double vib = m_.robot >= 0.5 ? 0 : m_.vibrato * grow * (0.4 + 0.6 * fade);
  const double line = p + over + drift_ * alive;
  shake_ = vib * std::sin(2 * kPi * vibPhase_);
  return line + shake_;
}

void Singer::block() {
  const double t = static_cast<double>(blocks_ * step_) / sr_, dt = static_cast<double>(step_) / sr_;
  plan(t);
  // Notes that are over make room.
  while (count_ > 1 && word_ > 0 && t > timeOf(notes_[1].at) + std::max(0.35, m_.slide)) drop(1);
  Frame f = frameAt(lines_, t);
  const double alive = m_.robot >= 0.5 ? 0 : m_.natural;
  if (blocks_ % 110 == 0) driftTo_ = (static_cast<double>(rng_()) / 1073741823.5 - 1) * 0.16, swellTo_ = (static_cast<double>(rng_()) / 1073741823.5 - 1) * 0.07;
  drift_ += (driftTo_ - drift_) * 0.012, swell_ += (swellTo_ - swell_) * 0.012;
  vibPhase_ += m_.vibratoRate * (1 + (m_.folds ? 0.5 : 0.25) * drift_ * alive) * dt;
  const double pitch = std::clamp(pitchAt(t), 24.0, 96.0);  // (32 Hz to 2.1 kHz: a throat does no more)
  lastPitch_ = base_;
  f.semis = pitch - 60;
  // The note that sounds now.
  int cur = 0;
  while (cur + 1 < count_ && timeOf(notes_[static_cast<size_t>(cur) + 1].at) - 0.03 <= t) ++cur;
  const Coming* n = count_ ? &notes_[static_cast<size_t>(cur)] : nullptr;
  const double since = n ? t - timeOf(n->at) : 0;
  const double toEffort = std::clamp((n ? n->strength : 0) + m_.strength, -1.0, 1.0);
  const double lean = m_.folds && n && m_.robot < 0.5 ? m_.phrase * swellAt(cur, t) : 0;
  effort_ += (std::clamp(toEffort + 0.7 * lean, -1.0, 1.0) - effort_) * 0.03;
  // A long note swells a little and lets go.
  double level = n ? n->loud : 0;
  if (n && alive > 0) {
    const double len = n->end >= 0 ? static_cast<double>(n->end - n->at) / sr_ : 1.5;
    if (len > 0.4) level *= 1 + alive * 0.16 * (std::sin(kPi * std::clamp(since / len, 0.0, 1.0)) - 0.5);
    level *= 1 + alive * swell_;
  }
  level *= std::exp2(0.55 * lean);
  // High notes: the mouth opens so that the first resonance is not below the tone, and every voice is as loud high as low.
  const double hz = 261.625565 * std::exp2((pitch - 60) / 12);
  // (the way between two notes, without the vibrato: it goes up with it, never in a step)
  const double rise = m_.robot >= 0.5 ? 1 : 1 + kOpening * std::clamp((base_ - 57) / 12, 0.0, 1.5);
  sizeNow_ += (gl::clampSafe(m_.size * rise, 0.5, 2.0) - sizeNow_) * 0.05, breathyNow_ += (m_.breathy - breathyNow_) * 0.05;
  f.size = sizeNow_;
  if (const double open = std::clamp((f.voice - 0.5) * 4, 0.0, 1.0); open > 0) {
    const Target x = clear({f.f1, f.f2, f.f3});
    f.f1 += (x.f1 - f.f1) * open, f.f2 += (x.f2 - f.f2) * open;
  }
  if (hz * 1.02 > f.f1 * f.size) f.f1 = hz * 1.02 / f.size;
  if (f.f2 < f.f1 + 150) f.f2 = f.f1 + 150;
  f.breathy = std::clamp(breathyNow_ + 0.16 * std::max(0.0, -effort_), 0.0, 1.0);
  f.rough = std::clamp(m_.rough, 0.0, 1.0), f.effort = effort_;
  if (m_.folds) {
    // Strong: they close fast. Soft, breathy and high: later and softer. The first moment is the way the voice comes in.
    double x = effort_ >= 0 ? 0.85 - 0.45 * effort_ : 0.85 - 1.1 * effort_;
    x += 0.9 * std::max(0.0, breathyNow_ - 0.12) + 0.35 * smooth((pitch - 70) / 10) - 0.35 * shake_ * (m_.vibrato > 0 ? 1 : 0);
    double in = 0;
    if (cur == 0 && n && m_.robot < 0.5) in = 1 - smooth((since + 0.02) / (m_.start == Manner::Breathy ? 0.35 : 0.14));
    if (m_.start == Manner::Hard) x -= 0.5 * in;
    else x += (m_.start == Manner::Breathy ? 1.4 : 0.8) * in;
    if (m_.start == Manner::Breathy) f.breathy = std::min(1.0, f.breathy + 0.45 * in);
    f.folds = folds_ = std::clamp(x, Folds::kLow, Folds::kHigh);
    f.cluster = std::clamp(m_.ring * (1 + 0.35 * effort_), 0.0, 1.0) * (1 - 0.8 * smooth((vow2_.read(t) - 1500) / 500)), f.loose = alive;
  } else {
    folds_ = 0;
  }
  if (const double in = inhale_.read(t); in > 1e-6) {  // air going in: no voice, a wide soft noise
    f.hiss = 0.2 * in * in, f.n1 = 1300, f.g1 = 0.9, f.n2 = 3300, f.g2 = 0.5, f.flat = 0.12, f.f1 = 560, f.f2 = 1500, f.f3 = 2500;
  }
  // (the vibrato's own way through the resonances is left in: that is what it sounds like)
  const double even = evenness(t, m_.folds ? hz / std::exp2(shake_ / 12) : hz, f.size, folds_, f.cluster, f.b1);
  const double noise = std::clamp(kNoise / std::max(even, 1e-4), 0.05, 30.0);
  f.hiss *= noise, f.breath *= noise;
  level_ += (level - level_) * 0.08;
  if (blocks_ == 0) level_ = level;
  double* out = buf_.data();
  const size_t len = static_cast<size_t>(step_ * k_);
  throat_.run(f, out, len);
  const double g = level_ * kLevel * even;
  if (blocks_ == 0) gain_ = g;
  const double dg = (g - gain_) / static_cast<double>(len);
  for (size_t i = 0; i < len; ++i) gain_ += dg, out[i] *= gain_;
  ++blocks_;
  have_ = static_cast<int>(len), taken_ = 0;
  if (closed_ && t > doneAt_) {
    // The phrase is over: what comes next starts afresh.
    on_ = false;
    int rest = 0;
    while (rest < count_ && rest <= word_) ++rest;
    int hold = rest;
    while (hold < count_ && notes_[static_cast<size_t>(hold)].at < start_ + static_cast<int64_t>(doneAt_ * sr_) - static_cast<int64_t>(0.05 * sr_)) ++hold;
    drop(hold);
    open_ = closed_ = false;
  }
}

void Singer::render(double* out, int n, int64_t now) {
  int i = 0;
  while (i < n) {
    if (!on_ && taken_ >= have_) {
      have_ = taken_ = 0;
      if (!count_) return;
      const int64_t s = std::max(phraseStart(notes_[0], now + i), now + i);
      if (s >= now + n) return;
      i = static_cast<int>(s - now);
      begin(s);
    }
    if (taken_ >= have_) block();
    const int m = std::min(n - i, (have_ - taken_) / k_);
    if (leaving()) {
      const double down = 1 / (0.015 * sr_ * k_);
      for (int j = 0; j < m * k_; ++j) fade_ = std::max(0.0, fade_ - down), out[i * k_ + j] += buf_[static_cast<size_t>(taken_ + j)] * fade_;
      if (fade_ <= 0) {
        reset();
        return;
      }
    } else {
      for (int j = 0; j < m * k_; ++j) out[i * k_ + j] += buf_[static_cast<size_t>(taken_ + j)];
    }
    taken_ += m * k_, i += m;
  }
}

}  // namespace gl::singing
