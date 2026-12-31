// Gridline — "modulation" pack: the Note Script engine (see notescript_engine.h). Everything in process() works on
// fixed member arrays; the compiled program is read-only.
#include "notescript_engine.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include "modulation.h"
#include "modulation_dsp.h"
#include "notescript_host.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::modulation {

namespace {

float prmOf(const PluginState& s, int i, float def) { return static_cast<size_t>(i) < s.params.size() ? s.params[static_cast<size_t>(i)] : def; }
int knobParam(int k) { return k < 3 ? NsA + k : NsD + (k - 3); }
double frac(double x) { return x - std::floor(x); }
uint32_t hash32(uint32_t x) {
  x ^= x >> 16;
  x *= 0x7feb352dU;
  x ^= x >> 15;
  x *= 0x846ca68bU;
  x ^= x >> 16;
  return x;
}

}  // namespace

// ------------------------------------------------------------------ preview ring
void NoteScriptFx::preview(uint8_t kind, double beat, float pitch, float vel, float len) {
  const uint32_t h = ringHead_.load(std::memory_order_relaxed);
  PreviewEv& e = ring_[h % kRing];
  e.kind = kind, e.beat = static_cast<float>(beat), e.pitch = pitch, e.vel = vel, e.len = len;
  ringHead_.store(h + 1, std::memory_order_release);
}

int NoteScriptFx::readPreview(PreviewEv* dst, int max, uint32_t& cursor) const {
  const uint32_t h = ringHead_.load(std::memory_order_acquire);
  if (h - cursor > static_cast<uint32_t>(kRing)) cursor = h - kRing;
  int n = 0;
  while (cursor != h && n < max) dst[n++] = ring_[cursor++ % kRing];
  return n;
}

// ------------------------------------------------------------------ state
void NoteScriptFx::reset() {
  count_ = 0;
  std::memset(dropped_, 0, sizeof dropped_);
  dropN_ = 0;
  rng_ = 0xC0FFEEu;  // Note Script 2: the random state starts over with the processor (renders repeat)
  for (auto& s : sound_) s.used = false;
  nPend_ = 0;
  progAux_ = nullptr;
  started_ = false;
  wasPlaying_ = false;
  lastClockTick_ = -1;
  nextFree_ = -1;
  lastStep_ = -1;
}

void NoteScriptFx::initProgram() {
  std::memset(v_, 0, sizeof v_);
  std::memset(siteVal_, 0, sizeof siteVal_);
  for (int i = 0; i < ns::kSites; ++i)
    siteRng_[i] = static_cast<size_t>(i) < prog_->siteSeed.size() ? prog_->siteSeed[static_cast<size_t>(i)] : hash32(static_cast<uint32_t>(i) + 1u);
  for (size_t i = 0; i < prog_->varSlots.size(); ++i) {
    const int e = prog_->varInit[i];
    v_[prog_->varSlots[i]] = e >= 0 ? prog_->exprs[static_cast<size_t>(e)].eval(v_, &rng_, &NoteScriptFx::host, this) : 0.0;
  }
}

double NoteScriptFx::draw(int site) {
  uint32_t* r = prog_ && prog_->seeded && site >= 0 && site < ns::kSites ? &siteRng_[site] : &rng_;
  *r = *r * 1664525u + 1013904223u;
  return static_cast<double>(*r >> 8) / 16777215.0;
}

