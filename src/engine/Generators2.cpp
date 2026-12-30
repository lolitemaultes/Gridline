// Gridline — Wave 2 instruments: Drum Pads, FM Synth, Acid Bass, Keys,
// Slicer, Granular, MIDI Out. Audio-thread only; no allocation after creation.
#include "SampleTap.h"
#include "TimeStretch.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <memory>
#include <vector>
#include <cmath>
#include "SlicexEngine.h"
#include "RegionActivity.h"
#include "../core/PluginParams.h"
#include "Dsp.h"
#include "EffectRest.h"
#include "Generators.h"
#include "Effects.h"
#include "Slicing.h"
#include "KerfMarks.h"

namespace gl {

using namespace dsp;

namespace {

float param(const PluginState& s, int i, float dflt = 0.f) {
  return i >= 0 && i < static_cast<int>(s.params.size()) ? s.params[static_cast<size_t>(i)] : dflt;
}

// J-87: band-limited read (windowed sinc, cutoff following the read rate) for
// pitched sample playback: no aliasing when pitched up, no dulling between
// samples. Exact on whole frames.
inline void interpBl(const Sample& s, double pos, double rate, float& l, float& r) {
  const double fl = std::floor(pos);
  if (std::fabs(rate) <= 1.000001 && pos - fl < 1e-9 && pos >= 0 && fl < static_cast<double>(s.frames())) {  // exact unless reading faster
    const auto i = static_cast<size_t>(fl);
    l = s.left[i];
    r = s.right[i];
    return;
  }
  stretch::readSinc2(s.left.data(), s.right.data(), static_cast<int64_t>(s.frames()), pos, std::fabs(rate),
                     stretch::sincTable(stretch::Quality::Realtime), l, r);
}

// ============================================================ Drum Pads
// 32 pads (banks A and B), each with any number of velocity layers (stacked or
// round-robin / random), a MIDI note (or base note + index), cut / cut-by
// groups, mute / solo, an AHDSR envelope (one-shot or note-off release) or a
// multi-point volume envelope, a pan envelope and a play region.
class PadsGen final : public Generator {
 public:
  bool active() const override {
    for (const auto& v : voices_)
      if (v.on) return true;
    return false;
  }

 protected:
  bool perVoiceExpression() const override { return true; }  // K-193
  // Multi-point envelope runner (see PadEnvelope).
  struct EnvRun {
    int seg = 1;          // segment being run: from point seg-1 to seg
    double t = 0;         // seconds into the segment
    double value = 0;
    bool done = false;
    void start(const PadEnvelope& e) {
      seg = 1, t = 0, done = e.n <= 1;
      value = e.n > 0 ? e.v[0] : 1.0;
    }
    // Advances by dt seconds; `held` keeps the sustain point / loop.
    void step(const PadEnvelope& e, double dt, bool held) {
      if (done || e.n <= 1) return;
      if (held && e.sustain >= 0 && seg - 1 == e.sustain) {  // holding at the sustain point
        value = e.v[e.sustain];
        return;
      }
      t += dt;
      while (!done) {
        double len = e.t[seg];
        if (t < len) break;
        t -= len;
        ++seg;
        if (held && e.loopEnd >= 0 && seg - 1 == e.loopEnd) seg = e.loopStart + 1;
        if (seg >= e.n) {
          done = true;
          value = e.v[e.n - 1];
          return;
        }
        if (held && e.sustain >= 0 && seg - 1 == e.sustain) {
          value = e.v[e.sustain];
          t = 0;
          return;
        }
      }
      double len = e.t[seg];
      double x = len > 0 ? t / len : 1.0;
      value = e.v[seg - 1] + (e.v[seg] - e.v[seg - 1]) * padEnvCurve(e.ten[seg], x);
    }
  };
  struct Voice {
    bool on = false, held = false;
    uint32_t id = 0;
    int pad = 0, group = 0;
    double pos = 0, rate = 1, endPos = 0, startPos = 0;
    double baseRate = 1, semi = 0, semiTo = 0, semiStep = 0;  // K-144: a slide, semitones off the pad's key
    int64_t semiLeft = 0;
    float gl = 0, gr = 0, fade = 1, fadeStep = 0;
    float level = 0, pan = 0;
    bool reverse = false;
    const Sample* smp = nullptr;  // owned by the sample cache (never freed while running)
    uint64_t age = 0;
    // AHDSR envelope
    int stage = 0;  // 0 attack, 1 hold, 2 decay/sustain, 3 release
    double env = 0, holdLeft = 0;
    // multi-point envelopes (when the pad has them)
    bool useVolEnv = false, usePanEnv = false;
    EnvRun volEnv, panEnv;
    int ctr = 0;
    VoiceExpr vx;  // K-193: the note's own pressure and timbre response
  };
  void configure(const PluginState& s, const ChannelAux& aux, const ProcessContext& ctx) override {
    using namespace pp;
    state_ = &s;
    aux_ = &aux;
    view_ = padsAuxView(padsAuxOf(aux));
    sr_ = ctx.sampleRate;
    anySolo_ = false;
    for (int p = 0; p < kPadsAll; ++p)
      if (param(s, padE(p, PadSolo)) >= 0.5f) anySolo_ = true;
  }
  int padNote(int p) const {
    using namespace pp;
    int n = static_cast<int>(std::lround(param(*state_, padE(p, PadNote), -1)));
    return n >= 0 ? n : static_cast<int>(std::lround(param(*state_, PadsBaseNote, 60))) + p;
  }
  // J-180: a pad plays on the note's written key (its fine pitch / the channel pitch never pick another pad).
  void onNoteOnEx(uint32_t id, double pitch, float vel, const NoteProps& np) override { onNoteOn(id, pitch - np.detune, vel); }
  void onNoteOn(uint32_t id, double pitch, float vel) override {
    int note = static_cast<int>(std::lround(pitch));
    for (int p = 0; p < pp::kPadsAll; ++p)
      if (padNote(p) == note) triggerPad(id, p, vel);
  }
  struct LayerSel {
    int layer;
    float level, pan, tune;
    bool reverse;
    double start, end;
  };
  void triggerPad(uint32_t id, int pad, float vel) {
    using namespace pp;
    const PluginState& s = *state_;
    if (param(s, padE(pad, PadMute)) >= 0.5f) return;
    if (anySolo_ && param(s, padE(pad, PadSolo)) < 0.5f) return;
    // Cut groups: this pad chokes its cut-by group (legacy: its own group).
    int group = static_cast<int>(param(s, padP(pad, PadCut)) + 0.5f);
    int cutBy = static_cast<int>(param(s, padE(pad, PadCutBy)) + 0.5f);
    int choke = cutBy > 0 ? cutBy : group;
    if (choke > 0)
      for (auto& v : voices_)
        if (v.on && v.group == choke) v.fadeStep = static_cast<float>(1.0 / std::max(1.0, 0.005 * sr_));
    // Layers whose velocity range holds this hit (parameter layers 1..4, data layers 5..).
    int vel127 = static_cast<int>(std::lround(vel * 127));
    const int nLayers = view_.layers ? std::clamp(view_.layers[pad], kPadLayers, kPadMaxLayers) : kPadLayers;
    LayerSel cand[kPadMaxLayers];
    int nc = 0;
    for (int l = 0; l < nLayers; ++l) {
      LayerSel c{l, 1, 0, 0, false, 0, 1};
      int lo, hi;
      if (l < kPadLayers) {
        if (param(s, padL(pad, l, LayEnabled), l == 0 ? 1.f : 0.f) < 0.5f) continue;
        lo = static_cast<int>(param(s, padL(pad, l, LayVelLow))), hi = static_cast<int>(param(s, padL(pad, l, LayVelHigh), 127));
        c.level = param(s, padL(pad, l, LayLevel), 1), c.pan = param(s, padL(pad, l, LayPan)), c.tune = param(s, padL(pad, l, LayTune));
        c.reverse = param(s, padL(pad, l, LayReverse)) >= 0.5f;
        c.start = param(s, padL(pad, l, LayStart)), c.end = param(s, padL(pad, l, LayEnd), 1);
      } else {
        if (!view_.extra) continue;
        const PadLayerX& x = view_.extra[pad * kPadMaxLayers + l];
        lo = x.lo, hi = x.hi;
        c.level = x.level, c.pan = x.pan, c.tune = x.tune, c.reverse = x.reverse;
      }
      if (vel127 < lo || vel127 > hi) continue;
      const Sample* smp = aux_->sample(static_cast<size_t>(padLayerSampleX(pad, l))).get();
      if (!smp || smp->frames() < 2) continue;
      cand[nc++] = c;
    }
    if (nc == 0) return;
    int mode = static_cast<int>(param(s, padE(pad, PadLayerMode)) + 0.5f);
    int first = 0, count = nc;
    if (mode != LayerStack && nc > 1) {
      int& last = lastLayer_[pad];
      int pick;
      switch (mode) {
        case LayerCycle: pick = (last + 1) % nc; break;
        case LayerCycleBack: pick = (last - 1 + nc) % nc; break;
        case LayerRandomNoRepeat:
          pick = static_cast<int>((rng_.next() * 0.5 + 0.5) * (nc - 1)) % std::max(1, nc - 1);
          if (pick >= last) ++pick;
          pick = std::min(pick, nc - 1);
          break;
        default: pick = static_cast<int>((rng_.next() * 0.5 + 0.5) * nc) % nc; break;
      }
      last = pick;
      first = pick, count = 1;
    }
    bool velScale = param(s, padE(pad, PadVelScale), 1) >= 0.5f;
    float velAmt = velScale ? param(s, PadsVelocity, 0.8f) : 0.f;
    const PadEnvelope* ve = view_.vol && view_.vol[pad].on && view_.vol[pad].n > 0 ? &view_.vol[pad] : nullptr;
    const PadEnvelope* pe = view_.pan && view_.pan[pad].on && view_.pan[pad].n > 0 ? &view_.pan[pad] : nullptr;
    for (int c = first; c < first + count; ++c) {
      const LayerSel& L = cand[c];
      const Sample* smp = aux_->sample(static_cast<size_t>(padLayerSampleX(pad, L.layer))).get();
      Voice* pick = nullptr;
      for (auto& v : voices_)
        if (!v.on) {
          pick = &v;
          break;
        }
      if (!pick)
        for (auto& v : voices_)
          if (!pick || v.age < pick->age) pick = &v;
      Voice& v = *pick;
      v = Voice{};
      v.on = v.held = true;
      v.id = id;
      v.pad = pad;
      v.group = group;
      v.smp = smp;
      v.age = ++clock_;
      tap::play(smp);  // J-219
      double len = static_cast<double>(smp->frames()) - 2;
      double st = std::clamp(static_cast<double>(param(s, padE(pad, PadStart))) + L.start, 0.0, 1.0);
      double en = std::clamp(L.end, std::min(st + 0.001, 1.0), 1.0);  // start at the very end: lo must not pass hi
      v.startPos = st * len, v.endPos = en * len;
      v.reverse = (param(s, padP(pad, PadReverse)) >= 0.5f) != L.reverse;
      v.rate = std::pow(2.0, (param(s, padP(pad, PadTune)) + L.tune) / 12.0) * smp->sampleRate / sr_;
      v.baseRate = v.rate, v.semi = 0, v.semiLeft = 0;
      v.pos = v.reverse ? v.endPos : v.startPos;
      v.level = param(s, padP(pad, PadLevel), 0.8f) * L.level * (1 - velAmt + velAmt * vel) * param(s, PadsVolume, 0.8f);
      v.pan = static_cast<float>(std::clamp(static_cast<double>(param(s, padP(pad, PadPan))) + L.pan, -1.0, 1.0));
      setGains(v, 0.0);
      double atk = param(s, padE(pad, PadAttack));
      v.stage = atk > 0.0005 ? 0 : 1;
      v.env = atk > 0.0005 ? 0.0 : 1.0;
      v.holdLeft = param(s, padE(pad, PadHold), 10) * sr_;
      if (ve) v.useVolEnv = true, v.volEnv.start(*ve);
      if (pe) v.usePanEnv = true, v.panEnv.start(*pe);
    }
  }
  static void setGains(Voice& v, double panMod) {
    double pl, pr;
    panGains(std::clamp(static_cast<double>(v.pan) + panMod, -1.0, 1.0), pl, pr);
    v.gl = static_cast<float>(v.level * pl);
    v.gr = static_cast<float>(v.level * pr);
  }
  // K-144: a slide plays the pad's sample faster or slower by its interval from the pad's key.
  bool supportsGlide() const override { return true; }
  void onGlide(uint32_t id, double pitch, double seconds) override {
    for (auto& v : voices_)
      if (v.on && v.id == id) {
        v.semiTo = pitch - padNote(v.pad);
        v.semiLeft = std::max<int64_t>(1, static_cast<int64_t>(seconds * sr_));
        v.semiStep = (v.semiTo - v.semi) / static_cast<double>(v.semiLeft);
      }
  }
  void onNoteOff(uint32_t id) override {
    for (auto& v : voices_)
      if (v.on && v.held && v.id == id) {
        v.held = false;
        if (param(*state_, pp::padE(v.pad, pp::PadOneShot), 1) < 0.5f) v.stage = 3;
      }
  }
  // K-165: the channel's cut groups, mono and voice limit choke the hit over 4 ms (one-shot pads too).
  void onCut(uint32_t id) override {
    for (auto& v : voices_)
      if (v.on && v.id == id && v.fadeStep == 0) v.held = false, v.fadeStep = static_cast<float>(1.0 / std::max(1.0, 0.004 * sr_));
  }
  void onAllOff() override {
    for (auto& v : voices_) v.held = false;
  }
  void onKill() override {
    for (auto& v : voices_) v = Voice{};
  }
  void render(float* L, float* R, int n) override {
    using namespace pp;
    const double dt = 1.0 / sr_;
    for (auto& v : voices_) {
      if (!v.on) continue;
      const Sample& sm = *v.smp;
      const PluginState& s = *state_;
      double atkInc = 1.0 / std::max(1.0, param(s, padE(v.pad, PadAttack)) * sr_);
      double decC = std::exp(-1.0 / std::max(1.0, param(s, padE(v.pad, PadDecay), 10) * sr_ * 0.25));
      double sus = param(s, padE(v.pad, PadSustain), 1);
      double relC = std::exp(-1.0 / std::max(1.0, param(s, padE(v.pad, PadRelease), 0.05f) * sr_ * 0.25));
      const PadEnvelope* ve = v.useVolEnv && view_.vol ? &view_.vol[v.pad] : nullptr;
      const PadEnvelope* pe = v.usePanEnv && view_.pan ? &view_.pan[v.pad] : nullptr;
      tap::Run run;  // J-219: Track Receipt coverage
      if (tap::active()) run.begin(v.smp);
      exprVoice(v.vx, v.id);  // K-193
      for (int i = 0; i < n; ++i) {
        if (v.pos < v.startPos - 1 || v.pos > v.endPos || v.fade <= 0) {
          v.on = false;
          break;
        }
        double a;
        if (ve) {  // multi-point volume envelope (the note-off releases it unless one-shot)
          v.volEnv.step(*ve, dt, v.held);
          a = v.volEnv.value;
          if (v.volEnv.done && a < 1e-4) v.fade = 0;
        } else {
          switch (v.stage) {
            case 0:
              v.env += atkInc;
              if (v.env >= 1) v.env = 1, v.stage = 1;
              break;
            case 1:
              if (--v.holdLeft <= 0) v.stage = 2;
              break;
            case 2: v.env = sus + (v.env - sus) * decC; break;
            default:
              v.env *= relC;
              if (v.env < 1e-4) v.fade = 0;
              break;
          }
          a = v.env;
        }
        if (pe && (v.ctr++ & 15) == 0) {
          v.panEnv.step(*pe, dt * 16, v.held);
          setGains(v, (v.panEnv.value - 0.5) * 2.0);
        }
        float g = v.fade * static_cast<float>(a);
        float sl, sr;
        if (v.semiLeft > 0) {  // K-144: the slide retunes every 16 samples
          --v.semiLeft;
          v.semi = v.semiLeft == 0 ? v.semiTo : v.semi + v.semiStep;
          if ((v.semiLeft & 15) == 0) v.rate = v.baseRate * std::exp2(v.semi / 12.0);
        }
        run.at(v.pos);
        interpBl(sm, v.pos, v.rate, sl, sr);
        if (v.vx.on) {  // K-193: the note's level / brightness after the envelope, before the pan
          float el = sl * g, er = sr * g;
          v.vx.apply(el, er);
          L[i] += el * v.gl;
          R[i] += er * v.gr;
        } else {
          L[i] += sl * v.gl * g;
          R[i] += sr * v.gr * g;
        }
        v.pos += v.reverse ? -v.rate : v.rate;
        v.fade -= v.fadeStep;
      }
    }
  }

 private:
  std::array<Voice, 64> voices_{};
  const PluginState* state_ = nullptr;
  const ChannelAux* aux_ = nullptr;
  PadsAuxView view_;
  double sr_ = 44100;
  uint64_t clock_ = 0;
  bool anySolo_ = false;
  int lastLayer_[pp::kPadsAll] = {};
  Noise rng_;
};

// ============================================================ FM Synth
// Modulators of each operator per algorithm (bit k set = op k modulates), and carriers.
struct FmAlgo {
  uint8_t mods[4];
  uint8_t carriers;
};
const FmAlgo kAlgos[8] = {
    {{0b0010, 0b0100, 0b1000, 0}, 0b0001},  // 4→3→2→1
    {{0b0010, 0b1100, 0, 0}, 0b0001},       // (3+4)→2→1
    {{0b1010, 0b0100, 0, 0}, 0b0001},       // 3→2→1 + 4→1
    {{0b0110, 0, 0b1000, 0}, 0b0001},       // 4→3→1 + 2→1
    {{0b0010, 0, 0b1000, 0}, 0b0101},       // 4→3, 2→1
    {{0b1000, 0b1000, 0b1000, 0}, 0b0111},  // 4→(1,2,3)
    {{0, 0, 0b1000, 0}, 0b0111},            // 4→3 + 2 + 1
    {{0, 0, 0, 0}, 0b1111},                 // all carriers
};

class FmGen final : public Generator {
 public:
  bool active() const override {
    for (const auto& v : voices_)
      if (v.on) return true;
    return false;
  }