// ------------------------------------------------------------------ host functions
double NoteScriptFx::host(void* self, int fn, int site, const double* a, int argc) {
  auto* me = static_cast<NoteScriptFx*>(self);
  const ns::Program& p = *me->prog_;
  const ns::Scale sc{p.scaleRoot, p.scaleMask};
  auto ip = [&](int i) { return static_cast<int>(std::lround(i < argc ? a[i] : 0.0)); };
  const bool siteOk = site >= 0 && site < ns::kSites;
  double& sv = me->siteVal_[siteOk ? site : 0];
  switch (fn) {
    case ns::HSnap: return sc.nearest(ip(0));
    case ns::HSnapUp: return sc.up(ip(0));
    case ns::HSnapDown: return sc.down(ip(0));
    case ns::HInScale: return sc.in(ip(0)) ? 1.0 : 0.0;
    case ns::HDegree: return sc.degree(ip(0));
    case ns::HFromDegree: {
      const int oct = argc > 1 ? ip(1) : 4;
      return ns::clampPitch(sc.fromAbs((oct + 1) * sc.count() + ip(0)));
    }
    case ns::HPc: return ((ip(0) % 12) + 12) % 12;
    case ns::HOct: return std::floor(ip(0) / 12.0) - 1.0;
    case ns::HTranspose: return ns::clampPitch(sc.fromAbs(sc.absDegree(sc.nearest(ip(0))) + ip(1)));
    case ns::HNearest: {
      double best = argc > 1 ? a[1] : a[0];
      for (int i = 2; i < argc; ++i)
        if (std::fabs(a[i] - a[0]) < std::fabs(best - a[0])) best = a[i];
      return best;
    }
    case ns::HChord:
    case ns::HChordSize: {
      const auto& shapes = chordShapes();
      const ChordShape& s = shapes[static_cast<size_t>(gl::clampSafe(ip(0), 0, static_cast<int>(shapes.size()) - 1))];
      if (fn == ns::HChordSize) return s.count;
      const int i = ip(1), c = std::max(1, s.count);
      const int o = static_cast<int>(std::floor(static_cast<double>(i) / c));
      return s.notes[i - o * c] + 12 * o;
    }
    case ns::HDiatonic: {
      const int k = std::max(1, argc > 2 ? ip(2) : 3), i = std::max(0, ip(1));
      return ns::clampPitch(sc.fromAbs(sc.absDegree(sc.nearest(ip(0))) + 2 * (i % k)) + 12 * (i / k));
    }
    case ns::HEvery: {
      const double div = a[0];
      if (!(div > 0)) return 0;
      const double f = frac(me->curBeat_ / div + 1e-6);
      return f < 2e-3 ? 1.0 : 0.0;
    }
    case ns::HSwing: {
      const double e8 = me->curBeat_ * 2.0;
      const bool onGrid = frac(e8 + 1e-6) < 2e-3;
      return onGrid && (static_cast<int64_t>(std::floor(e8 + 1e-6)) & 1) ? a[0] / 6.0 : 0.0;
    }
    case ns::HPhase: return a[0] > 0 ? frac(me->curBeat_ / a[0]) : 0.0;
    case ns::HEuclid: return ns::euclidHit(ip(0), ip(1), ip(2)) ? 1.0 : 0.0;
    case ns::HRand:
      if (argc == 1) return static_cast<double>(hash32(static_cast<uint32_t>(static_cast<int64_t>(std::floor(a[0])))) & 0xFFFFFF) / 16777215.0;
      return me->draw(site);
    case ns::HRandInt: {
      const int lo = std::min(ip(0), ip(1)), hi = std::max(ip(0), ip(1));
      return std::min<double>(hi, lo + std::floor(me->draw(site) * (hi - lo + 1)));
    }
    case ns::HGauss: {
      const double u1 = std::max(1e-9, me->draw(site)), u2 = me->draw(site);
      return a[0] + a[1] * std::sqrt(-2.0 * std::log(u1)) * std::cos(6.283185307179586 * u2);
    }
    case ns::HChoose: return a[std::min(argc - 1, static_cast<int>(me->draw(site) * argc))];
    case ns::HChanceF: return me->draw(site) < a[0] ? 1.0 : 0.0;
    case ns::HWalk: {
      sv += (me->draw(site) * 2.0 - 1.0) * a[0];
      if (sv > 1) sv = 2 - sv;
      if (sv < -1) sv = -2 - sv;
      sv = std::clamp(sv, -1.0, 1.0);
      return sv;
    }
    case ns::HShuffle: {
      const int n = std::clamp(ip(1), 1, 64);
      int perm[64];
      for (int i = 0; i < n; ++i) perm[i] = i;
      uint32_t r = siteOk && static_cast<size_t>(site) < p.siteSeed.size() ? p.siteSeed[static_cast<size_t>(site)] ^ 0xA5A5u : 0xA5A5u;
      for (int i = n - 1; i > 0; --i) {
        r = r * 1664525u + 1013904223u;
        std::swap(perm[i], perm[(r >> 8) % static_cast<uint32_t>(i + 1)]);
      }
      return perm[((ip(0) % n) + n) % n];
    }
    case ns::HCount: {
      const double k = std::max(1.0, std::round(a[0]));
      const double c = sv;
      sv = std::fmod(c + 1.0, k);
      return c;
    }
    case ns::HToggle: sv = sv >= 0.5 ? 0.0 : 1.0; return sv;
    case ns::HHold:
      if (me->inNote_) sv = a[0];
      return sv;
    case ns::HHeld:
    case ns::HHeldNote:
    case ns::HLowest:
    case ns::HHighest: {
      float ps[ns::kSounding];
      int n = 0;
      for (const auto& s : me->sound_)
        if (s.used) ps[n++] = s.pitch;
      std::sort(ps, ps + n);
      if (fn == ns::HHeld) return n;
      if (n == 0) return 0;
      if (fn == ns::HLowest) return ps[0];
      if (fn == ns::HHighest) return ps[n - 1];
      return ps[((ip(0) % n) + n) % n];
    }
    default: return 0;
  }
}

// ------------------------------------------------------------------ notes out
void NoteScriptFx::queue(int64_t due, const NoteMsg& m) {
  if (nPend_ >= ns::kPending) {
    overflow.store(1, std::memory_order_relaxed);
    return;
  }
  int i = nPend_++;
  while (i > 0 && pend_[i - 1].due > due) {
    pend_[i] = pend_[i - 1];
    --i;
  }
  pend_[i].due = due;
  pend_[i].msg = m;
}

void NoteScriptFx::flushPending(const NoteFxContext& ctx, int64_t until, NoteBuffer& out) {
  int k = 0;
  while (k < nPend_ && pend_[k].due < until) {
    NoteMsg m = pend_[k].msg;
    m.offset = static_cast<int>(gl::clampSafe<int64_t>(ctx.from + (pend_[k].due - clock_), ctx.from, ctx.end() - 1));
    if (!out.push(m)) overflow.store(1, std::memory_order_relaxed);
    ++k;
  }
  if (k > 0) {
    for (int i = k; i < nPend_; ++i) pend_[i - k] = pend_[i];
    nPend_ -= k;
  }
}

void NoteScriptFx::emitNote(const NoteFxContext& ctx, int off, NoteMsg m, double delayBeats, double lengthBeats, Sounding* sd, NoteBuffer& out,
                            bool own) {
  const double spb = ctx.ppq * ctx.spt;
  const int64_t d = std::llround(std::clamp(delayBeats, 0.0, 16.0) * spb);
  const int64_t onAt = clock_ + (off - ctx.from) + d;
  m.kind = NoteMsg::On;
  m.offset = off;
  if (d == 0) {
    if (!out.push(m)) overflow.store(1, std::memory_order_relaxed);
  } else {
    queue(onAt, m);
  }
  if (!sd && !(lengthBeats > 0)) lengthBeats = 0.25;  // notes added on release or on the clock end on their own
  preview(1, curBeat_ + std::clamp(delayBeats, 0.0, 16.0), m.pitch, m.velocity, static_cast<float>(std::max(0.0, lengthBeats)));
  if (lengthBeats > 0) {
    NoteMsg o = m;
    o.kind = NoteMsg::Off;
    queue(onAt + std::max<int64_t>(1, std::llround(std::min(lengthBeats, 64.0) * spb)), o);
  } else if (sd) {
    if (sd->nOut < ns::kAddsPerEvent + 1) {
      sd->out[sd->nOut] = m.id;
      sd->target[sd->nOut] = m.target;
      ++sd->nOut;
    }
  }
  (void)own;
}