 protected:
  bool perVoiceExpression() const override { return true; }  // K-193
  struct Voice {
    bool on = false, held = false;
    uint32_t id = 0;
    double note = 60, target = 60;
    PitchGlide slide;  // K-144: slide notes, porta and bend lines (linear, per note)
    float vel = 0;
    uint64_t age = 0;
    double ph[4] = {0, 0, 0, 0};
    double last[4] = {0, 0, 0, 0};
    Adsr env[4];
    double lfoPh = 0;
    float gain[4] = {0, 0, 0, 0};  // operator gains of the current control period
    uint32_t ctl = 0;              // samples rendered (control grid)
    VoiceExpr vx;                  // K-193: the note's own pressure and timbre response
  };
  void configure(const PluginState& s, const ChannelAux&, const ProcessContext& ctx) override {
    using namespace pp;
    sr_ = ctx.sampleRate;
    for (int o = 0; o < kFmOps; ++o) {
      ratio_[o] = param(s, fmParam(o, FmRatio), 1) * std::pow(2.0, param(s, fmParam(o, FmFine)) / 1200.0);
      level_[o] = param(s, fmParam(o, FmLevel));
      velSens_[o] = param(s, fmParam(o, FmVel), 0.5f);
      wave_[o] = param(s, fmExt(o, FmWave));
      fixed_[o] = param(s, fmExt(o, FmFixed)) >= 0.5f;
      offset_[o] = param(s, fmExt(o, FmOffset));
      thru_[o] = param(s, fmExt(o, FmThru));
      panGains(param(s, fmExt(o, FmPan)), panL_[o], panR_[o]);
      startPhase_[o] = param(s, fmExt(o, FmPhase));
      keyScale_[o] = param(s, fmExt(o, FmKeyScale));
      init_[o] = param(s, fmExt(o, FmInit));
      for (auto& v : voices_)
        v.env[o].set(sr_, param(s, fmParam(o, FmAttack), 0.002f), param(s, fmParam(o, FmDecay), 1),
                     param(s, fmParam(o, FmSustain)), param(s, fmParam(o, FmRelease), 0.4f));
    }
    algo_ = std::clamp(static_cast<int>(param(s, FmAlgorithm) + 0.5f), 0, 7);
    fb_ = param(s, FmFeedback);
    voices_n_ = std::clamp(static_cast<int>(param(s, FmVoices, 8) + 0.5f), 1, 16);
    vol_ = param(s, FmVolume, 0.6f);
    octave_ = std::round(param(s, FmOctave));
    lfoRate_ = param(s, FmLfoRate, 5), vibrato_ = param(s, FmVibrato), lfoIndex_ = param(s, FmLfoIndex);
    glide_ = param(s, FmGlide, 0.001f), pitchEnv_ = param(s, FmPitchEnv);
  }
  void onNoteOn(uint32_t id, double pitch, float vel) override {
    Voice* pick = nullptr;
    if (voices_n_ == 1 && voices_[0].on && voices_[0].held && glide_ > 0.002) {  // mono legato glide
      voices_[0].target = pitch;
      voices_[0].id = id;
      voices_[0].slide.stop();
      return;
    }
    for (int i = 0; i < voices_n_; ++i)
      if (!voices_[static_cast<size_t>(i)].on) {
        pick = &voices_[static_cast<size_t>(i)];
        break;
      }
    if (!pick)
      for (int i = 0; i < voices_n_; ++i)
        if (!pick || voices_[static_cast<size_t>(i)].age < pick->age) pick = &voices_[static_cast<size_t>(i)];
    Voice& v = *pick;
    if (!v.on)
      for (int o = 0; o < 4; ++o) v.ph[o] = startPhase_[o], v.last[o] = 0;
    v.on = v.held = true;
    v.id = id;
    v.note = v.target = pitch;
    v.slide = PitchGlide{};
    v.vel = vel;
    v.age = ++clock_;
    v.lfoPh = 0;
    v.ctl = 0;  // operator gains for the new note at its first sample
    for (int o = 0; o < 4; ++o) {
      if (init_[o] > 0) v.env[o].level = init_[o];
      v.env[o].gate(true);
    }
  }
  bool supportsGlide() const override { return true; }
  void onGlide(uint32_t id, double pitch, double seconds) override {
    for (auto& v : voices_)
      if (v.on && v.id == id) v.slide.start(v.note, pitch, seconds, sr_), v.target = pitch;
  }
  void onNoteOff(uint32_t id) override {
    for (auto& v : voices_)
      if (v.on && v.held && v.id == id) {
        v.held = false;
        for (auto& e : v.env) e.gate(false);
      }
  }
  void onAllOff() override {
    for (auto& v : voices_) {
      v.held = false;
      for (auto& e : v.env) e.gate(false);
    }
  }
  void onKill() override {
    for (auto& v : voices_) v = Voice{};
  }
  // Operator waveform: sine bent toward a brighter shape by phase distortion.
  static double opWave(double ph, double w) {
    if (w <= 0) return std::sin(kTwoPi * ph);
    double knee = 0.5 - 0.45 * w;  // compress the first half of the cycle
    double p = ph < knee ? ph / knee * 0.5 : 0.5 + (ph - knee) / (1 - knee) * 0.5;
    return std::sin(kTwoPi * p);
  }
  void render(float* L, float* R, int n) override {
    const FmAlgo& al = kAlgos[algo_];
    const double glideCoef = std::exp(-1.0 / std::max(1.0, glide_ * sr_ * 0.3));
    for (auto& v : voices_) {
      if (!v.on) continue;
      float* gain = v.gain;
      exprVoice(v.vx, v.id);  // K-193
      for (int i = 0; i < n; ++i) {
        // Operator gains (key scaling follows the gliding pitch) every 16
        // samples of the voice's own clock (J-30: once per host block made the
        // sound depend on the block size).
        if ((v.ctl++ & 15u) == 0)
          for (int o = 0; o < 4; ++o) {
            double ks = keyScale_[o] != 0 ? dbToGain(keyScale_[o] * 6.0 * (v.note - 60.0) / 12.0) : 1.0;
            gain[o] = static_cast<float>(level_[o] * (1 - velSens_[o] + velSens_[o] * v.vel) * ks);
          }
        double lfo = 0;
        if (vibrato_ > 0 || lfoIndex_ > 0) {
          lfo = std::sin(kTwoPi * v.lfoPh);
          v.lfoPh += lfoRate_ / sr_;
          v.lfoPh -= std::floor(v.lfoPh);
        }
        double semis = v.note + octave_ * 12.0 + lfo * vibrato_ / 100.0 + pitchEnv_ * v.env[0].level;
        double hz = noteToHz(semis);
        double out[4] = {};
        double modScale = 1.0 - lfoIndex_ * (0.5 + 0.5 * lfo);
        for (int o = 3; o >= 0; --o) {  // modulators always have higher indices
          double mod = 0;
          for (int m = 0; m < 4; ++m)
            if (al.mods[o] & (1 << m)) mod += out[m] * modScale;
          if (o == 3) mod += fb_ * v.last[3] * 1.5;
          double e = v.env[o].next();
          double pph = v.ph[o] + mod * 4.0 / kTwoPi;
          pph -= std::floor(pph);
          out[o] = opWave(pph, wave_[o]) * e * gain[o];
          v.last[o] = out[o];
          double f = (fixed_[o] ? ratio_[o] * 100.0 : hz * ratio_[o]) + offset_[o];
          v.ph[o] += f / sr_;
          v.ph[o] -= std::floor(v.ph[o]);
        }
        double sl = 0, sr = 0;
        int nc = 0;
        for (int o = 0; o < 4; ++o) {
          if (al.carriers & (1 << o)) {
            sl += out[o] * panL_[o], sr += out[o] * panR_[o], ++nc;
          } else if (thru_[o] > 0) {
            sl += out[o] * thru_[o] * panL_[o], sr += out[o] * thru_[o] * panR_[o];
          }
        }
        double k = vol_ / std::max(1, nc);
        if (v.vx.on) {  // K-193: the note's level / brightness on its own output
          double el = sl * k, er = sr * k;
          v.vx.apply(el, er);
          L[i] += static_cast<float>(el);
          R[i] += static_cast<float>(er);
        } else {
          L[i] += static_cast<float>(sl * k);
          R[i] += static_cast<float>(sr * k);
        }
        if (v.slide.active())
          v.slide.advance(v.note);
        else
          v.note = v.target + (v.note - v.target) * glideCoef;
        // Ends when its carriers' envelopes have, on its own clock (J-30: not at a block end).
        bool any = false;
        for (int o = 0; o < 4; ++o)
          if ((al.carriers & (1 << o)) && v.env[o].active()) any = true;
        if (!any) {
          v.on = false;
          break;
        }
      }
    }
  }

 private:
  std::array<Voice, 16> voices_{};
  double sr_ = 44100, ratio_[4] = {1, 1, 1, 1}, fb_ = 0;
  float level_[4] = {1, 0, 0, 0}, velSens_[4] = {0, 0, 0, 0}, vol_ = 0.6f;
  double wave_[4] = {}, offset_[4] = {}, thru_[4] = {}, panL_[4] = {1, 1, 1, 1}, panR_[4] = {1, 1, 1, 1}, startPhase_[4] = {}, keyScale_[4] = {},
         init_[4] = {};
  bool fixed_[4] = {};
  double octave_ = 0, lfoRate_ = 5, vibrato_ = 0, lfoIndex_ = 0, glide_ = 0.001, pitchEnv_ = 0;
  int algo_ = 0, voices_n_ = 8;
  uint64_t clock_ = 0;
};

// ============================================================ Acid Bass
class AcidGen final : public Generator {
 public:
  bool active() const override { return amp_ > 1e-5 || gate_ || (seqOn_ && playing_); }
  // K-438: the notes its sequencer played in the last process(), for the channels listening on the
  // channel's MIDI output port (and for writing the sequence to the piano roll).
  int takeMidiOut(MidiOutEvent* out, int max) override {
    const int k = std::min(sentCount_, max);
    for (int i = 0; i < k; ++i) out[i] = sent_[static_cast<size_t>(i)];
    sentCount_ = 0;
    return k;
  }

 protected:
  bool perVoiceExpression() const override { return true; }  // K-193: its one voice follows the sounding note
  void configure(const PluginState& s, const ChannelAux&, const ProcessContext& ctx) override {
    using namespace pp;
    sr_ = ctx.sampleRate;
    square_ = param(s, AcWave) >= 0.5f;
    cutoff_ = param(s, AcCutoff, 500);
    reso_ = param(s, AcReso, 0.7f);
    envMod_ = param(s, AcEnvMod, 0.55f);
    decay_ = param(s, AcDecay, 0.25f);
    accent_ = param(s, AcAccent, 0.6f);
    slide_ = param(s, AcSlide, 0.06f);
    drive_ = param(s, AcDrive, 0.2f);
    vol_ = param(s, AcVolume, 0.7f);
    tuning_ = param(s, AcTuning), blend_ = param(s, AcBlend), vintage_ = param(s, AcVintage) >= 0.5f;
    pw_ = param(s, AcPulseWidth, 0.5f), pwmRate_ = param(s, AcPwmRate, 1), pwmDepth_ = param(s, AcPwmDepth);
    hp_ = param(s, AcHighPass, 10), accDecay_ = param(s, AcAccentDecay, 0.25f), keyFollow_ = param(s, AcKeyFollow);
    clicks_ = param(s, AcClicks), driveTone_ = param(s, AcDriveTone, 20000), accThresh_ = param(s, AcAccentThresh, 0.9f);
    hpF_.setFreq(sr_, hp_);
    toneF_.setFreq(sr_, driveTone_);
    sqDc_.setFreq(sr_, 20);
    seqOn_ = param(s, AcSeqOn) >= 0.5f;
    seqLen_ = std::clamp(static_cast<int>(param(s, AcSeqLength, 16) + 0.5f), 1, kAcSteps);
    shuffle_ = param(s, AcSeqShuffle), seqGate_ = param(s, AcSeqGate, 0.5f);
    for (int k = 0; k < kAcSteps; ++k) {
      stepNote_[k] = static_cast<int>(param(s, acStep(k, AcStepNote)) + 0.5f);
      stepOct_[k] = static_cast<int>(param(s, acStep(k, AcStepOctave), 1) + 0.5f) - 1;
      stepAcc_[k] = param(s, acStep(k, AcStepAccent)) >= 0.5f;
      stepSlide_[k] = param(s, acStep(k, AcStepSlide)) >= 0.5f;
      stepGate_[k] = static_cast<int>(param(s, acStep(k, AcStepGate)) + 0.5f);
    }
    playing_ = ctx.playing;
    tick0_ = ctx.tick / std::max(1, ctx.ppq);
    spb_ = 60.0 / std::max(1.0, ctx.tempo) * sr_;
    blockPos_ = 0;
    sentCount_ = 0;  // a new block (messages nobody took are gone)
    if (!playing_) lastStep_ = -1;
    if (!(seqOn_ && playing_)) seqKeyOff(0);  // the sequence stopped: its sounding note ends
  }
  void trigger(double pitch, bool accent, bool legato) {
    target_ = pitch;
    glide_.stop();
    if (!legato) {
      pitch_ = pitch;
      fenv_ = 1;
      acc_ = accent ? 1.0f : 0.0f;
      click_ = clicks_;
    }
    gate_ = true;
  }
  void onNoteOn(uint32_t id, double pitch, float vel) override {
    held_[heldN_ < 16 ? heldN_++ : 15] = {id, pitch};
    if (seqOn_) {  // keys transpose the sequence
      transpose_ = pitch - 60;
      id_ = id;  // K-193: the sequence answers the expression of the key that transposes it
      return;
    }
    trigger(pitch, vel >= accThresh_, gate_);  // overlapping notes slide instead of retriggering
    id_ = id;
  }
  // K-144: slide notes, porta and bend lines glide the sounding note (the sequence keeps its own slides).
  bool supportsGlide() const override { return true; }
  void onGlide(uint32_t id, double pitch, double seconds) override {
    if (seqOn_) return;
    for (int i = 0; i < heldN_; ++i)
      if (held_[i].id == id) held_[i].pitch = pitch;
    if (id != id_ || !gate_) return;
    glide_.start(pitch_, pitch, seconds, sr_);
    target_ = pitch;
  }
  void onNoteOff(uint32_t id) override {
    for (int i = 0; i < heldN_; ++i)
      if (held_[i].id == id) {
        held_[i] = held_[--heldN_];
        break;
      }
    if (seqOn_) {
      if (heldN_ > 0) transpose_ = held_[heldN_ - 1].pitch - 60;
      return;
    }
    if (heldN_ > 0) {  // fall back to the most recent held note (slide)
      target_ = held_[heldN_ - 1].pitch;
      id_ = held_[heldN_ - 1].id;
    } else {
      gate_ = false;
    }
  }
  void onAllOff() override {
    heldN_ = 0;
    gate_ = false;
    seqKeyOff(0);
  }
  void onKill() override {
    heldN_ = 0;
    gate_ = false;
    amp_ = 0;
    f1_.reset();
    f2_.reset();
    lastStep_ = -1;
    seqKeyOff(0);
  }
  // K-438: the sequence as MIDI: a note-on for each step that starts a note (accents at velocity
  // 127, the rest at 100, under the accent threshold), its note-off when the gate closes. A slide
  // to a new key starts the new note before the old one ends (overlapping notes slide when they
  // are played back); a slide on the same key goes on as one note.
  void emit(uint8_t st, uint8_t a, uint8_t b, int offset) {
    if (sentCount_ >= static_cast<int>(sent_.size())) return;
    MidiOutEvent& e = sent_[static_cast<size_t>(sentCount_++)];
    e.offset = offset;
    e.s = st, e.a = a, e.b = b;
    e.pitch = -1.0f, e.time = 0.0f, e.detune = 0.0f;
  }
  void seqKeyOff(int offset) {
    if (seqKey_ < 0) return;
    emit(0x80, static_cast<uint8_t>(seqKey_), 0, offset);
    seqKey_ = -1;
  }
  void seqKeyOn(double pitch, bool accent, bool legato, int offset) {
    const int key = std::clamp(static_cast<int>(std::lround(pitch)), 0, 127);
    if (legato && key == seqKey_) return;
    const int old = seqKey_;
    emit(0x90, static_cast<uint8_t>(key), accent ? 127 : 100, offset);
    seqKey_ = key;
    if (old >= 0 && old != key) emit(0x80, static_cast<uint8_t>(old), 0, offset);
  }
  // Internal 16-step sequencer, locked to the song position.
  void runSequencer(int i) {
    double beat = tick0_ + (blockPos_ + i) / spb_;
    double stepF = beat * 4.0;
    long k = static_cast<long>(std::floor(stepF));
    double local = stepF - static_cast<double>(k);
    if (k % 2 != 0) {  // shuffle delays the off-beat 16ths
      double delay = shuffle_ * 0.5;
      if (local < delay) {
        --k;
        local += 1.0;
      } else {
        local -= delay;
      }
    }
    int step = static_cast<int>(((k % seqLen_) + seqLen_) % seqLen_);
    if (k != lastStep_) {
      int prev = lastStep_ >= 0 ? static_cast<int>(((lastStep_ % seqLen_) + seqLen_) % seqLen_) : -1;
      lastStep_ = k;
      bool prevSlide = prev >= 0 && stepSlide_[prev] && stepGate_[prev] != 0;
      const int at = static_cast<int>(blockPos_ + i);
      if (stepGate_[step] == 1) {
        double pitch = 48 + stepNote_[step] + stepOct_[step] * 12 + transpose_;
        const bool legato = prevSlide && gate_;
        seqKeyOn(pitch, stepAcc_[step], legato, at);
        trigger(pitch, stepAcc_[step], legato);
      } else if (stepGate_[step] == 0 && !prevSlide) {
        gate_ = false;
        seqKeyOff(at);
      }
    }
    // Gate length: release inside the step unless it slides or the next step ties.
    int next = (step + 1) % seqLen_;
    if (stepGate_[step] != 0 && !stepSlide_[step] && stepGate_[next] != 2 && local > seqGate_ && gate_) {
      gate_ = false;
      seqKeyOff(static_cast<int>(blockPos_ + i));
    }
  }
  // K-142: its oscillator, slide and filters run free: at rest the same render runs on unheard,
  // so the next note starts where it would have.
  void rested(int n) override {
    float l[256], r[256];  // its render is per sample: any split is the same
    for (int pos = 0; pos < n;) {
      const int m = std::min(n - pos, 256);
      std::fill(l, l + m, 0.f);
      std::fill(r, r + m, 0.f);
      render(l, r, m);
      pos += m;
    }
  }
  void render(float* L, float* R, int n) override {
    const double slideCoef = std::exp(-1.0 / std::max(1.0, slide_ * sr_ * 0.3));
    const double fdec = std::exp(-1.0 / std::max(1.0, decay_ * sr_ * 0.3));
    const double fdecAcc = std::exp(-1.0 / std::max(1.0, accDecay_ * sr_ * 0.3));
    const double atk = 1.0 / (0.003 * sr_), rel = std::exp(-1.0 / (0.008 * sr_));
    const double clickDec = std::exp(-1.0 / (0.002 * sr_));
    exprVoice(vx_, id_);  // K-193
    for (int i = 0; i < n; ++i) {
      if (seqOn_ && playing_) runSequencer(i);
      if (glide_.active())
        glide_.advance(pitch_);
      else
        pitch_ = target_ + (pitch_ - target_) * slideCoef;
      double dt = noteToHz(pitch_ + tuning_) / sr_;
      double x;
      if (blend_ > 0.0005 || pwmDepth_ > 0 || std::fabs(pw_ - 0.5) > 0.001 || vintage_) {
        double saw = osc_.next(Shape::Saw, dt, noise_);
        double sq;
        if (vintage_) {  // square shaped from the saw by an asymmetric transistor-like stage
          sq = std::tanh((saw + 0.25) * 6.0);
          sq = sq - sqDc_.process(sq);
        } else {
          double width = std::clamp(pw_ + pwmDepth_ * std::sin(kTwoPi * pwmPh_), 0.05, 0.95);
          pwmPh_ += pwmRate_ / sr_;
          pwmPh_ -= std::floor(pwmPh_);
          double ph = osc_.phase;
          sq = ph < width ? 1.0 : -1.0;
          sq += polyBlep(ph, dt);
          sq -= polyBlep(std::fmod(ph + 1.0 - width, 1.0), dt);
        }
        double b = blend_ > 0.0005 ? blend_ : (square_ ? 1.0 : 0.0);
        x = saw * (1 - b) + sq * b;
      } else {
        x = osc_.next(square_ ? Shape::Square : Shape::Saw, dt, noise_);
      }
      if (hp_ > 10.5) x -= hpF_.process(x);
      if (click_ > 1e-4) {
        x += click_ * noise_.next();
        click_ *= clickDec;
      }
      if ((ctr_++ & 7) == 0) {
        double env = fenv_ * (1 + acc_ * accent_);
        double kf = keyFollow_ > 0 ? std::pow(2.0, keyFollow_ * (pitch_ - 48.0) / 12.0) : 1.0;
        double fc = std::clamp(cutoff_ * kf * std::pow(2.0, envMod_ * env * 4.5), 30.0, sr_ * 0.45);
        double rs = std::min(0.98, reso_ * (1 + acc_ * accent_ * 0.3));
        f1_.set(sr_, fc, rs * 0.6);
        f2_.set(sr_, fc, rs);
      }
      fenv_ *= acc_ > 0 ? fdecAcc : fdec;
      double y = f2_.process(f1_.process(x));
      amp_ = gate_ ? std::min(1.0, amp_ + atk) : amp_ * rel;
      double d = 1 + drive_ * 6;
      y = std::tanh(y * d) / std::tanh(d);
      if (driveTone_ < 19900) y = toneF_.process(y);
      y *= amp_ * (0.8 + acc_ * accent_ * 0.5) * vol_;
      if (vx_.on) vx_.apply(y);  // K-193
      L[i] += static_cast<float>(y);
      R[i] += static_cast<float>(y);
    }
    blockPos_ += n;
  }

 private:
  struct Held {
    uint32_t id;
    double pitch;
  };
  Held held_[16] = {};
  int heldN_ = 0;
  bool gate_ = false, square_ = false, vintage_ = false, seqOn_ = false, playing_ = false;
  uint32_t id_ = 0;
  VoiceExpr vx_;  // K-193: the sounding note's own pressure and timbre response
  PitchGlide glide_;
  double sr_ = 44100, pitch_ = 48, target_ = 48, fenv_ = 0, acc_ = 0, amp_ = 0, click_ = 0;
  double cutoff_ = 500, reso_ = 0.7, envMod_ = 0.5, decay_ = 0.25, accent_ = 0.6, slide_ = 0.06, drive_ = 0.2, vol_ = 0.7;
  double tuning_ = 0, blend_ = 0, pw_ = 0.5, pwmRate_ = 1, pwmDepth_ = 0, pwmPh_ = 0, hp_ = 10, accDecay_ = 0.25, keyFollow_ = 0;
  double clicks_ = 0, driveTone_ = 20000, accThresh_ = 0.9, shuffle_ = 0, seqGate_ = 0.5, transpose_ = 0;
  double tick0_ = 0, spb_ = 1;
  int64_t blockPos_ = 0;
  long lastStep_ = -1;
  int seqLen_ = 16;
  int seqKey_ = -1;  // K-438: the key of the sequence's sounding note (-1: none)
  std::array<MidiOutEvent, 128> sent_{};
  int sentCount_ = 0;
  int stepNote_[pp::kAcSteps] = {}, stepOct_[pp::kAcSteps] = {}, stepGate_[pp::kAcSteps] = {};
  bool stepAcc_[pp::kAcSteps] = {}, stepSlide_[pp::kAcSteps] = {};
  Osc osc_;
  Noise noise_;
  Svf f1_, f2_;
  OnePole hpF_, toneF_, sqDc_;
  uint32_t ctr_ = 0;
};

// ============================================================ Keys
class KeysGen final : public Generator {
 public:
  bool active() const override {
    for (const auto& v : voices_)
      if (v.on) return true;
    return false;
  }

 protected:
  bool perVoiceExpression() const override { return true; }  // K-193
  void rested(int n) override {  // K-277: the tremolo keeps its phase
    restedLong(n);
  }
  bool canDeferRest() const override { return true; }
  void restedLong(int64_t n) override { tphRest_.advance(tph_, tremRate_ / sr_, n); }
  struct Voice {
    bool on = false, held = false;
    uint32_t id = 0;
    double hz = 440, ph[2] = {0, 0}, mph = 0, bph = 0, amp = 0, modEnv = 0, note = 60;
    float vel = 0;
    uint64_t age = 0;
    OnePole lp[2];
    double panL = 1, panR = 1;
    // Piano models: hammered-string partials as rotating phasors per side
    // (two slightly detuned strings), each with its own decay.
    static constexpr int kPartials = 14;
    double re[2][kPartials] = {}, im[2][kPartials] = {}, cr[2][kPartials] = {}, ci[2][kPartials] = {};
    double pa[kPartials] = {}, pdec[kPartials] = {}, prel = 1;
    int parts = 0;
    double knock = 0, knockDec = 0, knockLp = 0;
    uint32_t seed = 1;
    uint32_t ticks = 0;  // samples rendered (piano renormalisation grid)
    // K-144: glides (slide notes, porta, bend lines): the gliding pitch, retuned every 32 samples.
    PitchGlide slide;
    double gnote = 60, hz0 = 440;
    double w0[2][kPartials] = {};  // piano partials' phase steps at the started pitch
    uint32_t gtick = 0;
    VoiceExpr vx;  // K-193: the note's own pressure and timbre response
  };
  // K-144: the voice at its gliding pitch (tine increments come from v.hz; piano phasors rotate faster).
  void retune(Voice& v, double& dL, double& dR) const {
    v.slide.advance(v.gnote, 32);
    const double ratio = std::pow(2.0, (v.gnote - v.note) / 12.0);
    v.hz = v.hz0 * ratio;
    dL = v.hz * std::pow(2.0, -detune_ / 1200.0) / sr_, dR = v.hz * std::pow(2.0, detune_ / 1200.0) / sr_;
    for (int p = 0; p < v.parts; ++p)
      for (int sd = 0; sd < 2; ++sd) {
        const double w = std::min(kPi, v.w0[sd][p] * ratio);
        v.cr[sd][p] = std::cos(w), v.ci[sd][p] = std::sin(w);
      }
  }
  static bool pianoModel(int m) { return m >= 4; }
  // Starts the partials of a piano voice (model 4 grand, 5 upright).
  void startPiano(Voice& v) const {
    const bool upright = model_ == 5;
    const double f0 = v.hz;
    const double hard = std::clamp(hard_ + velHard_ * (v.vel - 0.5) + (upright ? 0.15 : 0.0), 0.0, 1.0);
    // Inharmonicity grows towards the treble; brighter hammers excite higher partials.
    const double B = (upright ? 0.0004 : 0.00025) * std::pow(2.0, (v.note - 60.0) / 18.0);
    const double tilt = 2.2 - 1.6 * hard * (0.5 + 0.5 * v.vel);
    const double strike = upright ? 0.14 : 0.12;  // hammer position along the string (comb notches)
    const double pitchScale = std::pow(2.0, -(v.note - 60.0) / 24.0);
    v.parts = 0;
    double norm = 0;
    for (int n = 1; n <= Voice::kPartials; ++n) {
      double fn = n * f0 * std::sqrt(1.0 + B * n * n);
      if (fn > sr_ * 0.45) break;
      const int i = n - 1;
      double a = std::pow(static_cast<double>(n), -tilt) * std::fabs(std::sin(kPi * n * strike)) + 1e-4;
      v.pa[i] = a;
      norm += a;
      double tau = decay_ * pitchScale * (upright ? 0.7 : 1.0) / (1.0 + 0.45 * (n - 1));
      v.pdec[i] = std::exp(-1.0 / std::max(1.0, tau * sr_ * 0.25));
      for (int sd = 0; sd < 2; ++sd) {
        double cents = (sd == 0 ? -1.0 : 1.0) * detune_ * 0.5;
        double w = kTwoPi * fn * std::pow(2.0, cents / 1200.0) / sr_;
        v.w0[sd][i] = w;
        v.cr[sd][i] = std::cos(w), v.ci[sd][i] = std::sin(w);
        v.re[sd][i] = 0, v.im[sd][i] = 1;  // start at sin phase 0 (no click)
      }
      v.parts = n;
    }
    for (int i = 0; i < v.parts; ++i) v.pa[i] /= std::max(1e-6, norm) * 0.85;
    v.prel = std::exp(-1.0 / std::max(1.0, release_ * sr_ * 0.25));
    v.knock = 0.25 * hard * v.vel;
    v.knockDec = std::exp(-1.0 / (0.006 * sr_));
    v.knockLp = 0;
  }
  void configure(const PluginState& s, const ChannelAux&, const ProcessContext& ctx) override {
    using namespace pp;
    sr_ = ctx.sampleRate;
    decay_ = param(s, KyDecay, 3.5f);
    release_ = param(s, KyRelease, 0.25f);
    hard_ = param(s, KyHardness, 0.45f);
    trem_ = param(s, KyTremDepth, 0.15f);
    tremRate_ = param(s, KyTremRate, 4.5f);
    stereo_ = param(s, KyStereo, 0.5f);
    detune_ = param(s, KyDetune, 4);
    drive_ = param(s, KyDrive, 0.1f);
    velSens_ = param(s, KyVelocity, 0.7f);
    vol_ = param(s, KyVolume, 0.7f);
    velHard_ = param(s, KyVelHardness), velMuffle_ = param(s, KyVelMuffle), tune_ = param(s, KyTune), stretch_ = param(s, KyStretch);
    autoPan_ = param(s, KyModMode) >= 0.5f;
    model_ = std::clamp(static_cast<int>(param(s, KyModel) + 0.5f), 0, 5);
    velCurve_ = std::clamp(static_cast<int>(param(s, KyVelCurve) + 0.5f), 0, 2);
    keyPan_ = param(s, KyKeyPan);
    muffle_ = param(s, KyMuffle, 9000);
    if (sr_ != lastSr_ || muffle_ != lastMuffle_ || param(s, KyTreble) != lastTreble_) {
      lastSr_ = sr_;
      lastMuffle_ = static_cast<float>(muffle_);
      lastTreble_ = param(s, KyTreble);
      for (int c = 0; c < 2; ++c) {
        lp_[c].set(Biquad::LowPass, sr_, lastMuffle_, 0.707, 0);
        shelf_[c].set(Biquad::HighShelf, sr_, 3000, 0.707, lastTreble_);
      }
    }
  }
  void onNoteOn(uint32_t id, double pitch, float vel) override {
    Voice* pick = nullptr;
    for (auto& v : voices_)
      if (!v.on) {
        pick = &v;
        break;
      }
    if (!pick)
      for (auto& v : voices_)
        if (!pick || v.age < pick->age) pick = &v;
    Voice& v = *pick;
    v = Voice{};
    v.on = v.held = true;
    v.id = id;
    v.note = v.gnote = pitch;
    v.hz = v.hz0 = noteToHz(pitch + tune_ / 100.0 + stretch_ / 100.0 * (pitch - 60.0) / 12.0);
    if (velCurve_ == 1) vel = std::sqrt(vel);
    if (velCurve_ == 2) vel = vel * vel;
    v.vel = vel;
    v.age = ++clock_;
    v.amp = 1;
    v.modEnv = 1;
    if (velMuffle_ > 0) {
      double fc = std::min(sr_ * 0.45, muffle_ * std::pow(2.0, velMuffle_ * vel * 4.0));
      v.lp[0].setFreq(sr_, fc);
      v.lp[1].a = v.lp[0].a;
    }
    panGains(std::clamp(keyPan_ * (pitch - 60.0) / 30.0, -1.0, 1.0), v.panL, v.panR);
    v.seed = id * 2654435761u + 7u;
    if (pianoModel(model_)) startPiano(v);
  }
  bool supportsGlide() const override { return true; }
  void onGlide(uint32_t id, double pitch, double seconds) override {
    for (auto& v : voices_)
      if (v.on && v.id == id) v.slide.start(v.gnote, pitch, seconds, sr_), v.gtick = 0;
  }
  void onNoteOff(uint32_t id) override {
    for (auto& v : voices_)
      if (v.on && v.held && v.id == id) v.held = false;
  }
  void onAllOff() override {
    for (auto& v : voices_) v.held = false;
  }
  void onKill() override {
    for (auto& v : voices_) v = Voice{};
  }
  void render(float* L, float* R, int n) override {
    tphRest_.flush(tph_);
    // Model: modulator ratio, bell partial ratio and bell weight.
    static const double modRatio[4] = {1.0, 2.0, 1.0, 1.0}, bellRatio[4] = {14.0, 7.0, 19.0, 14.0}, bellAmt[4] = {0.25, 0.1, 0.45, 0.05};
    static const double hardScale[4] = {1.0, 0.8, 1.35, 0.55};
    const int mdl = std::min(model_, 3);  // tine models (voices started before a model change)
    if (n > 1024) {  // the mix buffers hold 1024 frames
      render(L, R, 1024);
      render(L + 1024, R + 1024, n - 1024);
      return;
    }
    for (int i = 0; i < n; ++i) bufL_[static_cast<size_t>(i)] = bufR_[static_cast<size_t>(i)] = 0;
    for (auto& v : voices_) {
      if (!v.on) continue;
      exprVoice(v.vx, v.id);  // K-193
      if (v.parts > 0) {  // piano model
        const double velG = 1 - velSens_ + velSens_ * v.vel;
        double unusedL = 0, unusedR = 0;
        for (int i = 0; i < n; ++i) {
          if (v.slide.active() && (v.gtick++ & 31u) == 0) retune(v, unusedL, unusedR);
          double l = 0, r = 0, peak = 0;
          for (int p = 0; p < v.parts; ++p) {
            for (int sd = 0; sd < 2; ++sd) {  // rotate the phasor (recursive sine)
              double nr = v.re[sd][p] * v.cr[sd][p] - v.im[sd][p] * v.ci[sd][p];
              double ni = v.re[sd][p] * v.ci[sd][p] + v.im[sd][p] * v.cr[sd][p];
              v.re[sd][p] = nr, v.im[sd][p] = ni;
            }
            l += v.re[0][p] * v.pa[p];
            r += v.re[1][p] * v.pa[p];
            v.pa[p] *= v.held ? v.pdec[p] : v.prel * v.pdec[p];
            peak = std::max(peak, v.pa[p]);
          }
          if (v.knock > 1e-5) {  // hammer knock: short low-passed noise burst
            v.seed = v.seed * 1664525u + 1013904223u;
            double nz = (static_cast<double>(v.seed >> 9) / 4194304.0 - 1.0) * v.knock;
            v.knockLp += (nz - v.knockLp) * 0.35;
            l += v.knockLp, r += v.knockLp;
            v.knock *= v.knockDec;
          }
          double g = velG * 0.9;
          l *= g * v.panL, r *= g * v.panR;
          if (velMuffle_ > 0) l = v.lp[0].process(l), r = v.lp[1].process(r);
          if (v.vx.on) v.vx.apply(l, r);  // K-193
          bufL_[static_cast<size_t>(i)] += static_cast<float>(l);
          bufR_[static_cast<size_t>(i)] += static_cast<float>(r);
          // Every 256 samples of the voice's life (not per block, J-30):
          // end check, and renormalise the phasors (keeps the recursive sines stable).
          if ((++v.ticks & 255u) == 0) {
            if (peak < 1e-4 && v.knock < 1e-5) {
              v.on = false;
              break;
            }
            for (int p = 0; p < v.parts; ++p)
              for (int sd = 0; sd < 2; ++sd) {
                double m = std::sqrt(v.re[sd][p] * v.re[sd][p] + v.im[sd][p] * v.im[sd][p]);
                if (m > 0) v.re[sd][p] /= m, v.im[sd][p] /= m;
              }
          }
        }
        continue;
      }
      double pitchScale = std::pow(2.0, -(12.0 * std::log2(v.hz / 261.6)) / 24.0);  // higher keys decay faster
      double dec = std::exp(-1.0 / std::max(1.0, decay_ * pitchScale * sr_ * 0.25));
      double rel = std::exp(-1.0 / std::max(1.0, release_ * sr_ * 0.25));
      double modDec = std::exp(-1.0 / std::max(1.0, 0.25 * sr_ * 0.25));
      double velG = 1 - velSens_ + velSens_ * v.vel;
      double hard = std::clamp(hard_ * hardScale[mdl] + velHard_ * (v.vel - 0.5), 0.0, 2.0);
      double index = hard * (0.4 + 1.6 * v.vel);
      double dL = v.hz * std::pow(2.0, -detune_ / 1200.0) / sr_, dR = v.hz * std::pow(2.0, detune_ / 1200.0) / sr_;
      for (int i = 0; i < n; ++i) {
        if (v.slide.active() && (v.gtick++ & 31u) == 0) retune(v, dL, dR);
        double mod = std::sin(kTwoPi * v.mph) * index * v.modEnv + std::sin(kTwoPi * v.bph) * index * bellAmt[mdl] * v.modEnv * v.modEnv;
        double l = std::sin(kTwoPi * v.ph[0] + mod), r = std::sin(kTwoPi * v.ph[1] + mod);
        double a = v.amp * velG;
        l *= a * v.panL, r *= a * v.panR;
        if (velMuffle_ > 0) l = v.lp[0].process(l), r = v.lp[1].process(r);
        if (v.vx.on) v.vx.apply(l, r);  // K-193
        bufL_[static_cast<size_t>(i)] += static_cast<float>(l);
        bufR_[static_cast<size_t>(i)] += static_cast<float>(r);
        v.ph[0] += dL;
        v.ph[1] += dR;
        v.mph += v.hz * modRatio[mdl] / sr_;
        v.bph += v.hz * bellRatio[mdl] / sr_;
        v.ph[0] -= std::floor(v.ph[0]);
        v.ph[1] -= std::floor(v.ph[1]);
        v.mph -= std::floor(v.mph);
        v.bph -= std::floor(v.bph);
        v.amp *= v.held ? dec : rel;
        v.modEnv *= modDec;
        if (v.amp < 1e-4) {  // ends on its own clock, not at a block end (J-30)
          v.on = false;
          break;
        }
      }
    }
    for (int i = 0; i < n; ++i) {
      double t = std::sin(kTwoPi * tph_);
      tph_ += tremRate_ / sr_;
      tph_ -= std::floor(tph_);
      double gl, gr;
      if (autoPan_) {  // auto-pan: move the image between the sides
        panGains(t * trem_, gl, gr);
      } else {
        gl = 1 - trem_ * (0.5 + 0.5 * t * stereo_ + 0.5 * (1 - stereo_)), gr = 1 - trem_ * (0.5 - 0.5 * t * stereo_ + 0.5 * (1 - stereo_));
      }
      double l = bufL_[static_cast<size_t>(i)], r = bufR_[static_cast<size_t>(i)];
      double m = (l + r) * 0.5;
      l = m + (l - m) * stereo_;
      r = m + (r - m) * stereo_;
      l = shelf_[0].process(lp_[0].process(l));
      r = shelf_[1].process(lp_[1].process(r));
      double d = 1 + drive_ * 5;
      l = std::tanh(l * 0.5 * d) / std::tanh(d * 0.5);
      r = std::tanh(r * 0.5 * d) / std::tanh(d * 0.5);
      L[i] += static_cast<float>(l * gl * vol_ * 0.6);
      R[i] += static_cast<float>(r * gr * vol_ * 0.6);
    }
  }

 private:
  std::array<Voice, 24> voices_{};
  std::array<float, 1024> bufL_{}, bufR_{};
  Biquad lp_[2], shelf_[2];
  double sr_ = 44100, lastSr_ = 0, tph_ = 0, muffle_ = 9000;
  RestPhase tphRest_;
  float lastMuffle_ = -1, lastTreble_ = -99;
  double decay_ = 3.5, release_ = 0.25, hard_ = 0.45, trem_ = 0.15, tremRate_ = 4.5, stereo_ = 0.5, detune_ = 4, drive_ = 0.1, velSens_ = 0.7, vol_ = 0.7;
  double velHard_ = 0, velMuffle_ = 0, tune_ = 0, stretch_ = 0, keyPan_ = 0;
  bool autoPan_ = false;
  int model_ = 0, velCurve_ = 0;
  uint64_t clock_ = 0;
};

// ============================================================ Slicer
class SlicerGen final : public Generator {
 public:
  SlicerGen() { sxe_.setActivity(&ra_); }
  ~SlicerGen() override {
    delete pending_.exchange(nullptr);
    delete retired_.exchange(nullptr);
    delete active_;
  }
  SlicerGen(const SlicerGen&) = delete;
  SlicerGen& operator=(const SlicerGen&) = delete;
  // K-239: Fit to tempo with Keep pitch: one stretch voice per note slot (engine/TimeStretch, the
  // one stretch every pitch-keeping path uses), built here on the UI thread and handed over.
  void prepareHost(const PluginState& s, double sampleRate) override {
    delete retired_.exchange(nullptr, std::memory_order_acq_rel);
    if (!keepsPitch(s)) return;  // the pool (if any) stays until it is needed again
    const SamplePtr smp = sampleCache().get(kerfmarks::pathOf(s.data));
    const double srcRate = smp ? smp->sampleRate : 0.0;
    if (uiPool_ && sampleRate == uiRate_ && srcRate == uiSrcRate_) return;
    auto* pool = new StretchPool;
    pool->rate = sampleRate;
    pool->voices.resize(voices_.size());
    for (auto& v : pool->voices) {
      v = std::make_unique<stretch::Voice>();
      v->prepare(2, sampleRate, 8.0, 8.0, false, stretch::Engine::Stretch, 0.0, srcRate);
    }
    delete pending_.exchange(pool, std::memory_order_acq_rel);
    uiPool_ = true, uiRate_ = sampleRate, uiSrcRate_ = srcRate;
  }
  static bool keepsPitch(const PluginState& s) {
    using namespace pp;
    return param(s, SlFitTempo) >= 0.5f && param(s, SlFitKeepPitch) >= 0.5f && param(s, SlEngine, 0) < 0.5f;
  }
  const RegionActivity* regionActivity() const override { return &ra_; }  // J-186
  const GrainActivity* grainActivity() const override { return &ga_; }
  bool active() const override {
    if (sx_) return sxe_.active();
    for (const auto& v : voices_)
      if (v.on) return true;
    return false;
  }
  bool handlesNotePan() const override { return sx_; }