// ------------------------------------------------------------------ statements
void NoteScriptFx::runEvent(int entry, const NoteFxContext& ctx, int off, NoteMsg* note, Sounding* sd, NoteBuffer& out) {
  const ns::Program& p = *prog_;
  int pc = p.entry[entry];
  if (pc < 0) return;
  int ops = 0;
  auto ev = [&](int e) { return e >= 0 ? p.exprs[static_cast<size_t>(e)].eval(v_, &rng_, &NoteScriptFx::host, this) : 0.0; };
  const int n = static_cast<int>(p.code.size());
  while (pc >= 0 && pc < n) {
    if (++ops > ns::kOpsPerEvent || ++opsBlock_ > ns::kOpsPerBlock) {
      overflow.store(2, std::memory_order_relaxed);
      return;
    }
    const ns::Stmt& s = p.code[static_cast<size_t>(pc)];
    switch (s.op) {
      case ns::OpSet: {
        const double x = ev(s.expr);
        v_[s.slot] = x;
        if (s.slot == ns::SVel || s.slot == ns::SVelocity) v_[ns::SVel] = v_[ns::SVelocity] = x;
        break;
      }
      case ns::OpIfNot:
        if (ev(s.expr) == 0.0) {
          pc = s.jump;
          continue;
        }
        break;
      case ns::OpJump: pc = s.jump; continue;
      case ns::OpRepeat: {
        const double c = std::clamp(std::round(ev(s.expr)), 0.0, static_cast<double>(ns::kRepeatMax));
        v_[s.countSlot] = c;
        v_[s.slot] = 0;
        if (c <= 0) {
          pc = s.jump;
          continue;
        }
        break;
      }
      case ns::OpLoop:
        v_[s.slot] += 1;
        if (v_[s.slot] < v_[s.countSlot]) {
          pc = s.jump;
          continue;
        }
        break;
      case ns::OpAdd: {
        if (addsLeft_ <= 0) {
          overflow.store(1, std::memory_order_relaxed);
          break;
        }
        --addsLeft_;
        NoteMsg m;
        if (note) m = *note;
        m.id = ctx.newId();
        m.pitch = static_cast<float>(ns::clampPitch(s.args[0] >= 0 ? ev(s.args[0]) : v_[ns::SPitch]));
        m.velocity = static_cast<float>(std::clamp(s.args[1] >= 0 ? ev(s.args[1]) : v_[ns::SVel], 0.0, 1.0));
        const double delay = s.args[2] >= 0 ? ev(s.args[2]) : 0.0, len = s.args[3] >= 0 ? ev(s.args[3]) : 0.0;
        m.pan = static_cast<float>(std::clamp(s.args[4] >= 0 ? ev(s.args[4]) : v_[ns::SPan], -1.0, 1.0));
        const int tg = static_cast<int>(std::lround(s.args[5] >= 0 ? ev(s.args[5]) : 0.0));
        m.target = tg >= 1 && tg <= 8 && aux_ ? static_cast<int16_t>(aux_->targets[tg - 1]) : int16_t{-1};
        m.detune = 0;
        emitNote(ctx, off, m, delay, len, sd, out, false);
        break;
      }
      case ns::OpStop: return;
    }
    ++pc;
  }
}

// ------------------------------------------------------------------ legacy (today's three formulas)
void NoteScriptFx::runLegacy(const NoteScriptAux& sa, const PluginState& s, const NoteFxContext& ctx, NoteMsg m, NoteBuffer& out) {
  const ns::Program& p = sa.prog;
  const bool enabled = prmOf(s, NsEnable, 1) >= 0.5f;
  if (m.kind == NoteMsg::On && enabled) {
    double v[9] = {m.pitch, m.velocity, static_cast<double>(m.color), prmOf(s, NsA, 0.5f), prmOf(s, NsB, 0.5f), prmOf(s, NsC, 0.5f),
                   ctx.tickAt(m.offset) / std::max(1, ctx.ppq), static_cast<double>(clock_ + m.offset - ctx.from) / ctx.sampleRate,
                   static_cast<double>(count_)};
    ++count_;
    if (!p.play.empty() && p.play.eval(v, &rng_) < 0.5) {
      dropped_[dropN_++ % kDrop] = m.id;
      return;
    }
    if (!p.pitch.empty()) m.pitch = static_cast<float>(std::clamp(p.pitch.eval(v, &rng_), 0.0, 127.0)), m.detune = 0;
    if (!p.velocity.empty()) m.velocity = static_cast<float>(std::clamp(p.velocity.eval(v, &rng_), 0.0, 1.0));
  } else if (m.kind == NoteMsg::Off) {
    bool drop = false;
    for (int k = 0; k < kDrop; ++k)
      if (dropped_[k] == m.id && m.id != 0) {
        dropped_[k] = 0;
        drop = true;
      }
    if (drop) return;
  }
  out.push(m);
}