 protected:
  // K-193: the slice voices respond per note; the region engine keeps the channel-wide response.
  bool perVoiceExpression() const override { return !sx_; }
  struct Voice {
    struct Grain {
      bool on = false;
      double pos = 0, rate = 1, t = 0, len = 1;
      float gl = 1, gr = 1;
    };
    bool on = false, held = false;
    uint32_t id = 0;
    int slice = 0, cut = 0;
    double pos = 0, end = 0, start = 0, rate = 1;
    double notePitch = 60, baseRate = 1, semi = 0, semiTo = 0, semiStep = 0;  // K-144: a slide off the played pitch
    int64_t semiLeft = 0;
    float vel = 0, gl = 1, gr = 1, fade = 1, fadeStep = 0;
    // K-217: what the control blocks start from: the slice's own gain (with velocity on the
    // level), pan, cutoff (octaves) and resonance offsets, the note's mod X / Y, and the
    // modulation's pitch factor on the read rate.
    double gain0 = 1, pan0 = 0, cutOct0 = 0, reso0 = 0, nmx = 0, nmy = 0, modRate = 1;
    int ctlLeft = 0;  // samples to the next control block
    int envSet = 0;                          // K-217: the slice's envelope set
    double lfoPh = 0;                        // K-217: the note's LFO phase (cycles) and age (samples)
    int64_t lfoAge = 0;
    std::array<Adsr, pp::SlEnvKinds> menv;   // pan / pitch / filter envelopes (control rate)
    bool reverse = false;
    int64_t delayLeft = 0;  // region start delay (samples)
    Adsr env;
    Svf filt[2];
    VoiceExpr vx;  // K-193: the note's own pressure and timbre response
    // K-239: the stretch voice (index into the pool, -1: read at the rate as before), its source
    // cursor and direction, the read rate's part that is the tempo fit (taken out of the pitch),
    // the slice's speed, and its last rendered frames.
    int sv = -1;
    int64_t si = 0;
    int sdir = 1;
    double fitPart = 1, sliceSpeed = 1;
    float sb[2][16] = {};
    int sbPos = 16;
    // Granular cloud: grains scattered around a scan head moving through the slice.
    static constexpr int kGrains = 20;
    std::array<Grain, kGrains> grains{};
    double gScan = 0, gSpawn = 0, gLen = 2048, gAmount = 6, gSpeed = 1, gSpread = 0.2, gPan = 0.5;
    int gDir = 1;
    bool gDrain = false;
    Noise grng;
  };
  void configure(const PluginState& s, const ChannelAux& aux, const ProcessContext& ctx) override {
    using namespace pp;
    // J-41: Slicex region engine.
    sx_ = param(s, SlEngine, 0) >= 0.5f && param(s, SlEngine, 0) < SlEngineProcessed - 0.5f && dynamic_cast<const slicex::Aux*>(aux.custom.get()) != nullptr;
    proc_ = param(s, SlEngine, 0) >= SlEngineProcessed - 0.5f;  // J-41: processed slices (aux sample + starts)
    if (sx_) {
      sxe_.configure(s, aux, ctx);
      return;
    }
    sr_ = ctx.sampleRate;
    aux_ = &aux;
    state_ = &s;
    base_ = static_cast<int>(param(s, SlBaseNote, 60) + 0.5f);
    pitch_ = param(s, SlPitch) + param(s, SlFine) / 100.0;
    reverse_ = param(s, SlReverse) >= 0.5f;
    vol_ = param(s, SlVolume, 0.8f);
    playToEnd_ = param(s, SlPlayToEnd) >= 0.5f;
    hold_ = param(s, SlHold) >= 0.5f;
    mono_ = param(s, SlMono) >= 0.5f;
    fadeIn_ = param(s, SlFadeIn), fadeOut_ = param(s, SlFadeOut);
    declick_ = param(s, SlDeclick, 1) >= 0.5f;
    ftype_ = std::clamp(static_cast<int>(param(s, SlFilterType) + 0.5f), 0, 3);
    cutoff_ = param(s, SlCutoff, 20000), reso_ = param(s, SlReso);
    panGains(param(s, SlPan), panL_, panR_);
    velAmt_ = param(s, SlVelocity, 1);
    chromatic_ = static_cast<int>(std::lround(param(s, SlChromatic, -1)));
    modX_ = param(s, SlModX, 0.5f), modY_ = param(s, SlModY, 0.5f);
    auto dest = [&](int pid, int def) { return std::clamp(static_cast<int>(std::lround(param(s, pid, static_cast<float>(def)))), 0, SlDestCount - 1); };
    xDest_ = dest(SlModXDest, SlDestCutoff), yDest_ = dest(SlModYDest, SlDestReso), velDest_ = dest(SlVelDest, SlDestLevel);
    xAmt_ = param(s, SlModXAmt, 1), yAmt_ = param(s, SlModYAmt, 1);
    speed_ = 1.0;
    SamplePtr smp = aux.sample();
    if (smp && param(s, SlFitTempo) >= 0.5f && smp->seconds() > 0) {
      double loopSec = param(s, SlLoopBeats, 4) * 60.0 / std::max(20.0, ctx.tempo);
      speed_ = smp->seconds() / loopSec;
    }
    // K-239 / K-431: atomically claim pending_ with exchange() to prevent UAF on UI pool swap.
    keepPitch_ = !proc_ && keepsPitch(s);
    granOn_ = param(s, SlGranOn, 0) >= 0.5f;
    granSizeMs_ = std::clamp(static_cast<int>(std::lround(param(s, SlGranSize, 80))), 5, 500);
    granAmount_ = std::clamp(static_cast<double>(param(s, SlGranAmount, 6)), 1.0, 16.0);
    granSpeed_ = std::clamp(static_cast<double>(param(s, SlGranSpeed, 1)), 0.1, 4.0);
    loopMode_ = std::clamp(static_cast<int>(std::lround(param(s, SlLoopMode, 0))), 0, 2);
    // K-186: the LFO grain routes (SlLfoGranSize/Amount/Speed/Spread/Pan).
    lfoGranSize_ = param(s, SlLfoGranSize);
    lfoGranAmount_ = param(s, SlLfoGranAmount);
    lfoGranSpeed_ = param(s, SlLfoGranSpeed);
    lfoGranSpread_ = param(s, SlLfoGranSpread);
    lfoGranPan_ = param(s, SlLfoGranPan);
    for (auto& v : voices_) {  // the granular cloud's per-voice defaults (SlGranSpread / SlGranPan)
      v.gSpread = std::clamp(static_cast<double>(param(s, SlGranSpread, 0.2f)), 0.0, 1.0);
      v.gPan = std::clamp(static_cast<double>(param(s, SlGranPan, 0.5f)), 0.0, 1.0);
      v.gLen = std::max(32, static_cast<int>(sr_ * static_cast<double>(granSizeMs_) / 1000.0));
      v.gAmount = granAmount_;
      v.gSpeed = granSpeed_;
      v.gScan = 0;
      v.gDir = loopMode_ == 2 ? -1 : 1;
      v.gDrain = false;
      for (auto& gr : v.grains) gr.on = false;
    }
    if (loopMode_ != 0)
      for (auto& v : voices_) v.sv = -1;  // looping reads directly (boundary wrap/reverse)
    if (!active_ || retired_.load(std::memory_order_acquire) == nullptr) {
      if (StretchPool* p = pending_.exchange(nullptr, std::memory_order_acq_rel)) {
        StretchPool* old = active_;
        active_ = p;
        for (auto& v : voices_) v.sv = -1;  // sounding voices go on reading at their rate
        if (old) retired_.store(old, std::memory_order_release);
      }
    }
    // Slice starts: manual markers or the prepared automatic slices.
    nSlices_ = 0;
    if (proc_) {
      for (size_t k = 0; k < aux.slices.size() && nSlices_ < kMaxSlices; ++k) starts_[nSlices_++] = aux.slices[k];
      // J-219: the slices' places in the file (shares, sorted as the processed copy orders them).
      nProcFrac_ = 0;
      for (int k = 0; k < kMaxSlices; ++k) {
        const float m = param(s, slMarker(k), -1);
        if (m >= 0 && m < 1) procFrac_[nProcFrac_++] = m;
      }
      std::sort(procFrac_, procFrac_ + nProcFrac_);
      nProcFrac_ = static_cast<int>(std::unique(procFrac_, procFrac_ + nProcFrac_) - procFrac_);
    } else if (static_cast<int>(param(s, SlMode) + 0.5f) == SlModeManual && smp) {
      for (int k = 0; k < kMaxSlices; ++k) {
        float m = param(s, slMarker(k), -1);
        if (m >= 0) starts_[nSlices_++] = std::llround(static_cast<double>(m) * static_cast<double>(smp->frames()));  // J-166: nearest frame
      }
      std::sort(starts_, starts_ + nSlices_);
    } else {
      for (size_t k = 0; k < aux.slices.size() && nSlices_ < kMaxSlices; ++k) starts_[nSlices_++] = aux.slices[k];
    }
    // K-217: slice layers (classic engine): A's cuts above; B's from its own markers, else A's.
    nA_ = nSlices_;
    std::copy(starts_, starts_ + nSlices_, startsA_);
    nB_ = 0;
    if (!proc_ && smp) {
      for (int k = 0; k < kMaxSlices; ++k) {
        const float m = param(s, layerPid(1, slMarker(k)), -1);
        if (m >= 0) startsB_[nB_++] = std::llround(static_cast<double>(m) * static_cast<double>(smp->frames()));
      }
      std::sort(startsB_, startsB_ + nB_);
    }
    const int layerParam = std::clamp(static_cast<int>(std::lround(param(s, SlLayer))), 0, 1);
    if (layerParam != layerParam_) layerParam_ = layerParam, layer_ = layerParam;  // a key switch holds until the parameter moves
    if (proc_) layer_ = 0;
    layerKey_ = proc_ ? -1 : static_cast<int>(std::lround(param(s, SlLayerKey, -1)));
    selectLayer();
    // K-217: the envelope sets (volume per sample; pan / pitch / filter every control block).
    for (int e = 0; e < kEnvSets; ++e) {
      EnvSet& es = sets_[static_cast<size_t>(e)];
      es.a = std::max(declick_ ? 0.001 : 0.0, static_cast<double>(param(s, slVolEnv(e, SlEnvA), 0.001f)));
      es.d = param(s, slVolEnv(e, SlEnvD), 0.5f), es.s = param(s, slVolEnv(e, SlEnvS), 1);
      es.r = std::max(declick_ ? 0.002 : 0.0, static_cast<double>(param(s, slVolEnv(e, SlEnvR), 0.01f)));
      for (int k = 0; k < SlEnvKinds; ++k) {
        auto& m = es.mod[static_cast<size_t>(k)];
        m.a = param(s, slModEnv(e, k, SlEnvA), 0.01f), m.d = param(s, slModEnv(e, k, SlEnvD), 0.3f);
        m.s = param(s, slModEnv(e, k, SlEnvS), 0), m.r = param(s, slModEnv(e, k, SlEnvR), 0.3f);
        m.amt = param(s, slModEnv(e, k, SlEnvAmt), 0);
      }
    }
    for (auto& v : voices_) applySet(v);
    lfoShape_ = std::clamp(static_cast<int>(std::lround(param(s, SlLfoShape))), 0, SlLfoShapeCount - 1);
    const int sync = std::clamp(static_cast<int>(std::lround(param(s, SlLfoSync))), 0, 8);
    lfoRate_ = sync > 0 ? std::max(20.0, ctx.tempo) / 60.0 / kLfoSyncBeats[sync] : static_cast<double>(param(s, SlLfoRate, 4));
    lfoDelay_ = param(s, SlLfoDelay) * sr_, lfoRetrig_ = param(s, SlLfoRetrig, 1) >= 0.5f;
    lfoVol_ = param(s, SlLfoVol), lfoPan_ = param(s, SlLfoPan), lfoPitch_ = param(s, SlLfoPitch), lfoCut_ = param(s, SlLfoCut);
  }
  void onNoteOnEx(uint32_t id, double pitch, float vel, const NoteProps& np) override {
    if (sx_) {
      sxe_.noteOn(id, pitch, vel, np);
      return;
    }
    noteModX_ = np.modX - 0.5, noteModY_ = np.modY - 0.5;
    detune_ = np.detune;
    onNoteOn(id, pitch, vel);
    noteModX_ = noteModY_ = 0;
    detune_ = 0;
  }
  void onNoteOn(uint32_t id, double pitch, float vel) override {
    using namespace pp;
    if (sx_) {
      sxe_.noteOn(id, pitch, vel, NoteProps{});
      return;
    }
    if (layerSwitch(pitch)) return;
    startVoice(id, pitch, vel);
  }
  // K-217: the playing layer's cuts (B without markers of its own cuts where A does).
  void selectLayer() {
    if (layer_ == 1 && nB_ > 0) {
      nSlices_ = nB_;
      std::copy(startsB_, startsB_ + nB_, starts_);
    } else {
      nSlices_ = nA_;
      std::copy(startsA_, startsA_ + nA_, starts_);
    }
  }
  // K-217: a layer switch key (the key: layer A, the key above: B) switches and does not sound.
  bool layerSwitch(double pitch) {
    if (layerKey_ < 0) return false;
    const int note = static_cast<int>(std::lround(pitch - detune_));
    if (note != layerKey_ && note != layerKey_ + 1) return false;
    layer_ = note - layerKey_;
    selectLayer();
    return true;
  }
  // The playing layer's copy of a per-slice parameter.
  int lp(int pid) const { return layer_ == 1 ? pp::layerPid(1, pid) : pid; }
  // The slice a pitch plays (-1: none) and the semitones it is tuned by.
  int sliceFor(double pitch, double& semis) const {
    using namespace pp;
    const PluginState& s = *state_;
    const int note = static_cast<int>(std::lround(pitch - detune_));  // J-180: the written key (fine / channel pitch tune the slice)
    int k = -1;
    for (int j = 0; j < nSlices_ && k < 0; ++j)  // regions assigned to a key
      if (static_cast<int>(std::lround(param(s, lp(slParam2(j, SliceKey)), -1))) == note) k = j;
    semis = 0;
    if (k < 0) {
      k = note - base_;
      if (chromatic_ >= 0 && chromatic_ < nSlices_) {  // one slice played across the keyboard
        semis = k;
        k = chromatic_;
      }
    }
    if (k < 0 || k >= nSlices_ || param(s, lp(slParam(k, SliceMute))) >= 0.5f) return -1;
    semis += pitch - note;  // J-74: the note's fine pitch (the rest after the key) still tunes the slice
    return k;
  }
  Voice* startVoice(uint32_t id, double pitch, float vel) {
    using namespace pp;
    SamplePtr smp = aux_ ? aux_->sample() : nullptr;
    if (!smp || nSlices_ == 0) return nullptr;
    const PluginState& s = *state_;
    double semis = 0;
    const int k = sliceFor(pitch, semis);
    if (k < 0) return nullptr;
    const int cut = static_cast<int>(std::lround(param(s, lp(slParam2(k, SliceCut)))));
    for (auto& v : voices_)
      if (v.on && (mono_ || (cut > 0 && v.cut == cut))) v.fadeStep = static_cast<float>(1.0 / std::max(1.0, 0.003 * sr_));
    Voice* pick = &voices_[next_++ % voices_.size()];
    for (auto& v : voices_)
      if (!v.on) {
        pick = &v;
        break;
      }
    Voice& v = *pick;
    v.on = v.held = true;
    v.id = id;
    v.vel = vel;
    v.slice = k;
    v.cut = cut;
    v.fade = 1, v.fadeStep = 0;
    v.delayLeft = static_cast<int64_t>(param(s, lp(slParam2(k, SliceDelay))) * sr_);
    double sliceStart = static_cast<double>(starts_[k]);
    double sliceEnd = !playToEnd_ && k + 1 < nSlices_ ? static_cast<double>(starts_[k + 1]) : static_cast<double>(smp->frames() - 1);
    const double endPos = param(s, lp(slParam2(k, SliceEnd)), -1);
    if (endPos >= 0 && !playToEnd_) sliceEnd = std::clamp(endPos * static_cast<double>(smp->frames()), std::min(sliceStart + 1, static_cast<double>(smp->frames() - 1)), static_cast<double>(smp->frames() - 1));
    v.nmx = noteModX_, v.nmy = noteModY_, v.vel = vel;
    Mods m0;
    mods(v, m0);
    double startShare = param(s, lp(slParam(k, SliceStart)));
    if (m0.start != 0) startShare = std::clamp(startShare + m0.start, 0.0, 0.98);  // K-217: a source on the start point
    v.start = sliceStart + startShare * (sliceEnd - sliceStart);
    v.end = sliceEnd;
    v.reverse = reverse_ != (!proc_ && param(s, lp(slParam(k, SliceReverse))) >= 0.5f);  // (processed: reversed offline)
    v.pos = v.reverse ? v.end - 1 : v.start;
    v.rate = std::pow(2.0, (pitch_ + semis + param(s, lp(slParam(k, SlicePitch)))) / 12.0) * smp->sampleRate / sr_ * speed_;
    const double sliceSpeed = param(s, lp(slParam3(k, SliceSpeed)), 1);  // K-217
    if (sliceSpeed != 1) v.rate *= std::clamp(sliceSpeed, 0.25, 4.0);
    v.notePitch = pitch, v.baseRate = v.rate, v.semi = 0, v.semiLeft = 0;
    // K-239: with Keep pitch the tempo fit goes to the stretch's time, the rest stays the pitch.
    v.sv = -1;
    v.sliceSpeed = sliceSpeed != 1 ? std::clamp(sliceSpeed, 0.25, 4.0) : 1.0;
    v.fitPart = smp->sampleRate / sr_ * speed_;
    // the granular cloud's per-voice defaults
    v.gScan = 0;
    v.gDir = loopMode_ == 2 ? -1 : 1;
    v.gLen = std::max(32, static_cast<int>(sr_ * static_cast<double>(granSizeMs_) / 1000.0));
    v.gAmount = granAmount_;
    v.gSpeed = granSpeed_;
    for (auto& gr : v.grains) gr.on = false;
    const auto slot = static_cast<size_t>(&v - voices_.data());
    if (!granOn_ && loopMode_ == 0 && keepPitch_ && active_ && active_->rate == sr_ && slot < active_->voices.size()) {
      v.sv = static_cast<int>(slot);
      v.si = static_cast<int64_t>(std::llround(v.pos));
      v.sdir = v.reverse ? -1 : 1;
      v.sbPos = 16;
      ReadCtx rc{smp.get(), &v, false, 2048, 1024};
      active_->voices[slot]->start(&SlicerGen::readSlice, &rc, stretchSpeed(v), stretchPitch(v, 1.0));
    }
    if (tap::active() && !proc_ && smp->sampleRate > 0) {  // K-321: Track Receipt: a resampled slice (pitch follows speed)
      if (v.sv >= 0) {  // K-239: the stretch: its pitch, its speed
        tap::pitch(smp.get(), 12.0 * std::log2(stretchPitch(v, 1.0)), stretchSpeed(v) * sr_ / smp->sampleRate);
      } else {
        const double ratio = v.rate * sr_ / smp->sampleRate;
        if (ratio > 0) tap::pitch(smp.get(), 12.0 * std::log2(ratio), ratio);
      }
    }
    v.gain0 = dbToGain(param(s, lp(slParam(k, SliceGain))));
    if (velDest_ == SlDestLevel) v.gain0 *= 1 - velAmt_ + velAmt_ * vel;
    v.pan0 = param(s, lp(slParam(k, SlicePan)));
    v.cutOct0 = param(s, lp(slParam(k, SliceCutoff))) * 5.0, v.reso0 = param(s, lp(slParam2(k, SliceReso))) * 0.5;
    v.filt[0].reset(), v.filt[1].reset();
    v.envSet = std::clamp(static_cast<int>(std::lround(param(s, lp(slParam3(k, SliceEnvSet))))), 0, kEnvSets - 1);
    applySet(v);
    for (auto& e : v.menv) e.level = 0, e.gate(true);
    v.lfoPh = lfoRetrig_ ? 0.0 : lfoPhase_, v.lfoAge = 0;
    control(v, m0);
    v.env.level = 0;
    v.env.gate(true);
    ra_.started(static_cast<int>(&v - voices_.data()), k);  // J-186
    return &v;
  }
  // K-144: a slide plays the slice faster or slower by its interval from the played pitch.
  bool supportsGlide() const override { return !sx_; }
  // K-217: a slide to a key that plays another slice moves on to that slice: it starts there
  // at the pitch sounding now and glides to its own, while the old slice fades out.
  void onGlide(uint32_t id, double pitch, double seconds) override {
    if (sx_) return;
    const int64_t len = std::max<int64_t>(1, static_cast<int64_t>(seconds * sr_));
    for (size_t i = 0; i < voices_.size(); ++i) {
      Voice& v = voices_[i];
      if (!v.on || v.id != id) continue;
      double semis = 0;
      const int k = state_ ? sliceFor(pitch, semis) : -1;
      if (k >= 0 && k != v.slice && v.held) {
        const double from = v.notePitch + v.semi;  // the pitch sounding now
        const float vel = v.vel;
        noteModX_ = v.nmx, noteModY_ = v.nmy;
        v.id = 0, v.held = false;  // the old slice: no more events, out over the crossfade
        Voice* n = startVoice(id, pitch, vel);
        noteModX_ = noteModY_ = 0;
        const double xf = std::clamp(seconds, 0.003, 0.03) * sr_;
        if (v.fadeStep <= 0 || v.fadeStep < 1.0 / xf) v.fadeStep = static_cast<float>(1.0 / xf);
        if (!n || n == &v) continue;
        n->semi = from - pitch, n->semiTo = 0, n->semiLeft = len;
        n->semiStep = -n->semi / static_cast<double>(len);
        n->rate = n->baseRate * std::exp2(n->semi / 12.0);
        return;
      }
      v.semiTo = pitch - v.notePitch;
      v.semiLeft = len;
      v.semiStep = (v.semiTo - v.semi) / static_cast<double>(v.semiLeft);
    }
  }
  void onNoteOff(uint32_t id) override {
    if (sx_) {
      sxe_.noteOff(id);
      return;
    }
    if (hold_) return;
    for (auto& v : voices_)
      if (v.on && v.held && v.id == id) {
        v.held = false;
        v.env.gate(false);
        for (auto& e : v.menv) e.gate(false);
      }
  }
  void onAllOff() override {
    sxe_.allOff();
    for (auto& v : voices_) {
      v.env.gate(false), v.held = false;
      for (auto& e : v.menv) e.gate(false);
    }
  }
  void onKill() override {
    sxe_.kill();
    for (auto& v : voices_) v = Voice{};
  }
  void render(float* L, float* R, int n) override {
    if (sx_) {
      sxe_.render(L, R, n);
      ga_.clear();
      return;
    }
    SamplePtr smp = aux_ ? aux_->sample() : nullptr;
    lfoPhase_ += lfoRate_ * n / sr_;  // K-217: the free-running LFO
    lfoPhase_ -= std::floor(lfoPhase_);
    if (!smp) {
      for (int i = 0; i < RegionActivity::kSlots; ++i) ra_.off(i);
      ga_.clear();
      return;
    }
    const bool tapOn = tap::active();  // J-219: Track Receipt coverage
    for (auto& v : voices_) {
      if (!v.on) continue;
      double span = std::max(1.0, v.end - v.start);
      double edge = declick_ ? 0.001 * sr_ : 0.0;
      tap::Run run;
      // Processed slices (J-41) play a copy: positions map to the file by share of the slice.
      tap::Slot* procSlot = tapOn && proc_ ? tap::slotFor(smp.get()) : nullptr;
      double procLo = 2, procHi = -1;
      if (tapOn && !proc_) run.begin(smp.get());
      exprVoice(v.vx, v.id);  // K-193
      for (int i = 0; i < n; ++i) {
        if (v.delayLeft > 0) {  // region delay: silent until it starts
          --v.delayLeft;
          v.fade -= v.fadeStep;
          if (v.fade <= 0) v.on = false;
          if (!v.on) break;
          continue;
        }
        if (v.fade <= 0) {
          v.on = false;
          break;
        }
        if ((!v.reverse && v.pos >= v.end) || (v.reverse && v.pos < v.start)) {
          if (granOn_) {
            // Granular cloud manages its own scan head / looping; keep pos inside.
            v.pos = std::clamp(v.pos, v.start, std::max(v.start, v.end - 1.0));
          } else if (loopMode_ == 1) {  // loop the slice from its start
            if (!v.reverse) {
              double d = std::fmod(v.pos - v.start, span);
              if (d < 0) d += span;
              v.pos = v.start + d;
            } else {
              double d = std::fmod(v.start - v.pos, span);
              if (d < 0) d += span;
              v.pos = v.end - d;
              if (d < 1e-9 || v.pos >= v.end) v.pos = v.end - 1.0;
            }
          } else if (loopMode_ == 2) {  // ping-pong: forward then backward
            if (!v.reverse) {
              const double over = v.pos - v.end;
              v.reverse = true;
              v.pos = v.end - over;
              if (v.pos >= v.end) v.pos = v.end - 1.0;
              if (v.pos < v.start) v.pos = v.start;
            } else {
              const double over = v.start - v.pos;
              v.reverse = false;
              v.pos = v.start + over;
              if (v.pos >= v.end) v.pos = v.end - 1.0;
              if (v.pos < v.start) v.pos = v.start;
            }
          } else {
            v.on = false;
            break;
          }
          if (v.sv >= 0) { v.si = std::llround(v.pos); v.sdir = v.reverse ? -1 : 1; }
        }
        double a = v.env.next();
        if (!v.env.active()) {
          v.on = false;
          break;
        }
        double rel = (v.pos - v.start) / span;  // position in the slice, 0..1
        double f = 1;
        if (fadeIn_ > 0 && rel < fadeIn_) f *= rel / fadeIn_;
        if (fadeOut_ > 0 && rel > 1 - fadeOut_) f *= (1 - rel) / fadeOut_;
        double toEnd = v.reverse ? v.pos - v.start : v.end - v.pos;
        if (edge > 0 && toEnd < edge) f *= toEnd / edge;
        double g = a * vol_ * f * v.fade;
        float bl, br;
        if (procSlot) {
          const double rr = std::clamp((v.pos - v.start) / span, 0.0, 1.0);
          procLo = std::min(procLo, rr), procHi = std::max(procHi, rr);
        } else {
          run.at(v.pos);
        }
        if (v.semiLeft > 0) {  // K-144: the slide retunes every 16 samples
          --v.semiLeft;
          v.semi = v.semiLeft == 0 ? v.semiTo : v.semi + v.semiStep;
          if ((v.semiLeft & 15) == 0) v.rate = v.baseRate * std::exp2(v.semi / 12.0);
        }
        if (--v.ctlLeft <= 0) {  // K-217: the modulation, every 16 samples
          Mods m;
          mods(v, m);
          envelopes(v, m);
          control(v, m);
        }
        double rate = v.rate * v.modRate;
        if (granOn_) {
          // Granular cloud: overlapping grains scattered around a scan head.
          granularStep(v, *smp, bl, br);
          v.pos = std::clamp(v.gScan, v.start, std::max(v.start, v.end - 1.0));
          if (loopMode_ == 0 && v.gDrain) {
            // one-shot: let grains ring out; granularStep sets v.on=false when empty
          }
        } else if (v.sv >= 0 && active_ && static_cast<size_t>(v.sv) < active_->voices.size()) {
          // K-239: the slice through its stretch voice, 16 frames at a time (the control rate):
          // its time follows the tempo, the pitch stays the note's (and the slice's own speed).
          if (v.sbPos >= 16) {
            float* o[2] = {v.sb[0], v.sb[1]};
            ReadCtx rc{smp.get(), &v, false, 2048, 1024};
            active_->voices[static_cast<size_t>(v.sv)]->render(o, 16, stretchSpeed(v), stretchPitch(v, v.modRate), &SlicerGen::readSlice, &rc);
            v.sbPos = 0;
          }
          bl = v.sb[0][v.sbPos], br = v.sb[1][v.sbPos];
          ++v.sbPos;
          rate = stretchSpeed(v);  // the read position moves at the stretched speed
        } else {
          interpBl(*smp, v.pos, rate, bl, br);
        }
        double l = bl, r = br;
        if (ftype_ > 0) {
          double io[2] = {l, r};
          for (int c = 0; c < 2; ++c) {
            double band = 0, high = 0, low = v.filt[c].process(io[c], &band, &high);
            io[c] = ftype_ == 1 ? low : ftype_ == 2 ? high : band;
          }
          l = io[0], r = io[1];
        }
        if (v.vx.on) {  // K-193: the note's level / brightness after the envelope, before the slice gain / pan
          double el = l * g, er = r * g;
          v.vx.apply(el, er);
          L[i] += static_cast<float>(el * v.gl);
          R[i] += static_cast<float>(er * v.gr);
        } else {
          L[i] += static_cast<float>(l * g * v.gl);
          R[i] += static_cast<float>(r * g * v.gr);
        }
        if (!granOn_) v.pos += v.reverse ? -rate : rate;
        v.fade -= v.fadeStep;
      }
      if (procSlot && procHi >= procLo && v.slice >= 0 && v.slice < nProcFrac_) {
        const double a = procFrac_[v.slice], b = v.slice + 1 < nProcFrac_ ? procFrac_[v.slice + 1] : 1.0;
        tap::markShare(procSlot, a + (b - a) * procLo, a + (b - a) * procHi);
      }
    }
    publish();
    if (granOn_) publishGrains();
    else ga_.clear();
  }

 private:
  // K-217: one control block's modulation of a voice: level (dB), cutoff (octaves),
  // resonance, pitch (semitones), pan and start-point offsets.
  struct Mods {
    double db = 0, oct = 0, reso = 0, semi = 0, pan = 0, start = 0;
  };
  // A source value `x` (-0.5..0.5, centre: no change) on target `d` with amount `amt`;
  // the scales keep the old fixed routes (X: +-4 octaves of cutoff, Y: +-0.5 resonance).
  static void route(Mods& m, int d, double x, double amt) {
    const double u = x * amt;
    switch (d) {
      case pp::SlDestLevel: m.db += 24.0 * u; break;
      case pp::SlDestCutoff: m.oct += u * 8.0; break;
      case pp::SlDestReso: m.reso += u; break;
      case pp::SlDestPitch: m.semi += 24.0 * u; break;
      case pp::SlDestPan: m.pan += 2.0 * u; break;
      case pp::SlDestStart: m.start += std::max(0.0, 2.0 * u); break;
      default: break;
    }
  }
  void mods(const Voice& v, Mods& m) const {
    route(m, xDest_, (modX_ - 0.5) + v.nmx, xAmt_);
    route(m, yDest_, (modY_ - 0.5) + v.nmy, yAmt_);
    // Velocity: full velocity is the slice as set, softer notes move down by the amount
    // (level keeps its own law, at note on).
    if (velDest_ != pp::SlDestLevel) route(m, velDest_, (static_cast<double>(v.vel) - 1.0) * 0.5, velAmt_);
  }
  // K-217: one envelope set, as configured (volume per sample, the others per block).
  struct EnvSet {
    double a = 0.001, d = 0.5, s = 1, r = 0.01;
    struct Mod {
      double a = 0.01, d = 0.3, s = 0, r = 0.3, amt = 0;
    };
    std::array<Mod, pp::SlEnvKinds> mod{};
  };
  void applySet(Voice& v) {
    const EnvSet& es = sets_[static_cast<size_t>(v.envSet)];
    v.env.set(sr_, es.a, es.d, es.s, es.r);
    for (int k = 0; k < pp::SlEnvKinds; ++k) {
      const auto& m = es.mod[static_cast<size_t>(k)];
      v.menv[static_cast<size_t>(k)].set(sr_ / 16.0, m.a, m.d, m.s, m.r);
    }
  }
  // The pan, pitch and filter envelopes' step (one control block) added to the modulation.
  void envelopes(Voice& v, Mods& m) {
    const EnvSet& es = sets_[static_cast<size_t>(v.envSet)];
    for (int k = 0; k < pp::SlEnvKinds; ++k) {
      const double amt = es.mod[static_cast<size_t>(k)].amt;
      Adsr& e = v.menv[static_cast<size_t>(k)];
      const double lv = e.next();
      if (amt == 0) continue;
      if (k == pp::SlEnvPan) m.pan += lv * amt;
      else if (k == pp::SlEnvPitch) m.semi += lv * amt;
      else m.oct += lv * amt;
    }
    // K-217: the LFO (per-note phase, or the free-running one), faded in over its delay.
    if (lfoRetrig_) v.lfoPh += lfoRate_ * 16.0 / sr_;
    else v.lfoPh = lfoPhase_;
    v.lfoAge += 16;
    if (lfoVol_ == 0 && lfoPan_ == 0 && lfoPitch_ == 0 && lfoCut_ == 0 &&
        lfoGranSize_ == 0 && lfoGranAmount_ == 0 && lfoGranSpeed_ == 0 && lfoGranSpread_ == 0 && lfoGranPan_ == 0) return;
    const double depth = lfoDelay_ > 0 ? std::min(1.0, static_cast<double>(v.lfoAge) / lfoDelay_) : 1.0;
    const double w = lfoWave(v.lfoPh) * depth;
    if (lfoVol_ != 0) m.db += 20.0 * std::log10(std::max(1e-4, 1.0 - lfoVol_ * depth * (0.5 - 0.5 * lfoWave(v.lfoPh))));
    m.pan += w * lfoPan_, m.semi += w * lfoPitch_, m.oct += w * lfoCut_;
  }
  // The LFO's value (-1..1) at phase `ph` (cycles).
  double lfoWave(double ph) const {
    const double f = ph - std::floor(ph);
    switch (lfoShape_) {
      case pp::SlLfoTri: return f < 0.25 ? 4 * f : f < 0.75 ? 2 - 4 * f : 4 * f - 4;
      case pp::SlLfoSawUp: return 2 * f - 1;
      case pp::SlLfoSawDown: return 1 - 2 * f;
      case pp::SlLfoSquare: return f < 0.5 ? 1.0 : -1.0;
      case pp::SlLfoRandom: {  // a new value each cycle (held)
        uint32_t x = static_cast<uint32_t>(static_cast<int64_t>(std::floor(ph)) * 2654435761u + 0x9E3779B9u);
        x ^= x >> 15, x *= 0x2C1B3C6Du, x ^= x >> 12;
        return (x & 0xFFFF) / 32767.5 - 1.0;
      }
      default: return std::sin(2.0 * 3.14159265358979323846 * f);
    }
  }
  // The voice's gains, filter and pitch factor for the next block.
  void control(Voice& v, const Mods& m) {
    v.ctlLeft = 16;
    double g = v.gain0;
    if (m.db != 0) g *= dbToGain(m.db);
    double pl, pr;
    panGains(m.pan != 0 ? std::clamp(v.pan0 + m.pan, -1.0, 1.0) : v.pan0, pl, pr);
    v.gl = static_cast<float>(g * pl * panL_), v.gr = static_cast<float>(g * pr * panR_);
    v.modRate = m.semi != 0 ? std::exp2(m.semi / 12.0) : 1.0;
    if (ftype_ > 0) {
      double fc = cutoff_ * std::pow(2.0, v.cutOct0 + m.oct);
      const double rs = std::clamp(reso_ + v.reso0 + m.reso, 0.0, 1.0);
      fc = std::clamp(fc, 20.0, sr_ * 0.45);
      v.filt[0].set(sr_, fc, rs), v.filt[1].set(sr_, fc, rs);
    }
  }
  // J-186: the slices the voices play, for the editor (processed slices: no read position,
  // the voices read the processed audio).
  void publish() {
    const int n = std::min(static_cast<int>(voices_.size()), RegionActivity::kSlots);
    for (int i = 0; i < n; ++i) {
      const Voice& v = voices_[static_cast<size_t>(i)];
      if (v.on)
        ra_.set(i, v.slice, proc_ || v.delayLeft > 0 ? -1 : static_cast<int64_t>(v.pos),
                static_cast<float>(std::clamp(v.env.level * static_cast<double>(v.fade), 0.0, 1.0)), v.held);
      else
        ra_.off(i);
    }
    for (int i = n; i < RegionActivity::kSlots; ++i) ra_.off(i);
  }
  // ---- K-186: the granular cloud (SlGranOn)
  // Effective grain params (modulated by the Kerf LFO grain routes).
  struct GranEff { double size = 0, amount = 0, speed = 0, spread = 0, pan = 0; };
  GranEff effectiveGran(const Voice& v) const {
    GranEff e;
    e.size = std::max(32.0, sr_ * static_cast<double>(granSizeMs_) / 1000.0);
    e.amount = granAmount_;
    e.speed = granSpeed_;
    e.spread = v.gSpread;
    e.pan = v.gPan;
    if (lfoGranSize_ != 0 || lfoGranAmount_ != 0 || lfoGranSpeed_ != 0 || lfoGranSpread_ != 0 || lfoGranPan_ != 0) {
      const double depth = lfoDelay_ > 0 ? std::min(1.0, static_cast<double>(v.lfoAge) / lfoDelay_) : 1.0;
      const double w = lfoWave(v.lfoPh) * depth;  // -1..1
      if (lfoGranSize_ != 0) e.size += w * lfoGranSize_ * e.size;
      if (lfoGranAmount_ != 0) e.amount += w * lfoGranAmount_ * e.amount;
      if (lfoGranSpeed_ != 0) e.speed += w * lfoGranSpeed_ * e.speed;
      if (lfoGranSpread_ != 0) e.spread += w * lfoGranSpread_;
      if (lfoGranPan_ != 0) e.pan += w * lfoGranPan_;
    }
    e.size = std::clamp(e.size, 32.0, std::max(32.0, sr_ * 2.0));
    e.amount = std::clamp(e.amount, 1.0, 16.0);
    e.speed = std::clamp(e.speed, 0.05, 8.0);
    e.spread = std::clamp(e.spread, 0.0, 2.0);
    e.pan = std::clamp(e.pan, 0.0, 1.0);
    return e;
  }

  // Advance the scan head and keep it inside the slice for the current loop mode.
  void advanceGrainScan(Voice& v, double step) {
    const double lo = v.start;
    const double hi = v.end;
    const double span = std::max(1.0, hi - lo);
    if (loopMode_ == 2) {  // ping-pong
      v.gScan += step * static_cast<double>(v.gDir);
      if (v.gDir > 0 && v.gScan >= hi) { v.gScan = hi - std::fmod(v.gScan - hi, span); v.gDir = -1; v.reverse = true; }
      if (v.gDir < 0 && v.gScan <= lo) { v.gScan = lo + std::fmod(lo - v.gScan, span); v.gDir = 1; v.reverse = false; }
    } else if (loopMode_ == 1) {  // loop
      v.gScan += step;
      if (v.gScan >= hi) { double d = std::fmod(v.gScan - lo, span); if (d < 0) d += span; v.gScan = lo + d; }
      else if (v.gScan < lo) { double d = std::fmod(lo - v.gScan, span); if (d < 0) d += span; v.gScan = hi - d; }
    } else {  // one-shot
      v.gScan += step;
      if (v.gScan >= hi || v.gScan < lo) v.gDrain = true;  // let active grains ring out
    }
    v.gScan = std::clamp(v.gScan, 0.0, std::max(0.0, hi));
  }