// ------------------------------------------------------------------ process
void NoteScriptFx::process(const PluginState& s, const NoteFxAux& aux, const NoteFxContext& ctx, const NoteBuffer& in, NoteBuffer& out) {
  const auto* sa = dynamic_cast<const NoteScriptAux*>(aux.custom.get());
  if (!sa || sa->prog.legacy) {  // today's scripts: exactly the old path
    for (int i = 0; i < in.count; ++i) {
      if (sa) runLegacy(*sa, s, ctx, in.ev[i], out);
      else out.push(in.ev[i]);
    }
    clock_ += ctx.len;
    return;
  }
  aux_ = &aux;
  prog_ = &sa->prog;
  if (progAux_ != sa) {
    progAux_ = sa;
    initProgram();
  }
  const ns::Program& p = *prog_;
  const bool enabled = prmOf(s, NsEnable, 1) >= 0.5f;
  opsBlock_ = 0;
  for (int k = 0; k < ns::kKnobs; ++k) {
    const ns::Knob& kn = p.knobs[static_cast<size_t>(k)];
    v_[ns::SKnobA + k] = kn.lo + (kn.hi - kn.lo) * prmOf(s, knobParam(k), 0.5f);
  }
  const double ppq = std::max(1, ctx.ppq);
  auto setTime = [&](int off) {
    curBeat_ = ctx.tickAt(off) / ppq;
    v_[ns::SBeat] = curBeat_;
    v_[ns::ST] = static_cast<double>(clock_ + off - ctx.from) / ctx.sampleRate;
    v_[ns::SN] = static_cast<double>(count_);
    v_[ns::SBar] = std::floor(curBeat_ / 4.0 + 1e-9);
    v_[ns::SBeatPos] = frac(curBeat_ + 1e-9);
    v_[ns::SStep16] = std::floor(frac(curBeat_ / 4.0 + 1e-9) * 16.0 + 1e-6);
    v_[ns::STempo] = ctx.tempo;
    v_[ns::SPlaying] = ctx.playing ? 1.0 : 0.0;
  };
  auto clearLocals = [&]() {
    for (int i = ns::SFixedCount; i < p.slots; ++i) {
      bool keep = false;
      for (int vs : p.varSlots) keep = keep || vs == i;
      if (!keep) v_[i] = 0;
    }
  };
  auto setNote = [&](const NoteMsg& m) {
    v_[ns::SPitch] = m.pitch - m.detune;
    v_[ns::SVel] = v_[ns::SVelocity] = m.velocity;
    v_[ns::SPlay] = 1, v_[ns::SLength] = 0, v_[ns::SDelay] = 0, v_[ns::SChance] = 1, v_[ns::STarget] = 0;
    v_[ns::SPan] = m.pan, v_[ns::SRelease] = m.release, v_[ns::SModX] = m.modX, v_[ns::SModY] = m.modY, v_[ns::SFine] = m.detune;
    v_[ns::SColor] = m.color;
    v_[ns::SId] = m.id;
  };
  // the clock steps of this block
  int clockOff[64];
  int nClock = 0;
  if (p.entry[ns::EnClock] >= 0 && enabled) {
    const double stepTicks = std::max(1e-6, p.clockBeats * ppq);
    if (ctx.playing) {
      const double t0 = ctx.tickAt(ctx.from), t1 = ctx.tickAt(ctx.end());
      for (double g = std::ceil(t0 / stepTicks - 1e-9) * stepTicks; g < t1 - 1e-9 && nClock < 64; g += stepTicks) {
        if (std::fabs(g - lastClockTick_) < 1e-9) continue;
        const int64_t o = ctx.offsetOf(g);
        if (o >= ctx.end()) break;
        clockOff[nClock++] = static_cast<int>(std::max<int64_t>(o, ctx.from));
        lastClockTick_ = g;
      }
    } else if (p.clockFree) {
      const int64_t stepS = std::max<int64_t>(1, std::llround(stepTicks * ctx.spt));
      if (nextFree_ < clock_) nextFree_ = clock_;
      while (nextFree_ < clock_ + ctx.len && nClock < 64) {
        clockOff[nClock++] = static_cast<int>(ctx.from + (nextFree_ - clock_));
        nextFree_ += stepS;
      }
    }
  }
  // on start
  if (p.entry[ns::EnStart] >= 0 && enabled && (!started_ || (ctx.playing && !wasPlaying_))) {
    setTime(ctx.from);
    clearLocals();
    setNote(NoteMsg{});
    inNote_ = false;
    addsLeft_ = ns::kAddsPerEvent;
    runEvent(ns::EnStart, ctx, ctx.from, nullptr, nullptr, out);
  }
  started_ = true;
  wasPlaying_ = ctx.playing;

  int ci = 0;
  for (int i = 0; i <= in.count; ++i) {
    const int off = i < in.count ? in.ev[i].offset : ctx.end();
    // clock steps up to this event
    while (ci < nClock && clockOff[ci] <= off && (i < in.count || clockOff[ci] < ctx.end())) {
      flushPending(ctx, clock_ + (clockOff[ci] - ctx.from) + 1, out);
      setTime(clockOff[ci]);
      clearLocals();
      setNote(NoteMsg{});
      inNote_ = false;
      addsLeft_ = ns::kAddsPerEvent;
      lastStep_ = static_cast<int>(v_[ns::SStep16]);
      runEvent(ns::EnClock, ctx, clockOff[ci], nullptr, nullptr, out);
      ++ci;
    }
    if (i == in.count) break;
    flushPending(ctx, clock_ + (off - ctx.from) + 1, out);
    NoteMsg m = in.ev[i];
    if (m.kind == NoteMsg::On) {
      if (!enabled) {
        out.push(m);
        continue;
      }
      setTime(off);
      clearLocals();
      setNote(m);
      v_[ns::SInterval] = m.pitch - v_[ns::SLastPitch];
      v_[ns::SSince] = curBeat_ - v_[ns::SLastBeat];
      preview(0, curBeat_, m.pitch, m.velocity, 0);
      Sounding* sd = nullptr;
      for (auto& x : sound_)
        if (!x.used) {
          sd = &x;
          break;
        }
      if (sd) {
        sd->used = true, sd->in = m.id, sd->pitch = m.pitch, sd->vel = m.velocity, sd->startBeat = curBeat_, sd->nOut = 0;
      } else {
        overflow.store(1, std::memory_order_relaxed);
      }
      inNote_ = true;
      addsLeft_ = ns::kAddsPerEvent;
      runEvent(ns::EnNote, ctx, off, &m, sd, out);
      inNote_ = false;
      ++count_;
      v_[ns::SLastPitch] = m.pitch, v_[ns::SLastVel] = m.velocity, v_[ns::SLastBeat] = curBeat_;
      const double chance = v_[ns::SChance];
      const bool play = v_[ns::SPlay] >= 0.5 && (chance >= 1.0 || draw(-1) < chance);
      if (sd)
        for (size_t k = 0; k < p.noteVarSlots.size() && k < static_cast<size_t>(ns::kNoteVars); ++k) sd->vars[k] = v_[p.noteVarSlots[k]];
      if (play) {
        const double fine = v_[ns::SFine];
        m.pitch = static_cast<float>(ns::clampPitch(v_[ns::SPitch]) + fine);
        m.detune = static_cast<float>(fine);
        m.velocity = static_cast<float>(std::clamp(v_[ns::SVel], 0.0, 1.0));
        m.pan = static_cast<float>(std::clamp(v_[ns::SPan], -1.0, 1.0));
        m.release = static_cast<float>(std::clamp(v_[ns::SRelease], 0.0, 1.0));
        m.modX = static_cast<float>(std::clamp(v_[ns::SModX], 0.0, 1.0));
        m.modY = static_cast<float>(std::clamp(v_[ns::SModY], 0.0, 1.0));
        m.color = static_cast<int16_t>(std::clamp(std::lround(v_[ns::SColor]), 0L, 15L));
        const int tg = static_cast<int>(std::lround(v_[ns::STarget]));
        if (tg >= 1 && tg <= 8) m.target = static_cast<int16_t>(aux.targets[tg - 1]);
        emitNote(ctx, off, m, v_[ns::SDelay], v_[ns::SLength], sd, out, true);
      }
      if (!sd && play && !(v_[ns::SLength] > 0)) {}  // untracked: its note-off passes through as it comes
    } else if (m.kind == NoteMsg::Off) {
      Sounding* sd = nullptr;
      for (auto& x : sound_)
        if (x.used && x.in == m.id && m.id != 0) {
          sd = &x;
          break;
        }
      if (!sd) {
        out.push(m);
        continue;
      }
      if (p.entry[ns::EnRelease] >= 0 && enabled) {
        setTime(off);
        clearLocals();
        NoteMsg orig = m;
        orig.pitch = sd->pitch, orig.velocity = m.velocity;
        setNote(orig);
        v_[ns::SLength] = curBeat_ - sd->startBeat;
        for (size_t k = 0; k < p.noteVarSlots.size() && k < static_cast<size_t>(ns::kNoteVars); ++k) v_[p.noteVarSlots[k]] = sd->vars[k];
        inNote_ = false;
        addsLeft_ = ns::kAddsPerEvent;
        runEvent(ns::EnRelease, ctx, off, &orig, nullptr, out);
      }
      for (int k = 0; k < sd->nOut; ++k) {  // the note and its added notes end with it
        bool cancelled = false;
        for (int q = 0; q < nPend_; ++q)
          if (pend_[q].msg.id == sd->out[k] && pend_[q].msg.kind == NoteMsg::On) {  // not started yet: never starts
            for (int r = q + 1; r < nPend_; ++r) pend_[r - 1] = pend_[r];
            --nPend_;
            cancelled = true;
            break;
          }
        if (cancelled) continue;
        NoteMsg o;
        o.kind = NoteMsg::Off;
        o.offset = off;
        o.id = sd->out[k];
        o.target = sd->target[k];
        o.pitch = m.pitch, o.velocity = m.velocity;
        out.push(o);
      }
      sd->used = false;
    } else {  // all notes off: everything sounding ends, nothing waiting starts
      for (auto& x : sound_) {
        if (x.used)
          for (int k = 0; k < x.nOut; ++k) {
            bool waiting = false;
            for (int q = 0; q < nPend_; ++q) waiting = waiting || (pend_[q].msg.id == x.out[k] && pend_[q].msg.kind == NoteMsg::On);
            if (waiting) continue;
            NoteMsg o;
            o.kind = NoteMsg::Off, o.offset = off, o.id = x.out[k], o.target = x.target[k];
            out.push(o);
          }
        x.used = false;
      }
      int keep = 0;
      for (int q = 0; q < nPend_; ++q)
        if (pend_[q].msg.kind == NoteMsg::Off) {
          NoteMsg o = pend_[q].msg;
          o.offset = off;
          out.push(o);
        }
      nPend_ = keep;
      out.push(m);
    }
  }
  flushPending(ctx, clock_ + ctx.len, out);
  out.sort();
  clock_ += ctx.len;
}