  // One-sample grain-cloud render for a voice. Real overlapping grains: a pool of
  // kGrains grains, spawned at the scan head with start-position spread (can land
  // before the slice start, clamped to sample bounds) and random pan spread.
  void granularStep(Voice& v, const Sample& smp, float& bl, float& br) {
    bl = 0.0f; br = 0.0f;
    const GranEff eff = effectiveGran(v);
    const double lo = v.start;
    const double hi = v.end;
    const double span = std::max(1.0, hi - lo);
    const int64_t nFrames = static_cast<int64_t>(smp.frames());
    const int want = static_cast<int>(std::clamp(std::floor(eff.amount + 0.5), 1.0, static_cast<double>(Voice::kGrains)));

    // Spawn grains around the scan head.
    if (!v.gDrain) {
      const double hop = std::max(1.0, eff.size / std::max(1.0, static_cast<double>(want)));
      v.gSpawn -= 1.0;
      while (v.gSpawn <= 0.0) {
        v.gSpawn += hop;
        // find a free grain slot
        Voice::Grain* g = nullptr;
        for (auto& gg : v.grains) { if (!gg.on) { g = &gg; break; } }
        if (!g) {
          // steal the oldest (largest t)
          g = &v.grains[0];
          for (auto& gg : v.grains) { if (gg.t > g->t) g = &gg; }
        }
        const double jitter = static_cast<double>(v.grng.next()) * span * eff.spread; // next() is [-1,1]
        // start can be before slice start (spread beyond marker), but stay in sample.
        double startPos = v.gScan + jitter;
        // clamp to sample bounds; allow before slice start but not before 0
        startPos = std::clamp(startPos, 0.0, static_cast<double>(std::max<int64_t>(0, nFrames - 1)));
        g->on = true;
        g->pos = startPos;
        g->t = 0.0;
        g->len = std::max(32.0, eff.size);
        g->rate = 1.0; // playback rate (normal)
        const double pdev = static_cast<double>(v.grng.next()) * eff.pan; // [-pan, pan]
        const double pan = std::clamp(v.pan0 + pdev, -1.0, 1.0);
        // stash pan in gl/gr sign via a second field? reuse t? no. store pan in pos? no.
        // encode pan: store in gr as (pan mapped) by keeping separate. simplest: stash in g.gl sign isn't possible.
        // We'll store pan in the unused 'rate' meaning? no rate used. Store pan in g.rate as (1.0 + panOffset) hack is ugly.
        // Better: keep pan in g.gl/g.gr and derive; also store pan in g.rate as pan value (we don't use rate for pitch).
        g->rate = pan; // store pan (-1..1) for publish; playback rate is fixed 1.0
        double glg = 1.0, grg = 1.0;
        panGains(pan, glg, grg);
        g->gl = static_cast<float>(glg);
        g->gr = static_cast<float>(grg);
      }
      advanceGrainScan(v, eff.speed);
    }

    // Mix active grains.
    int active = 0;
    for (auto& g : v.grains) {
      if (!g.on) continue;
      if (g.t >= g.len) { g.on = false; continue; }
      const double phase = g.t / g.len; // 0..1
      const double w = 0.5 * (1.0 - std::cos(2.0 * 3.14159265358979323846 * phase)); // Hann
      const double srcPos = g.pos + g.t; // forward playback at normal speed
      if (srcPos >= 0.0 && srcPos < static_cast<double>(nFrames - 1)) {
        float sl, sr;
        interpBl(smp, srcPos, 1.0, sl, sr);
        bl += sl * static_cast<float>(w) * g.gl;
        br += sr * static_cast<float>(w) * g.gr;
        ++active;
      }
      g.t += 1.0;
      if (g.t >= g.len) g.on = false;
    }
    // One-shot drain: when head finished and no grains remain, signal end.
    if (v.gDrain && active == 0) v.on = false;

    // Normalize by overlap to avoid clipping (balanced gain like GranularGen).
    const double norm = 1.0 / std::sqrt(std::max(1.0, static_cast<double>(want) * 0.5));
    bl = static_cast<float>(static_cast<double>(bl) * norm);
    br = static_cast<float>(static_cast<double>(br) * norm);
  }

  void publishGrains() {
    ga_.begin();
    int pushed = 0;
    for (const auto& v : voices_) {
      if (!v.on || !granOn_) continue;
      for (const auto& g : v.grains) {
        if (!g.on || g.len <= 0.0) continue;
        const double phase = std::clamp(g.t / g.len, 0.0, 1.0);
        const float pan = static_cast<float>(std::clamp(g.rate, -1.0, 1.0));
        const float level = static_cast<float>(std::clamp(v.env.level * static_cast<double>(v.fade), 0.0, 1.0)) * std::max(g.gl, g.gr);
        ga_.push(static_cast<int64_t>(std::llround(g.pos + g.t)), static_cast<float>(phase), pan, std::clamp(level, 0.0f, 1.0f), static_cast<int64_t>(g.len));
        ++pushed;
      }
    }
    if (pushed > 0) ga_.finish();
    else ga_.clear();
  }
  // ---- K-239 stretch voices
  struct StretchPool {
    double rate = 0;
    std::vector<std::unique_ptr<stretch::Voice>> voices;
  };
  struct ReadCtx {
    const Sample* smp;
    Voice* v;
    bool gran = false;
    int grainFrames = 2048;
    int grainHop = 1024;
  };
  // Input frames per output frame (the source's own frames) and the pitch (frequency ratio):
  // the read rate is pitch x fit x slice speed; the fit becomes time only (the slice's own speed
  // stays a speed, its pitch following, as before).
  static double stretchSpeed(const Voice& v) { return std::clamp(v.fitPart * v.sliceSpeed, 1e-3, 8.0); }
  static double stretchPitch(const Voice& v, double mod) { return std::clamp(v.rate * mod / std::max(1e-9, v.fitPart), 0.125, 8.0); }
  // The slice's frames from the voice's cursor in its direction, silence outside the slice.
  static void readSlice(void* ctx, float* const* dst, int frames) {
    auto* rc = static_cast<ReadCtx*>(ctx);
    Voice& v = *rc->v;
    const Sample& smp = *rc->smp;
    const auto lo = static_cast<int64_t>(std::floor(v.start)), hi = static_cast<int64_t>(std::ceil(v.end));
    const auto nf = static_cast<int64_t>(smp.frames());
    for (int i = 0; i < frames; ++i) {
      const int64_t k = v.si;
      const bool in = k >= lo && k < hi && k >= 0 && k < nf;
      dst[0][i] = in ? smp.left[static_cast<size_t>(k)] : 0.0f;
      dst[1][i] = in ? smp.right[static_cast<size_t>(k)] : 0.0f;
      v.si += v.sdir;
    }
  }
  std::atomic<StretchPool*> pending_{nullptr};  // UI -> audio thread
  std::atomic<StretchPool*> retired_{nullptr};  // audio thread -> UI (freed by the next prepareHost)
  StretchPool* active_ = nullptr;               // audio thread
  bool uiPool_ = false;
  double uiRate_ = 0, uiSrcRate_ = 0;
  bool keepPitch_ = false;
  bool granOn_ = false;
  int granSizeMs_ = 80;
  double granAmount_ = 6;
  double granSpeed_ = 1;
  std::array<Voice, 16> voices_{};
  double procFrac_[pp::kMaxSlices] = {};  // J-219
  int nProcFrac_ = 0;
  const ChannelAux* aux_ = nullptr;
  const PluginState* state_ = nullptr;
  int64_t starts_[pp::kMaxSlices] = {};
  int64_t startsA_[pp::kMaxSlices] = {}, startsB_[pp::kMaxSlices] = {};  // K-217: each layer's cuts
  int nA_ = 0, nB_ = 0, layer_ = 0, layerParam_ = -1, layerKey_ = -1;
  int nSlices_ = 0;
  double sr_ = 44100, pitch_ = 0, speed_ = 1, fadeIn_ = 0, fadeOut_ = 0, cutoff_ = 20000, reso_ = 0, panL_ = 1, panR_ = 1, velAmt_ = 1;
  int base_ = 60, ftype_ = 0, chromatic_ = -1;
  double modX_ = 0.5, modY_ = 0.5, noteModX_ = 0, noteModY_ = 0, detune_ = 0;  // detune_: J-180
  int xDest_ = pp::SlDestCutoff, yDest_ = pp::SlDestReso, velDest_ = pp::SlDestLevel;  // K-217
  std::array<EnvSet, pp::kEnvSets> sets_{};
  int lfoShape_ = 0;  // K-217: the LFO
  bool lfoRetrig_ = true;
  double lfoRate_ = 4, lfoDelay_ = 0, lfoVol_ = 0, lfoPan_ = 0, lfoPitch_ = 0, lfoCut_ = 0, lfoPhase_ = 0;
  double lfoGranSize_ = 0, lfoGranAmount_ = 0, lfoGranSpeed_ = 0, lfoGranSpread_ = 0, lfoGranPan_ = 0;
  double xAmt_ = 1, yAmt_ = 1;
  bool reverse_ = false, playToEnd_ = false, hold_ = false, mono_ = false, declick_ = true;
  int loopMode_ = 0;  // 0 one-shot, 1 loop slice, 2 ping-pong
  float vol_ = 0.8f;
  size_t next_ = 0;
  bool sx_ = false, proc_ = false;
  slicex::Engine sxe_;
  RegionActivity ra_;  // J-186
  GrainActivity ga_;  // granular cloud activity (Kerf)
};

// ============================================================ Granular
class GranularGen final : public Generator {
 public:
  bool active() const override {
    for (const auto& v : notes_)
      if (v.on) return true;
    return false;
  }
  // K-142 (0.7.8): its pitch wobble runs on with a sample loaded (as render() moves it every frame).
  void rested(int n) override {
    if (!hadSample_) return;
    for (int i = 0; i < n; ++i) {
      wobPh_ += wobbleRate_ / sr_;
      wobPh_ -= std::floor(wobPh_);
    }
  }

 protected:
  bool perVoiceExpression() const override { return true; }  // K-193
  struct Grain {
    bool on = false;
    double pos = 0, rate = 1, t = 0, len = 1;
    float gl = 0, gr = 0;
    int note = -1;
  };
  struct NoteV {
    bool on = false, held = false;
    uint32_t id = 0;
    double pitch = 60, nextGrain = 0, scan = 0, dwell = 0;
    float vel = 0;
    Adsr env;
    PitchGlide slide;  // K-144: new grains follow the gliding pitch
    VoiceExpr vx;      // K-193: the note's own pressure and timbre response (on its grains)
  };
  void configure(const PluginState& s, const ChannelAux& aux, const ProcessContext& ctx) override {
    using namespace pp;
    sr_ = ctx.sampleRate;
    aux_ = &aux;
    pos_ = param(s, GrPosition, 0.3f);
    spread_ = param(s, GrSpread, 0.1f);
    size_ = param(s, GrSize, 0.08f);
    density_ = param(s, GrDensity, 25);
    prand_ = param(s, GrPitchRand, 0.1f);
    stereo_ = param(s, GrStereo, 0.6f);
    freeze_ = param(s, GrFreeze, 1) >= 0.5f;
    vol_ = param(s, GrVolume, 0.7f);
    speed_ = param(s, GrSpeed, 1), shape_ = param(s, GrShape, 0.5f);
    loop_ = param(s, GrLoop, 1) >= 0.5f;
    keyMode_ = std::clamp(static_cast<int>(param(s, GrKeyMode) + 0.5f), 0, 2);
    baseNote_ = param(s, GrBaseNote, 60);
    if (param(s, GrTempoSync) >= 0.5f) density_ = density_ * std::max(20.0, ctx.tempo) / 60.0 / 4.0;  // grains per 1/16 beat → Hz
    wobble_ = param(s, GrWobble), wobbleRate_ = param(s, GrWobbleRate, 4), jitter_ = param(s, GrJitter);
    stepHold_ = param(s, GrTransientHold, 0.25f), pitchOfs_ = param(s, GrPitch);
    // K-341: each grain's gain. Classic (0.7.7 and before): a fixed 0.35, so the usual two or three
    // overlapping grains came out far quieter than Grain Scanner playing the same sample. Balanced:
    // grains at scattered positions add up in power, so dividing by the root of the grains sounding
    // at once (and of the window's mean square) keeps one level at any density, size and shape
    // (sparse grains, with gaps between them, a little louder each, down to a quarter overlap);
    // kBalancedGain puts that level where Grain Scanner plays at its defaults.
    if (param(s, GrLevel, 1) >= 0.5f) {
      const double e = std::clamp(shape_, 0.02, 0.5), w2 = (1.0 - 2.0 * e) + 2.0 * e * 0.375;
      const double overlap = std::max(0.25, density_ * std::max(16.0 / sr_, size_));
      grainGain_ = kBalancedGain / std::sqrt(overlap * w2);
    } else {
      grainGain_ = 0.35;
    }
    for (auto& v : notes_) v.env.set(sr_, param(s, GrAttack, 0.05f), 30, 1, param(s, GrRelease, 0.6f));
  }
  void onNoteOn(uint32_t id, double pitch, float vel) override {
    for (auto& v : notes_)
      if (!v.on) {
        v.on = v.held = true;
        v.id = id;
        v.pitch = pitch;
        v.slide = PitchGlide{};
        v.vel = vel;
        v.nextGrain = 0;
        v.scan = 0;
        if (aux_) tap::play(aux_->sample().get());  // J-219
        v.dwell = keyMode_ == 2 ? stepHold_ * sr_ : 0;
        v.env.level = 0;
        v.env.gate(true);
        rng_.seed(id * 2654435761u + 17);
        return;
      }
  }
  bool supportsGlide() const override { return true; }
  void onGlide(uint32_t id, double pitch, double seconds) override {
    for (auto& v : notes_)
      if (v.on && v.id == id) v.slide.start(v.pitch, pitch, seconds, sr_);
  }
  void onNoteOff(uint32_t id) override {
    for (auto& v : notes_)
      if (v.on && v.held && v.id == id) v.held = false, v.env.gate(false);
  }
  void onAllOff() override {
    for (auto& v : notes_) v.held = false, v.env.gate(false);
  }
  void onKill() override {
    for (auto& v : notes_) v = NoteV{};
    for (auto& g : grains_) g = Grain{};
  }
  void render(float* L, float* R, int n) override {
    SamplePtr smp = aux_ ? aux_->sample() : nullptr;
    hadSample_ = smp && smp->frames() >= 16;
    if (!hadSample_) {  // K-142 (0.7.8): nothing to play, but its notes still end (then it rests)
      for (auto& v : notes_)
        for (int i = 0; i < n && v.on; ++i) {
          v.env.next();
          if (!v.env.active()) v.on = false;
        }
      return;
    }
    const Sample& sm = *smp;
    const double len = static_cast<double>(sm.frames());
    // J-219: Track Receipt coverage, one run per grain.
    const bool tapOn = tap::active();
    std::array<tap::Run, 96> runs;
    if (tapOn)
      for (auto& r : runs) r.begin(&sm);
    // K-193: with a note's own response on, each note's grains are mixed apart, then shaped by it.
    bool anyVx = false;
    for (auto& v : notes_)
      if (v.on) {
        exprVoice(v.vx, v.id);
        if (v.vx.on) anyVx = true;
      }
    for (int i = 0; i < n; ++i) {
      double noteL[kNotes] = {}, noteR[kNotes] = {};  // K-193: each note's grains (while anyVx)
      for (int ni = 0; ni < static_cast<int>(notes_.size()); ++ni) {  // spawn grains
        NoteV& v = notes_[static_cast<size_t>(ni)];
        if (!v.on) continue;
        v.slide.advance(v.pitch);
        v.nextGrain -= 1;
        if (v.dwell > 0)
          v.dwell -= 1;
        else if (!freeze_)
          v.scan += speed_;
        if (!loop_ && !freeze_ && (pos_ * len + v.scan * sm.sampleRate / sr_ >= len || pos_ * len + v.scan * sm.sampleRate / sr_ < 0)) {
          v.env.gate(false);
          v.held = false;
        }
        if (v.nextGrain <= 0) {
          v.nextGrain += sr_ / density_ * (1.0 + jitter_ * rng_.next() * 0.9);
          for (auto& g : grains_)
            if (!g.on) {
              double r = rng_.next();
              double basePos = pos_;
              double semis = v.pitch - 60;
              if (keyMode_ == 1) basePos += (v.pitch - baseNote_) / 24.0, semis = 0;              // keys pick the position
              if (keyMode_ == 2) basePos = std::floor(v.pitch - baseNote_) / 16.0, semis = 0;  // keys pick 1/16 steps
              basePos -= std::floor(basePos);
              double start = (basePos + r * spread_) * len + v.scan * sm.sampleRate / sr_;
              g.on = true;
              g.note = ni;
              g.pos = std::fmod(std::fmod(start, len) + len, len);
              double wob = wobble_ > 0 ? wobble_ * std::sin(kTwoPi * wobPh_) : 0.0;
              g.rate = std::pow(2.0, (semis + pitchOfs_ + wob + rng_.next() * prand_) / 12.0) * sm.sampleRate / sr_;
              g.t = 0;
              g.len = std::max(16.0, size_ * sr_);
              double pan = rng_.next() * stereo_, l, rr;
              panGains(pan, l, rr);
              g.gl = static_cast<float>(l);
              g.gr = static_cast<float>(rr);
              break;
            }
        }
      }
      double outL = 0, outR = 0;
      for (auto& g : grains_) {
        if (!g.on) continue;
        NoteV& v = notes_[static_cast<size_t>(g.note)];
        double ph = g.t / g.len, edge = std::clamp(shape_, 0.02, 0.5);
        double w = ph < edge ? 0.5 - 0.5 * std::cos(kPi * ph / edge) : ph > 1 - edge ? 0.5 - 0.5 * std::cos(kPi * (1 - ph) / edge) : 1.0;
        double a = w * v.env.level * v.vel * vol_ * grainGain_;
        if (g.pos >= len - 1) g.pos = 0;
        if (tapOn) runs[static_cast<size_t>(&g - grains_.data())].at(g.pos);
        // J-140: band-limited grain reads (compact kernel: many grains),
        // wrapping round the sample like the grain positions do.
        float o[2];
        const auto n = static_cast<int64_t>(sm.frames());
        const pitch::SincTable& kern = pitch::table(pitch::Quality::Compact);
        const int reach = pitch::reach(std::fabs(g.rate), kern);
        if (g.pos - reach >= 0 && g.pos + reach < static_cast<double>(n)) {  // K-159: away from the wrap, the fast reader
          const float* xs[2] = {sm.left.data(), sm.right.data()};
          pitch::readArrays<2>(xs, n, g.pos, std::fabs(g.rate), kern, o);
        } else {
          pitch::readWith<2>(
              [&sm, n](int64_t i, int c) {
                int64_t k = i % n;
                if (k < 0) k += n;
                return (c ? sm.right : sm.left)[static_cast<size_t>(k)];
              },
              g.pos, std::fabs(g.rate), kern, o);
        }
        if (anyVx) {  // K-193
          noteL[g.note] += o[0] * a * g.gl;
          noteR[g.note] += o[1] * a * g.gr;
        } else {
          outL += o[0] * a * g.gl;
          outR += o[1] * a * g.gr;
        }
        g.pos += g.rate;
        g.t += 1;
        if (g.t >= g.len) g.on = false;
      }
      if (anyVx)  // K-193: each note's grains through the note's own response
        for (size_t ni = 0; ni < notes_.size(); ++ni) {
          if (notes_[ni].vx.on) notes_[ni].vx.apply(noteL[ni], noteR[ni]);
          outL += noteL[ni];
          outR += noteR[ni];
        }
      for (auto& v : notes_)
        if (v.on) {
          v.env.next();
          if (!v.env.active()) v.on = false;
        }
      L[i] += static_cast<float>(outL);
      R[i] += static_cast<float>(outR);
      wobPh_ += wobbleRate_ / sr_;
      wobPh_ -= std::floor(wobPh_);
    }
  }

 private:
  static constexpr size_t kNotes = 8;
  std::array<NoteV, kNotes> notes_{};
  std::array<Grain, 96> grains_{};
  const ChannelAux* aux_ = nullptr;
  Noise rng_;
  double sr_ = 44100, pos_ = 0.3, spread_ = 0.1, size_ = 0.08, density_ = 25, prand_ = 0.1, stereo_ = 0.6;
  bool freeze_ = true, loop_ = true;
  float vol_ = 0.7f;
  double speed_ = 1, shape_ = 0.5, baseNote_ = 60, wobble_ = 0, wobbleRate_ = 4, jitter_ = 0, stepHold_ = 0.25, pitchOfs_ = 0, wobPh_ = 0;
  int keyMode_ = 0;
  double grainGain_ = 0.35;
  bool hadSample_ = false;  // K-142 (0.7.8): the last render had a sample to play
  static constexpr double kBalancedGain = 2.3;
};

// ============================================================ MIDI Out
class MidiOutGen final : public Generator {
 public:
  bool mayRest() const override { return false; }  // K-277: sound without notes
  bool active() const override { return false; }
  void setMidiOut(MidiOutRing* r) override { out_ = r; }
  float noteBendRange() const override { return static_cast<float>(std::max(1, bendRange_)); }  // K-25
  // K-99: MPE out: each note glides and takes its pressure and timbre on its own channel.
  bool supportsGlide() const override { return mpe_; }
  unsigned ownExpression() const override {
    return mpe_ ? (1u << static_cast<unsigned>(ExprDim::Pressure)) | (1u << static_cast<unsigned>(ExprDim::Timbre)) : 0u;
  }
  // Every message of the last process(), at its sample offset in the block, for the channels
  // listening on this channel's port (the engine delivers them in the same block).
  int takeMidiOut(MidiOutEvent* out, int max) override {
    const int k = std::min(sentCount_, max);
    for (int i = 0; i < k; ++i) out[i] = sent_[static_cast<size_t>(i)];
    sentCount_ = 0;
    return k;
  }

 protected:
  // Every event of the block fires first with its offset (eventOffset()): the messages keep it.
  bool wholeBlock() const override { return true; }
  void configure(const PluginState& s, const ChannelAux&, const ProcessContext& ctx) override {
    using namespace pp;
    sentCount_ = 0;  // a new block (messages nobody took are gone)
    ch_ = std::clamp(static_cast<int>(param(s, MoChannel, 1) + 0.5f), 1, 16) - 1;
    port_ = std::clamp(static_cast<int>(param(s, MoPort) + 0.5f), 0, MidiPortBus::kPorts - 1);
    bus_ = ctx.ports;
    if (bus_)  // the bus is cleared every block: re-announce the held notes
      for (auto& h : held_)
        if (h.id) bus_->set(port_, h.pitch, h.vel);
    int prog = static_cast<int>(param(s, MoProgram) + 0.5f);
    int msb = static_cast<int>(std::lround(param(s, MoBankMsb, -1))), lsb = static_cast<int>(std::lround(param(s, MoBankLsb, -1)));
    if ((prog != prog_ || msb != msb_ || lsb != lsb_) && prog > 0) {  // bank select before the program change
      if (msb >= 0) emit(static_cast<uint8_t>(0xB0 | ch_), 0, static_cast<uint8_t>(msb));
      if (lsb >= 0) emit(static_cast<uint8_t>(0xB0 | ch_), 32, static_cast<uint8_t>(lsb));
      emit(static_cast<uint8_t>(0xC0 | ch_), static_cast<uint8_t>(prog - 1), 0);
    }
    prog_ = prog, msb_ = msb, lsb_ = lsb;
    // J-92: the pitch bend range reaches the receiver as RPN 0 (it was never sent).
    const int range = std::clamp(static_cast<int>(std::lround(param(s, MoBendRange, 2))), 0, 127);
    if (range != bendRange_) {
      const uint8_t cc = static_cast<uint8_t>(0xB0 | ch_);
      emit(cc, 101, 0), emit(cc, 100, 0), emit(cc, 6, static_cast<uint8_t>(range)), emit(cc, 38, 0);
      emit(cc, 101, 127), emit(cc, 100, 127);  // RPN null
    }
    bendRange_ = range;
    velScale_ = param(s, MoVelocity, 1);
    velCurve_ = static_cast<int>(param(s, MoVelCurve) + 0.5f);
    sampleRate_ = ctx.sampleRate > 0 ? ctx.sampleRate : 44100.0;
    const bool mpe = param(s, MoMpe) > 0.5f;
    if (mpe != mpe_) {
      onAllOff();  // the notes held move to other channels
      mpe_ = mpe;
      if (mpe_) {  // the MPE configuration (RPN 6 on channel 1: 15 member channels) and each member's bend range
        auto rpn = [&](int c, int msb, int value) {
          const uint8_t cc = static_cast<uint8_t>(0xB0 | c);
          emit(cc, 101, 0), emit(cc, 100, static_cast<uint8_t>(msb)), emit(cc, 6, static_cast<uint8_t>(value)), emit(cc, 38, 0);
          emit(cc, 101, 127), emit(cc, 100, 127);
        };
        rpn(0, 6, 15);
        for (int c = 1; c < 16; ++c) rpn(c, 0, kMpeRange);
        for (int& b : chanBend_) b = 8192;
      }
    }
    // Controller knobs: send when the value changes.
    for (int k = 0; k < kMoKnobs; ++k) {
      int value = static_cast<int>(std::lround(param(s, moKnob(k, MoKnobValue))));
      if (value == knobLast_[k]) continue;
      knobLast_[k] = value;
      int type = static_cast<int>(param(s, moKnob(k, MoKnobType)) + 0.5f);
      int num = static_cast<int>(std::lround(param(s, moKnob(k, MoKnobNumber), 20 + k)));
      double lo = param(s, moKnob(k, MoKnobMin)), hi = param(s, moKnob(k, MoKnobMax), 127);
      int scaled = static_cast<int>(std::lround(lo + value / 127.0 * (hi - lo)));
      int chn = static_cast<int>(std::lround(param(s, moKnob(k, MoKnobChannel))));
      uint8_t c = static_cast<uint8_t>(chn > 0 ? chn - 1 : ch_);
      switch (type) {
        case 1:  // RPN
        case 2: {  // NRPN
          emit(static_cast<uint8_t>(0xB0 | c), type == 1 ? 101 : 99, static_cast<uint8_t>((num >> 7) & 127));
          emit(static_cast<uint8_t>(0xB0 | c), type == 1 ? 100 : 98, static_cast<uint8_t>(num & 127));
          emit(static_cast<uint8_t>(0xB0 | c), 6, static_cast<uint8_t>(std::clamp(scaled >> 7, 0, 127)));
          emit(static_cast<uint8_t>(0xB0 | c), 38, static_cast<uint8_t>(scaled & 127));
          break;
        }
        case 3: emit(static_cast<uint8_t>(0xD0 | c), static_cast<uint8_t>(std::clamp(scaled, 0, 127)), 0); break;
        case 4:
          if (scaled > 0)
            emit(static_cast<uint8_t>(0x90 | c), static_cast<uint8_t>(num & 127), static_cast<uint8_t>(std::clamp(scaled, 1, 127)));
          else
            emit(static_cast<uint8_t>(0x80 | c), static_cast<uint8_t>(num & 127), 0);
          break;
        default: emit(static_cast<uint8_t>(0xB0 | c), static_cast<uint8_t>(num & 127), static_cast<uint8_t>(std::clamp(scaled, 0, 127)));
      }
    }
  }
  void onNoteOn(uint32_t id, double pitch, float vel) override { startNote(id, pitch, vel, NoteProps{}); }
  void onNoteOnEx(uint32_t id, double pitch, float vel, const NoteProps& np) override { startNote(id, pitch, vel, np); }
  // MIDI carries the key, the velocity and the release velocity (in the note-off). The channels on
  // this channel's port also get the note's exact pitch (fine pitch): an external device gets the
  // nearest key. Per-note pan and mod X / Y have no MIDI message and stay behind.
  void startNote(uint32_t id, double pitch, float vel, const NoteProps& np) {
    int p = std::clamp(static_cast<int>(std::lround(pitch)), 0, 127);
    double v = velCurve_ == 1 ? std::sqrt(vel) : velCurve_ == 2 ? vel * vel : velCurve_ == 3 ? 100.0 / 127.0 : vel;
    // (rounded: a note of velocity v (v / 127) goes out as v; truncating sent most as v - 1)
    const int v7 = std::clamp(static_cast<int>(std::lround(v * 127 * static_cast<double>(velScale_))), 1, 127);
    const int r7 = std::clamp(static_cast<int>(std::lround(static_cast<double>(np.release) * 127)), 0, 127);
    // The receiver knows a note by its key: an earlier note on this key ends first, or its
    // note-off would end the new one.
    const int chan = mpe_ ? mpeChannel() : ch_;  // K-99: MPE: a member channel of its own
    for (auto& h : held_)
      if (h.id != 0 && h.pitch == p && h.chan == chan) onNoteOff(h.id);
    for (auto& h : held_)
      if (h.id == 0) {
        h = {id, p, v7, r7, chan, pitch, pitch, 0, 0};
        break;
      }
    if (bus_) bus_->set(port_, p, v7);
    const bool exact = std::fabs(pitch - static_cast<double>(p)) <= 1e-6;
    if (mpe_) {  // its pitch off the key as its channel's bend; pressure and timbre start neutral
      sendBend(chan, pitch - static_cast<double>(p));
      emit(static_cast<uint8_t>(0xD0 | chan), 0, 0);
      emit(static_cast<uint8_t>(0xB0 | chan), 74, 64);
    }
    emit(static_cast<uint8_t>(0x90 | chan), static_cast<uint8_t>(p), static_cast<uint8_t>(v7), exact ? -1.0f : static_cast<float>(pitch),
         np.detune);
  }
  void onNoteOff(uint32_t id) override {
    for (auto& h : held_)
      if (h.id == id && id != 0) {
        if (bus_) bus_->set(port_, h.pitch, 0);
        emit(static_cast<uint8_t>(0x80 | h.chan), static_cast<uint8_t>(h.pitch), static_cast<uint8_t>(h.release));
        h = {};
      }
  }
  void onAllOff() override {
    for (auto& h : held_)
      if (h.id) {
        if (bus_) bus_->set(port_, h.pitch, 0);
        emit(static_cast<uint8_t>(0x80 | h.chan), static_cast<uint8_t>(h.pitch), static_cast<uint8_t>(h.release));
        h = {};
      }
  }
  // K-99 (MPE out): a slide, porta or bend line glides the note's own channel bend.
  void onGlide(uint32_t id, double pitch, double seconds) override {
    if (!mpe_) return;
    for (auto& h : held_)
      if (h.id == id && id != 0) {
        h.glideTo = pitch;
        h.glideLeft = std::max<int64_t>(1, static_cast<int64_t>(seconds * sampleRate_));
        h.glideStep = (pitch - h.cur) / static_cast<double>(h.glideLeft);
      }
  }
  void onExpr(uint32_t id, ExprDim dim, float value) override {
    if (!mpe_ || dim == ExprDim::Pitch) return;
    const uint8_t v7 = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(value * 127.0f)), 0, 127));
    for (auto& h : held_)
      if (h.id == id && id != 0) {
        if (dim == ExprDim::Pressure) emit(static_cast<uint8_t>(0xD0 | h.chan), v7, 0);
        else emit(static_cast<uint8_t>(0xB0 | h.chan), 74, v7);
      }
  }
  void onKill() override {
    onAllOff();
    emit(static_cast<uint8_t>(0xB0 | ch_), 123, 0);
  }
  void render(float*, float*, int n) override {
    if (!mpe_) return;
    for (auto& h : held_) {  // K-99: gliding notes: one bend per block on their own channel
      if (!h.id || h.glideLeft <= 0) continue;
      const int64_t step = std::min<int64_t>(h.glideLeft, n);
      h.glideLeft -= step;
      h.cur = h.glideLeft == 0 ? h.glideTo : h.cur + h.glideStep * static_cast<double>(step);
      sendBend(h.chan, h.cur - static_cast<double>(h.pitch));
    }
  }
  // J-92: pitch bend and channel pressure from the keyboard go out on this channel; K-144: so do
  // key pressure, program changes it is sent and controllers, the pedals (CC 64, 66, 67) included: the receiver decides what
  // they do (with Sustain holds notes on, Gridline also holds this channel's note-offs). Slide
  // notes and bend lines arrive here as pitch bend too.
  void onMidi(uint8_t status, uint8_t d1, uint8_t d2) override {
    const uint8_t kind = status & 0xF0;
    if (kind == 0xB0 && d1 >= 120) return;
    if (kind == 0xE0 || kind == 0xD0 || kind == 0xA0 || kind == 0xB0 || kind == 0xC0) emit(static_cast<uint8_t>(kind | ch_), d1, d2);
  }

 private:
  // A message to the device (MIDI output) and to the channels on this channel's port.
  // (a note-on's `pitch` when it is not the key, and its NoteProps::detune: for the listeners)
  void emit(uint8_t s, uint8_t a, uint8_t b, float pitch = -1.0f, float detune = 0.0f) {
    if (out_) out_->push(s, a, b);
    if (sentCount_ < static_cast<int>(sent_.size())) {
      MidiOutEvent& e = sent_[static_cast<size_t>(sentCount_++)];
      e.offset = eventOffset();
      e.s = s, e.a = a, e.b = b;
      e.pitch = pitch;
      e.time = 0.0f;
      e.detune = detune;
    }
  }
  struct Held {
    uint32_t id = 0;
    int pitch = 0;
    int vel = 100;
    int release = 64;
    int chan = 0;                      // K-99: the MIDI channel it went out on
    double cur = 0, glideTo = 0;       // K-99 (MPE): its pitch now and where it glides
    double glideStep = 0;
    int64_t glideLeft = 0;
  };
  // K-99: MPE (lower zone): member channels 1..15 (MIDI 2..16), each note on the one free the longest.
  static constexpr int kMpeRange = 48;  // semitones of a full member-channel bend (the MPE default)
  int mpeChannel() {
    int best = 1;
    int64_t bestAt = INT64_MAX;
    bool bestFree = false;
    for (int c = 1; c < 16; ++c) {
      bool busy = false;
      for (const auto& h : held_) busy = busy || (h.id != 0 && h.chan == c);
      if (busy && bestFree) continue;
      if ((!busy && !bestFree) || chanAt_[c] < bestAt) best = c, bestAt = chanAt_[c], bestFree = !busy;
    }
    chanAt_[best] = ++chanClock_;
    return best;
  }
  void sendBend(int chan, double semis) {
    const int v = std::clamp(8192 + static_cast<int>(std::lround(semis / kMpeRange * 8192.0)), 0, 16383);
    if (v == chanBend_[chan & 15]) return;
    chanBend_[chan & 15] = v;
    emit(static_cast<uint8_t>(0xE0 | (chan & 15)), static_cast<uint8_t>(v & 0x7F), static_cast<uint8_t>(v >> 7));
  }
  bool mpe_ = false;
  double sampleRate_ = 44100.0;
  int64_t chanAt_[16] = {};
  int64_t chanClock_ = 0;
  int chanBend_[16] = {8192, 8192, 8192, 8192, 8192, 8192, 8192, 8192, 8192, 8192, 8192, 8192, 8192, 8192, 8192, 8192};
  std::array<MidiOutEvent, 1024> sent_{};
  int sentCount_ = 0;
  std::array<Held, 128> held_{};
  int bendRange_ = 2;  // the receiver's default (General MIDI): announced only when it differs
  MidiOutRing* out_ = nullptr;
  MidiPortBus* bus_ = nullptr;
  int port_ = 0;
  int ch_ = 0, prog_ = 0, msb_ = -1, lsb_ = -1, velCurve_ = 0;
  int knobLast_[pp::kMoKnobs] = {};
  float velScale_ = 1;
};


// ============================================================ Drum Rack (gl.drumrack)
// 16-pad container rack: each pad hosts one child Generator. Clean-room
// implementation (no Nota code copied); behavior reference: note-to-pad routing,
// choke groups, per-pad gain/pan/tune/decay, mute/solo, child instrument per pad.
static std::string drEsc(const std::string& in) {
  std::string out; out.reserve(in.size());
  for (char c : in) {
    if (c == '%') { out += "%25"; }
    else if (c == '\n') { out += "%0A"; }
    else if (c == '\r') { out += "%0D"; }
    else if (c == '\t') { out += "%09"; }
    else out += c;
  }
  return out;
}
static std::string drUnesc(const std::string& in) {
  std::string out; out.reserve(in.size());
  for (size_t i = 0; i < in.size(); ++i) {
    if (in[i] == '%' && i + 2 < in.size()) {
      auto hex = [&](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + c - 'a';
        if (c >= 'A' && c <= 'F') return 10 + c - 'A';
        return -1;
      };
      int h1 = hex(in[i + 1]), h2 = hex(in[i + 2]);
      if (h1 >= 0 && h2 >= 0) { out += static_cast<char>((h1 << 4) | h2); i += 2; continue; }
    }
    out += in[i];
  }
  return out;
}

struct DrumRackFxSlot {
  std::string type;
  PluginState state;
};
struct DrumRackPadState {
  std::string type = "gl.sampler";
  PluginState state = defaultPluginState("gl.sampler");
  std::vector<DrumRackFxSlot> fx; // slot 0 also synced to legacy fields
};