// ------------------------------------------------------------------ headless phrase (the editor's test run)
std::vector<PhraseNote> runPhrase(const PluginState& state, std::shared_ptr<const NoteScriptAux> aux, const std::vector<PhraseNote>& in, double tempo,
                                  double beats) {
  std::vector<PhraseNote> outNotes;
  auto fx = std::make_unique<NoteScriptFx>();
  NoteFxAux a;
  a.custom = aux;
  uint32_t ids = 1;
  NoteFxContext ctx;
  ctx.sampleRate = 48000;
  ctx.tempo = tempo;
  ctx.ppq = 96;
  ctx.spt = ctx.sampleRate * 60.0 / tempo / ctx.ppq;
  ctx.playing = true;
  ctx.idCounter = &ids;
  const int block = 256;
  const int64_t total = static_cast<int64_t>(std::ceil(beats * ctx.ppq * ctx.spt)) + block;
  struct Ev {
    int64_t at;
    NoteMsg m;
  };
  std::vector<Ev> evs;
  uint32_t id = 0x100;
  for (const auto& n : in) {
    NoteMsg on;
    on.kind = NoteMsg::On, on.id = ++id, on.pitch = n.pitch, on.velocity = n.vel;
    NoteMsg off = on;
    off.kind = NoteMsg::Off;
    evs.push_back({static_cast<int64_t>(std::llround(n.beat * ctx.ppq * ctx.spt)), on});
    evs.push_back({static_cast<int64_t>(std::llround((n.beat + std::max(0.01, n.len)) * ctx.ppq * ctx.spt)), off});
  }
  std::stable_sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.at < y.at; });
  struct Open {
    uint32_t id;
    double beat;
    float pitch, vel;
  };
  std::vector<Open> open;
  NoteBuffer inb, outb;
  size_t ei = 0;
  for (int64_t t = 0; t < total; t += block) {
    ctx.clock = t, ctx.from = 0, ctx.len = block;
    inb.clear(), outb.clear();
    while (ei < evs.size() && evs[ei].at < t + block) {
      NoteMsg m = evs[ei].m;
      m.offset = static_cast<int>(evs[ei].at - t);
      inb.push(m);
      ++ei;
    }
    fx->process(state, a, ctx, inb, outb);
    for (int i = 0; i < outb.count; ++i) {
      const NoteMsg& m = outb.ev[i];
      const double beat = static_cast<double>(t + m.offset) / (ctx.ppq * ctx.spt);
      if (m.kind == NoteMsg::On) {
        open.push_back({m.id, beat, m.pitch, m.velocity});
      } else if (m.kind == NoteMsg::Off) {
        for (size_t k = 0; k < open.size(); ++k)
          if (open[k].id == m.id) {
            outNotes.push_back({open[k].beat, beat - open[k].beat, open[k].pitch, open[k].vel});
            open.erase(open.begin() + static_cast<long>(k));
            break;
          }
      }
    }
  }
  for (const auto& o : open) outNotes.push_back({o.beat, std::max(0.0, beats - o.beat), o.pitch, o.vel});
  std::sort(outNotes.begin(), outNotes.end(), [](const PhraseNote& x, const PhraseNote& y) { return x.beat < y.beat || (x.beat == y.beat && x.pitch < y.pitch); });
  return outNotes;
}

int applyKnobDefaults(const std::string& oldBody, const std::string& newBody, std::vector<float>& params) {
  ns::Program was, now;
  ns::compile(oldBody, was);
  ns::compile(newBody, now);
  int n = 0;
  for (int k = 0; k < ns::kKnobs; ++k) {
    const ns::Knob& o = was.knobs[static_cast<size_t>(k)];
    const ns::Knob& kn = now.knobs[static_cast<size_t>(k)];
    if (!kn.declared) continue;
    if (o.declared && o.lo == kn.lo && o.hi == kn.hi && o.def == kn.def) continue;
    const size_t at = static_cast<size_t>(knobParam(k));
    if (at >= params.size() || !(kn.hi > kn.lo)) continue;
    params[at] = static_cast<float>(std::clamp((kn.def - kn.lo) / (kn.hi - kn.lo), 0.0, 1.0));
    ++n;
  }
  return n;
}

}  // namespace gl::packs::modulation