static std::vector<DrumRackPadState> drParseData(const std::string& data) {
  std::vector<DrumRackPadState> pads(static_cast<size_t>(pp::kDrumRackPads));
  if (data.rfind("DR1", 0) != 0) return pads;
  size_t pos = 0;
  while (pos < data.size()) {
    size_t eol = data.find('\n', pos);
    if (eol == std::string::npos) eol = data.size();
    std::string line = data.substr(pos, eol - pos);
    pos = eol + 1;
    if (line.rfind("FX\t", 0) == 0) {
      std::vector<std::string> parts; size_t start=0; while(start<=line.size()){ size_t tab=line.find('\t',start); if(tab==std::string::npos){ parts.push_back(line.substr(start)); break;} parts.push_back(line.substr(start,tab-start)); start=tab+1; }
      if (parts.size() >= 7) {
        int pidx = std::atoi(parts[1].c_str()); int slot = std::atoi(parts[2].c_str());
        if (pidx>=0 && pidx<pp::kDrumRackPads && slot>=0 && slot<8) {
          DrumRackFxSlot fx; fx.type=drUnesc(parts[3]); fx.state.type=fx.type; fx.state.data=drUnesc(parts[4]); fx.state.ins=drUnesc(parts[5]);
          std::vector<float> fxp; const std::string& fxpstr = parts[6]; size_t fp=0; while(fp<fxpstr.size()){ while(fp<fxpstr.size()&&fxpstr[fp]==' ')++fp; if(fp>=fxpstr.size())break; size_t fq=fp; while(fq<fxpstr.size()&&fxpstr[fq]!=' ')++fq; fxp.push_back(std::strtof(fxpstr.substr(fp,fq-fp).c_str(),nullptr)); fp=fq; }
          fx.state.params=std::move(fxp); if(!fx.type.empty()) normalizePluginState(fx.state);
          auto &psp = pads[(size_t)pidx]; if ((size_t)slot >= psp.fx.size()) psp.fx.resize((size_t)slot+1); psp.fx[(size_t)slot]=std::move(fx);
        }
      }
      continue;
    }
    if (line.rfind("P\t", 0) != 0) continue;
    // P<ignored>\t<idx>\t<type>\t<dataEsc>\t<insEsc>\t<params...>
    // but simpler: P\tidx\ttype\tdataEsc\tinsEsc\tp0 p1 ...
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= line.size()) {
      size_t tab = line.find('\t', start);
      if (tab == std::string::npos) { parts.push_back(line.substr(start)); break; }
      parts.push_back(line.substr(start, tab - start));
      start = tab + 1;
    }
    if (parts.size() < 6) continue;
    int idx = std::atoi(parts[1].c_str());
    if (idx < 0 || idx >= pp::kDrumRackPads) continue;
    DrumRackPadState ps;
    ps.type = parts[2].empty() ? "gl.sampler" : parts[2];
    ps.state.type = ps.type;
    ps.state.data = drUnesc(parts[3]);
    ps.state.ins = drUnesc(parts[4]);
    // params space-separated
    const std::string& pstr = parts[5];
    std::vector<float> params;
    size_t p = 0;
    while (p < pstr.size()) {
      while (p < pstr.size() && pstr[p] == ' ') ++p;
      if (p >= pstr.size()) break;
      size_t q = p;
      while (q < pstr.size() && pstr[q] != ' ') ++q;
      params.push_back(std::strtof(pstr.substr(p, q - p).c_str(), nullptr));
      p = q;
    }
    ps.state.params = std::move(params);
    normalizePluginState(ps.state);
    if (parts.size() >= 10) {
      DrumRackFxSlot fx;
      fx.type = drUnesc(parts[6]);
      fx.state.type = fx.type;
      fx.state.data = drUnesc(parts[7]);
      fx.state.ins = drUnesc(parts[8]);
      std::vector<float> fxp; const std::string& fxpstr = parts[9];
      size_t fp = 0;
      while (fp < fxpstr.size()) {
        while (fp < fxpstr.size() && fxpstr[fp] == ' ') ++fp;
        if (fp >= fxpstr.size()) break;
        size_t fq = fp; while (fq < fxpstr.size() && fxpstr[fq] != ' ') ++fq;
        fxp.push_back(std::strtof(fxpstr.substr(fp, fq-fp).c_str(), nullptr)); fp = fq;
      }
      fx.state.params = std::move(fxp);
      if (!fx.type.empty()) { normalizePluginState(fx.state); ps.fx.push_back(std::move(fx)); }
    }
    pads[static_cast<size_t>(idx)] = std::move(ps);
  }
  // ensure defaults
  for (auto& ps : pads) { if (ps.type.empty()) { ps.type = "gl.sampler"; ps.state = defaultPluginState("gl.sampler"); } if (ps.state.type.empty()) ps.state.type = ps.type; }
  return pads;
}

static std::string drSerializeData(const std::vector<DrumRackPadState>& pads) {
  std::string out = "DR1\n";
  for (int i = 0; i < static_cast<int>(pads.size()) && i < pp::kDrumRackPads; ++i) {
    const auto& ps = pads[static_cast<size_t>(i)];
    out += "P\t"; out += std::to_string(i); out += '\t';
    out += ps.state.type.empty() ? ps.type : ps.state.type;
    out += '\t';
    out += drEsc(ps.state.data);
    out += '\t';
    out += drEsc(ps.state.ins);
    out += '\t';
    for (size_t k = 0; k < ps.state.params.size(); ++k) {
      if (k) out += ' ';
      out += std::to_string(ps.state.params[k]);
    }
    // legacy slot 0
    const DrumRackFxSlot emptyFx;
    const auto& fx0 = ps.fx.empty() ? emptyFx : ps.fx[0];
    out += '\t'; out += drEsc(fx0.type);
    out += '\t'; out += drEsc(fx0.state.data);
    out += '\t'; out += drEsc(fx0.state.ins);
    out += '\t';
    for (size_t k = 0; k < fx0.state.params.size(); ++k) { if (k) out += ' '; out += std::to_string(fx0.state.params[k]); }
    out += '\n';
    for (size_t si=1; si<ps.fx.size(); ++si) {
      const auto& fx = ps.fx[si]; if (fx.type.empty()) continue;
      out += "FX\t" + std::to_string(i) + "\t" + std::to_string(si) + "\t" + drEsc(fx.type) + "\t" + drEsc(fx.state.data) + "\t" + drEsc(fx.state.ins) + "\t";
      for (size_t k=0;k<fx.state.params.size();++k){ if(k) out+=' '; out+=std::to_string(fx.state.params[k]); }
      out += '\n';
    }
  }
  return out;
}

class DrumRackGen final : public Generator {
 public:
  DrumRackGen() {
    pads_.resize(pp::kDrumRackPads);
    for (auto& p : pads_) {
      p.cfg.type = "gl.sampler";
      p.cfg.state = defaultPluginState("gl.sampler");
      p.child = createGenerator("gl.sampler");
    }
  }

  void prepareHost(const PluginState& state, double sampleRate) override {
    sr_ = sampleRate > 0 ? sampleRate : sr_;
    auto cfgs = drParseData(state.data);
    for (int i = 0; i < pp::kDrumRackPads && i < static_cast<int>(pads_.size()); ++i) {
      auto& pad = pads_[static_cast<size_t>(i)];
      const auto& cfg = cfgs[static_cast<size_t>(i)];
      std::vector<std::string> oldFxTypes;
      oldFxTypes.reserve(pad.cfg.fx.size());
      for (const auto& fx : pad.cfg.fx) oldFxTypes.push_back(fx.type);
      const std::string want = cfg.type.empty() ? "gl.sampler" : cfg.type;
      const bool needRebuild = !pad.child || pad.childType != want;
      pad.cfg = cfg;
      if (needRebuild) {
        auto child = createGenerator(want);
        pad.childType = want;
        if (!child) {
          child = createGenerator("gl.sampler");
          pad.childType = "gl.sampler";
          pad.cfg.type = "gl.sampler";
          pad.cfg.state = defaultPluginState("gl.sampler");
        }
        pad.child = std::move(child);
      }
      if (pad.child) pad.child->prepareHost(pad.cfg.state, sampleRate);
      // fx
      pad.fx.resize(cfg.fx.size());
      for (size_t si=0; si<cfg.fx.size(); ++si) {
        const auto& slot = cfg.fx[si];
        if (slot.type.empty()) { pad.fx[si].reset(); continue; }
        if (!pad.fx[si] || si >= oldFxTypes.size() || oldFxTypes[si] != slot.type) {
          pad.fx[si] = createEffect(slot.type);
        }
        if (pad.fx[si]) pad.fx[si]->prepareHost(slot.state, sampleRate);
      }
    }
  }

  void configure(const PluginState& s, const ChannelAux& aux, const ProcessContext& ctx) override {
    state_ = &s;
    hostAux_ = &aux;
    ctx_ = ctx;
    sr_ = ctx.sampleRate > 0 ? ctx.sampleRate : 44100.0;
    vol_ = param(s, pp::DRVolume, 0.8f);
    macroVals_.fill(0.0f);
    // parse macros
    {
      size_t pos=0; while(pos<s.data.size()){ size_t eol=s.data.find('\n',pos); if(eol==std::string::npos) eol=s.data.size(); std::string line=s.data.substr(pos,eol-pos); pos=eol+1;
        if (line.rfind("M\t",0)==0){ const std::string pstr=line.substr(2); size_t p2=0; int mi=0; while(p2<pstr.size()&&mi<8){ while(p2<pstr.size()&&pstr[p2]==' ')++p2; if(p2>=pstr.size())break; size_t q=p2; while(q<pstr.size()&&pstr[q]!=' ')++q; macroVals_[mi++]=std::strtof(pstr.substr(p2,q-p2).c_str(),nullptr); p2=q; } }
      }
    }
    auto cfgs = drParseData(s.data);
    bool anySolo = false;
    for (int i = 0; i < pp::kDrumRackPads; ++i) if (param(s, pp::drPad(i, pp::DRSolo)) >= 0.5f) anySolo = true;
    anySolo_ = anySolo;
    for (int i = 0; i < pp::kDrumRackPads; ++i) {
      auto& pad = pads_[static_cast<size_t>(i)];
      pad.note = padNote(s, i);
      pad.gain = param(s, pp::drPad(i, pp::DRGain), 0.8f);
      pad.pan = param(s, pp::drPad(i, pp::DRPan), 0.0f);
      pad.tune = param(s, pp::drPad(i, pp::DRTune), 0.0f);
      pad.decaySec = param(s, pp::drPad(i, pp::DRDecay), 10.0f);
      pad.choke = static_cast<int>(std::lround(param(s, pp::drPad(i, pp::DRChoke), 0.0f)));
      pad.mute = param(s, pp::drPad(i, pp::DRMute)) >= 0.5f;
      pad.solo = param(s, pp::drPad(i, pp::DRSolo)) >= 0.5f;
      const auto& cfg = cfgs[static_cast<size_t>(i)];
      const bool needRebuild = !pad.child || pad.cfg.type != cfg.type;
      pad.cfg = cfg;
      if (needRebuild) {
        // Defer heavy creation to prepareHost (UI/program-build thread). Keep old child until then.
        // But ensure there's at least a sampler so pad can still play.
        if (!pad.child) {
          pad.child = createGenerator("gl.sampler");
          if (pad.child) pad.child->prepareHost(pad.cfg.state, sr_);
        }
      }
      // fx: do not rebuild/create here (audio thread); prepareHost handles rebuild.
      // Just keep cfg in sync (pad.cfg already set).
      pad.childAux = makeChildAux(i, aux, pad.cfg.state);
    }
    // Apply macro mappings: MAP\tmacro\tpad\tfield\tmin\tmax
    {
      size_t pos=0; while(pos<s.data.size()){ size_t eol=s.data.find('\n',pos); if(eol==std::string::npos) eol=s.data.size(); std::string line=s.data.substr(pos,eol-pos); pos=eol+1;
        if (line.rfind("MAP\t",0)!=0) continue;
        std::vector<std::string> parts; size_t st=0; while(st<=line.size()){ size_t tab=line.find('\t',st); if(tab==std::string::npos){ parts.push_back(line.substr(st)); break; } parts.push_back(line.substr(st,tab-st)); st=tab+1; }
        if (parts.size()<6) continue;
        int m=std::atoi(parts[1].c_str()), p=std::atoi(parts[2].c_str()), f=std::atoi(parts[3].c_str());
        float mn=std::strtof(parts[4].c_str(),nullptr), mx=std::strtof(parts[5].c_str(),nullptr);
        if (m<0||m>=8||p<0||p>=pp::kDrumRackPads) continue;
        float v = mn + (mx-mn)*std::clamp(macroVals_[(size_t)m],0.0f,1.0f);
        auto& pad = pads_[(size_t)p];
        if (f==0) pad.gain = v;
        else if (f==1) pad.pan = std::clamp(v,-1.0f,1.0f);
        else if (f==2) pad.tune = v;
        else if (f==3) pad.decaySec = v;
        else if (f>=100 && f<200) {
          int pi = f-100; if (pi >= 0) { if ((size_t)pi >= pad.cfg.state.params.size()) pad.cfg.state.params.resize((size_t)pi+1); pad.cfg.state.params[(size_t)pi]=v; }
        } else if (f>=200 && f<300) {
          int pi = f-200; if (pi >= 0 && !pad.cfg.fx.empty()) { if ((size_t)pi >= pad.cfg.fx[0].state.params.size()) pad.cfg.fx[0].state.params.resize((size_t)pi+1); pad.cfg.fx[0].state.params[(size_t)pi]=v; }
        } else if (f>=300) {
          int rel = f-300; int slot = rel/100; int pi = rel%100;
          if (slot>=0 && (size_t)slot < pad.cfg.fx.size()) { if ((size_t)pi >= pad.cfg.fx[slot].state.params.size()) pad.cfg.fx[slot].state.params.resize((size_t)pi+1); pad.cfg.fx[slot].state.params[(size_t)pi]=v; }
        }
      }
    }
  }

  void onNoteOnEx(uint32_t id, double pitch, float vel, const NoteProps& np) override {
    int note = static_cast<int>(std::lround(pitch - static_cast<double>(np.detune)));
    for (int i = 0; i < pp::kDrumRackPads; ++i) triggerPad(i, note, id, pitch, vel, np);
  }
  void onNoteOn(uint32_t id, double pitch, float vel) override {
    int note = static_cast<int>(std::lround(pitch));
    NoteProps np{};
    for (int i = 0; i < pp::kDrumRackPads; ++i) triggerPad(i, note, id, pitch, vel, np);
  }
  void onNoteOff(uint32_t id) override {
    for (auto& pad : pads_) {
      if (pad.child) pad.child->noteOff(id, 0);
    }
  }

  bool active() const override {
    for (const auto& p : pads_) {
      if (p.envOn) return true;
      if (p.child && p.child->active()) return true;
    }
    return false;
  }

  void onAllOff() override {
    for (auto& p : pads_) if (p.child) p.child->allNotesOff(0);
  }
  void onKill() override {
    for (auto& p : pads_) { if (p.child) p.child->kill(); for (auto& fx : p.fx) if (fx) fx->reset(); p.env = 0.0f; p.envOn = false; }
  }

  void render(float* L, float* R, int n) override {
    if (n <= 0) return;
    const int nn = n;
    if (static_cast<int>(mixL_.size()) < nn) { mixL_.assign(static_cast<size_t>(nn), 0.0f); mixR_.assign(static_cast<size_t>(nn), 0.0f); tmpL_.assign(static_cast<size_t>(nn), 0.0f); tmpR_.assign(static_cast<size_t>(nn), 0.0f); }
    std::fill(mixL_.begin(), mixL_.begin() + nn, 0.0f);
    std::fill(mixR_.begin(), mixR_.begin() + nn, 0.0f);
    for (auto& pad : pads_) {
      if (!pad.child) continue;
      if (!pad.envOn && !pad.child->active()) continue;
      std::fill(tmpL_.begin(), tmpL_.begin() + nn, 0.0f);
      std::fill(tmpR_.begin(), tmpR_.begin() + nn, 0.0f);
      // configure child with current pad state / aux mapping
      // (note: configure already called in configure(); we call lightweight per-block only when needed)
      pad.child->process(pad.cfg.state, pad.childAux, ctx_, tmpL_.data(), tmpR_.data(), nn);
      for (size_t si=0; si<pad.fx.size() && si<pad.cfg.fx.size(); ++si) {
        if (pad.fx[si] && !pad.cfg.fx[si].type.empty()) {
          ChannelAux fxAux;
          pad.fx[si]->processAux(pad.cfg.fx[si].state, fxAux, ctx_, tmpL_.data(), tmpR_.data(), nn);
        }
      }
      const float g = pad.gain * vol_;
      const float pan = std::clamp(pad.pan, -1.0f, 1.0f);
      const float lg = g * (pan > 0.0f ? 1.0f - pan : 1.0f);
      const float rg = g * (pan < 0.0f ? 1.0f + pan : 1.0f);
      float peak = 0.0f;
      bool silentPad = pad.mute || (anySolo_ && !pad.solo);
      for (int i = 0; i < nn; ++i) {
        float env = pad.env;
        if (pad.envOn) {
          env *= pad.envCoef;
          if (env < 1e-5f) { env = 0.0f; pad.envOn = false; pad.child->allNotesOff(0); }
          pad.env = env;
        }
        const float sl = tmpL_[static_cast<size_t>(i)] * env;
        const float sr = tmpR_[static_cast<size_t>(i)] * env;
        const float a = std::max(std::fabs(sl), std::fabs(sr));
        if (a > peak) peak = a;
        if (!silentPad) {
          mixL_[static_cast<size_t>(i)] += sl * lg;
          mixR_[static_cast<size_t>(i)] += sr * rg;
        }
      }
      pad.meter = silentPad ? 0.0f : peak * g;
      // if decay envelope finished and child inactive, mark off
      if (!pad.envOn && !pad.child->active()) pad.env = 0.0f;
    }
    for (int i = 0; i < nn; ++i) { L[i] += mixL_[static_cast<size_t>(i)]; R[i] += mixR_[static_cast<size_t>(i)]; }
  }

 private:
  struct PadRt {
    DrumRackPadState cfg;
    std::string childType = "gl.sampler";
    std::unique_ptr<Generator> child;
    std::vector<std::unique_ptr<Effect>> fx;
    ChannelAux childAux;
    int note = 36;
    float gain = 0.8f, pan = 0.0f, tune = 0.0f, decaySec = 10.0f;
    int choke = 0;
    bool mute = false, solo = false;
    float env = 0.0f;
    float envCoef = 1.0f;
    bool envOn = false;
    float meter = 0.0f;
  };

  static float param(const PluginState& s, int i, float dflt = 0.0f) {
    return i >= 0 && i < static_cast<int>(s.params.size()) ? s.params[static_cast<size_t>(i)] : dflt;
  }
  static int padNote(const PluginState& s, int pad) {
    const int n = static_cast<int>(std::lround(param(s, pp::drPad(pad, pp::DRNote), -1)));
    if (n >= 0) return std::clamp(n, 0, 127);
    return std::clamp(48 + pad, 0, 127); // 64 unique pads: C3 upward, 16 per bank
  }
  static ChannelAux makeChildAux(int pad, const ChannelAux& host, const PluginState& childState) {
    ChannelAux a;
    // Map sample(0) to this pad's sample slot for sampler-like children.
    a.samples.resize(1);
    a.samples[0] = host.sample(static_cast<size_t>(pad));
    a.ins = host.ins;
    // Keep custom null; child-specific custom aux (if any) is not proxied in v1.
    (void)childState;
    return a;
  }
  void triggerPad(int padIdx, int note, uint32_t id, double pitch, float vel, const NoteProps& np) {
    auto& pad = pads_[static_cast<size_t>(padIdx)];
    if (note != pad.note || !pad.child) return;
    if (pad.mute) return;
    if (anySolo_ && !pad.solo) return;
    if (pad.choke > 0) {
      for (int j = 0; j < pp::kDrumRackPads; ++j) {
        if (j == padIdx) continue;
        auto& o = pads_[static_cast<size_t>(j)];
        if (o.choke == pad.choke && o.child) {
          o.child->allNotesOff(0);
          o.env = 0.0f;
          o.envOn = false;
        }
      }
    }
    pad.env = 1.0f;
    pad.envOn = pad.decaySec < 29.9f;
    if (pad.envOn) {
      const double tau = std::max(0.001, static_cast<double>(pad.decaySec));
      pad.envCoef = static_cast<float>(std::exp(-6.90775527898 / (tau * sr_))); // decay to ~0.001
    } else {
      pad.envCoef = 1.0f;
    }
    pad.child->allNotesOff(0);
    NoteProps cnp = np;
    cnp.detune = static_cast<float>(static_cast<double>(np.detune) + pad.tune);
    pad.child->noteOn(id, pitch + pad.tune, vel, 0, cnp);
  }

  std::vector<PadRt> pads_;
  const PluginState* state_ = nullptr;
  const ChannelAux* hostAux_ = nullptr;
  ProcessContext ctx_{};
  double sr_ = 44100.0;
  float vol_ = 0.8f;
  bool anySolo_ = false;
  std::vector<float> mixL_, mixR_, tmpL_, tmpR_;
  std::array<float,8> macroVals_{};
};
}  // namespace

std::unique_ptr<Generator> createGenerator(const std::string& type);  // Generators.cpp

std::unique_ptr<Generator> createGeneratorW2(const std::string& type) {
  if (type == "gl.pads") return std::make_unique<PadsGen>();
  if (type == "gl.fm") return std::make_unique<FmGen>();
  if (type == "gl.acid") return std::make_unique<AcidGen>();
  if (type == "gl.keys") return std::make_unique<KeysGen>();
  if (type == "gl.slicer") return std::make_unique<SlicerGen>();
  if (type == "gl.granular") return std::make_unique<GranularGen>();
  if (type == "gl.midiout") return std::make_unique<MidiOutGen>();
  if (type == "gl.drumrack") return std::make_unique<DrumRackGen>();
  return nullptr;
}

}  // namespace gl
