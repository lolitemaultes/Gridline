// Gridline - "autox" pack: the running effect (see autox.h and autox_core.h).
#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <string>
#include "../Packs.h"
#include "autox.h"
#include "autox_core.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::autox {

namespace {

struct Telemetry {
  std::atomic<bool> voiced{false};
  std::atomic<float> sung{0}, output{0}, correction{0}, liveDelayMs{0};
  std::atomic<int> target{-1}, latency{0}, histHead{0};
  std::atomic<float> histSung[kHistory], histOut[kHistory];
  std::atomic<float> pcSeconds[12];
  mutable std::atomic<bool> forgetHeard{false};  // the editor asks; the audio thread clears
  Telemetry() {
    for (int k = 0; k < kHistory; ++k) histSung[k].store(0), histOut[k].store(0);
    for (auto& v : pcSeconds) v.store(0);
  }
};

double par(const PluginState& s, int k, double def) {
  return static_cast<size_t>(k) < s.params.size() ? static_cast<double>(s.params[static_cast<size_t>(k)]) : def;
}
int ipar(const PluginState& s, int k, int def) { return static_cast<int>(std::lround(par(s, k, def))); }

class AutoxFx final : public Effect {
 public:
  void process(const PluginState& st, const ProcessContext& ctx, float* L, float* R, int n) override {
    const double sr = ctx.sampleRate;
    const int voice = std::clamp(ipar(st, AxVoice, VcAltoTenor), 0, VcCount - 1);
    const int engine = std::clamp(ipar(st, AxEngine, EnLive), 0, EnCount - 1);
    if (!proc_.configured(sr, kVoiceLo[voice], kVoiceHi[voice], engine)) {
      proc_.configure(sr, kVoiceLo[voice], kVoiceHi[voice], engine);
      fmin_ = kVoiceLo[voice], fmax_ = kVoiceHi[voice], engine_ = engine;
    }
    core::Settings s;
    const int key = std::clamp(ipar(st, AxKey, 0), 0, 11), scale = std::clamp(ipar(st, AxScale, 0), 0, kScaleCount - 1);
    const uint16_t ownPcs = scalePitchClasses(key, scale);
    // K-477 H5: Key from the song (song mode): the key at the playhead, and with Song chords the chord's
    // tones preferred. A change waits for the next note (unvoiced input) or kKeyChangeHoldS, never a jump
    // at once in the middle of a note.
    uint16_t wantScale = ownPcs, wantPrefer = 0;
    const int keyFrom = std::clamp(ipar(st, AxKeyFrom, KfOwn), 0, KfCount - 1);
    if (keyFrom != KfOwn && ctx.harmony) {
      if (const HarmonySpan* sp = ctx.harmonyAt(ctx.tick)) {
        if (sp->hasKey()) wantScale = sp->keyMask;
        if (keyFrom == KfSongChords && sp->hasChord()) {
          wantPrefer = sp->pcMask;
          wantScale = static_cast<uint16_t>((sp->hasKey() ? sp->keyMask : 0) | sp->pcMask);
        }
      }
    }
    if (wantScale != songScale_ || wantPrefer != songPrefer_) {
      if (wantScale != pendScale_ || wantPrefer != pendPrefer_) pendScale_ = wantScale, pendPrefer_ = wantPrefer, pendAge_ = 0;
      if (!haveSong_ || !proc_.controller().voiced() || pendAge_ >= kKeyChangeHoldS * sr) {
        songScale_ = wantScale, songPrefer_ = wantPrefer, haveSong_ = true;
      } else {
        pendAge_ += n;
      }
    }
    const uint16_t scalePcs = keyFrom == KfOwn ? ownPcs : songScale_;
    s.tunePcs = s.passPcs = 0;
    for (int k = 0; k < 12; ++k) {
      const int e = effectiveNoteState(ipar(st, AxNote0 + k, NsScale), scalePcs, k);
      if (e == NsTune) s.tunePcs = static_cast<uint16_t>(s.tunePcs | (1 << k));
      if (e == NsPass) s.passPcs = static_cast<uint16_t>(s.passPcs | (1 << k));
    }
    s.midiTargets = ipar(st, AxMidiTargets, 0) != 0;
    s.midiOctave = ipar(st, AxMidiOctave, 0) != 0;
    if (s.midiTargets && ctx.ports) {  // notes held on any MIDI port
      const int port = std::clamp(ipar(st, AxMidiPort, -1), -1, MidiPortBus::kPorts - 1);
      for (int q = port < 0 ? 0 : port; q < (port < 0 ? MidiPortBus::kPorts : port + 1); ++q) {
        if (!ctx.ports->used[static_cast<size_t>(q)].load(std::memory_order_relaxed)) continue;
        for (int k = 0; k < 128; ++k)
          if (ctx.ports->get(q, k)) {
            s.held[k >> 6] |= uint64_t(1) << (k & 63);
            s.heldPcs = static_cast<uint16_t>(s.heldPcs | (1 << (k % 12)));
            s.anyHeld = true;
          }
      }
    }
    s.hold = ipar(st, AxHold, 0) != 0;
    s.speedMs = std::clamp(par(st, AxSpeed, 25), 1.0, 400.0);
    s.humanize = std::clamp(par(st, AxHumanize, 0), 0.0, 1.0);
    s.flexSemis = std::clamp(par(st, AxFlex, 0), 0.0, 100.0) / 100.0;
    s.natVib = std::clamp(par(st, AxNatVib, 0), -1.0, 1.0);
    s.vibDepthSemis = std::clamp(par(st, AxVibDepth, 0), 0.0, 100.0) / 100.0;
    s.vibRateHz = std::clamp(par(st, AxVibRate, 5.5), 2.0, 9.0);
    s.vibDelayS = std::clamp(par(st, AxVibDelay, 250), 0.0, 1000.0) / 1000.0;
    s.shiftSemis = std::clamp(par(st, AxTranspose, 0), -12.0, 12.0) + std::clamp(par(st, AxFine, 0), -100.0, 100.0) / 100.0;
    s.a4 = std::clamp(par(st, AxReference, 440), 415.0, 466.0);
    s.flexSmooth = ipar(st, AxFlexShape, FsDeadZone) == FsSmooth;
    for (int k = 0; k < 12; ++k) s.detune[k] = std::clamp(par(st, AxDetune0 + k, 0), -50.0, 50.0) / 100.0;
    s.vibShape = std::clamp(ipar(st, AxVibShape, VsSine), 0, static_cast<int>(VsCount) - 1);
    s.vibOnsetS = std::clamp(par(st, AxVibOnset, 150), 0.0, 1000.0) / 1000.0;
    s.vibVariation = std::clamp(par(st, AxVibVariation, 0), 0.0, 1.0);
    if (keyFrom == KfSongChords) s.preferPcs = songPrefer_, s.preferBias = kChordPreferSemis;
    core::Frame f;
    f.engine = engine;
    f.voice = voice;
    f.tracking = std::clamp(par(st, AxTracking, 0.5), 0.0, 1.0);
    f.throatSemis = engine != EnLive ? std::clamp(par(st, AxThroat, 0), -12.0, 12.0) : 0.0;
    f.keepFormants = ipar(st, AxKeepFormants, 1) != 0;
    f.mix = std::clamp(par(st, AxMix, 1), 0.0, 1.0);
    f.outGain = std::pow(10.0, std::clamp(par(st, AxOutput, 0), -24.0, 12.0) / 20.0);
    f.on = ipar(st, AxOn, 1) != 0;
    f.correctionOnly = ipar(st, AxListen, LsTuned) == LsCorrection;
    f.vibLevel = std::clamp(par(st, AxVibLevel, 0), 0.0, 1.0);
    f.vibFormant = engine != EnLive ? std::clamp(par(st, AxVibFormant, 0), 0.0, 1.0) : 0.0;
    f.harm.mode = std::clamp(ipar(st, AxHarmMode, HmOff), 0, static_cast<int>(HmCount) - 1);
    f.harm.iv[0] = gl::clampSafe(ipar(st, AxHarm1, HiThirdUp), 0, static_cast<int>(HiNone) - 1);
    f.harm.iv[1] = gl::clampSafe(ipar(st, AxHarm2, HiNone), 0, static_cast<int>(HiNone));
    f.harm.gain = std::pow(10.0, std::clamp(par(st, AxHarmLevel, -6), -24.0, 6.0) / 20.0);
    f.harm.spread = std::clamp(par(st, AxHarmSpread, 0.5), 0.0, 1.0);
    f.harm.humanize = std::clamp(par(st, AxHarmHumanize, 0.3), 0.0, 1.0);
    f.harm.scalePcs = scalePcs;
    if (f.harm.mode == HmMidi && ctx.ports) {  // the held notes, lowest first (up to two)
      int got = 0;
      const int port = std::clamp(ipar(st, AxMidiPort, -1), -1, MidiPortBus::kPorts - 1);  // K-535: honour MIDI port
      const int q0 = port < 0 ? 0 : port, q1 = port < 0 ? MidiPortBus::kPorts : port + 1;
      for (int k = 0; k < 128 && got < 2; ++k) {
        bool held = false;
        for (int q = q0; q < q1 && !held; ++q)
          held = ctx.ports->used[static_cast<size_t>(q)].load(std::memory_order_relaxed) && ctx.ports->get(q, k);
        if (held) f.harm.midiNotes[got++] = k;
      }
    }
    if (tel_.forgetHeard.exchange(false, std::memory_order_relaxed)) proc_.controller().forgetHeard();
    proc_.process(s, f, L, R, n);
    sr_ = sr;
    publish(sr, n);
  }
  void reset() override {
    if (sr_ > 0) proc_.configure(sr_, fmin_, fmax_, engine_);
    haveSong_ = false;
  }
  int latencyFor(const PluginState& st, double sampleRate) const override {
    return autox::latencyFor(std::clamp(ipar(st, AxEngine, EnLive), 0, EnCount - 1), std::clamp(ipar(st, AxVoice, VcAltoTenor), 0, VcCount - 1),
                             sampleRate);
  }
  // Live is made to sing through: low-latency monitoring keeps it (K-400b). Studio's tens of ms do not.
  bool liveMonitorSafe(const PluginState& st, double) const override { return ipar(st, AxEngine, EnLive) != EnStudio; }  // Live and Live HQ
  const Telemetry& telemetry() const { return tel_; }
  void forgetHeard() { tel_.forgetHeard.store(true, std::memory_order_relaxed); }

 private:
  // K-477 H5: the song key / chord in use, and a change waiting for the next note
  uint16_t songScale_ = 0xFFF, songPrefer_ = 0, pendScale_ = 0xFFF, pendPrefer_ = 0;
  double pendAge_ = 0;
  bool haveSong_ = false;
  void publish(double sr, int n) {
    const core::Controller& c = proc_.controller();
    const bool v = c.voiced();
    const float sung = v ? static_cast<float>(c.sung()) : 0.f;
    const float out = v ? static_cast<float>(c.sung() + proc_.lastShift()) : 0.f;
    tel_.voiced.store(v, std::memory_order_relaxed);
    tel_.sung.store(sung, std::memory_order_relaxed);
    tel_.output.store(out, std::memory_order_relaxed);
    tel_.target.store(v ? c.target() : -1, std::memory_order_relaxed);
    tel_.correction.store(static_cast<float>(c.applied() * 100.0), std::memory_order_relaxed);
    tel_.latency.store(proc_.latency(), std::memory_order_relaxed);
    tel_.liveDelayMs.store(static_cast<float>(proc_.liveDelay() * 1000.0 / sr), std::memory_order_relaxed);
    sinceHist_ += n;
    {
      const double* h = c.heard();
      for (int k = 0; k < 12; ++k) tel_.pcSeconds[k].store(static_cast<float>(h[k]), std::memory_order_relaxed);
    }
    const int step = static_cast<int>(sr * 0.01);
    while (sinceHist_ >= step) {
      sinceHist_ -= step;
      const int h = (tel_.histHead.load(std::memory_order_relaxed) + 1) % kHistory;
      tel_.histSung[h].store(sung, std::memory_order_relaxed);
      tel_.histOut[h].store(out, std::memory_order_relaxed);
      tel_.histHead.store(h, std::memory_order_relaxed);
    }
    sr_ = sr;
  }
  core::Processor proc_;
  Telemetry tel_;
  double sr_ = 0, fmin_ = 0, fmax_ = 0;
  int engine_ = 0, sinceHist_ = 0;
};

}  // namespace

int latencyFor(int engine, int voice, double sampleRate) {
  if (sampleRate <= 0) return 0;
  const int v = std::clamp(voice, 0, VcCount - 1);
  if (engine == EnLiveHq) return core::Studio::lowLatency(sampleRate, kVoiceLo[v], kVoiceHi[v]);
  if (engine != EnStudio) return core::LiveShifter::restDelay(sampleRate, kVoiceLo[v], kVoiceHi[v]);
  return core::Studio::latency(sampleRate, kVoiceLo[v]);
}

bool liveView(const Effect* fx, Live& out) {
  const auto* a = dynamic_cast<const AutoxFx*>(fx);
  if (!a) return false;
  const Telemetry& t = a->telemetry();
  out.voiced = t.voiced.load(std::memory_order_relaxed);
  out.sung = t.sung.load(std::memory_order_relaxed);
  out.output = t.output.load(std::memory_order_relaxed);
  out.target = t.target.load(std::memory_order_relaxed);
  out.correction = t.correction.load(std::memory_order_relaxed);
  out.latency = t.latency.load(std::memory_order_relaxed);
  out.liveDelayMs = t.liveDelayMs.load(std::memory_order_relaxed);
  out.histHead = t.histHead.load(std::memory_order_relaxed);
  for (int k = 0; k < kHistory; ++k) {
    out.histSung[k] = t.histSung[k].load(std::memory_order_relaxed);
    out.histOut[k] = t.histOut[k].load(std::memory_order_relaxed);
  }
  for (int k = 0; k < 12; ++k) out.pcSeconds[k] = t.pcSeconds[k].load(std::memory_order_relaxed);
  return true;
}

void resetHeardKey(Effect* fx) {
  if (auto* a = dynamic_cast<AutoxFx*>(fx)) a->forgetHeard();
}

bool guessKey(const float* pc, int& key, int& scale, float& share) {
  double total = 0;
  for (int k = 0; k < 12; ++k) total += pc[k];
  if (total < 3.0) return false;
  double best = -1;
  for (int sc : {1, 2})  // major, natural minor
    for (int k = 0; k < 12; ++k) {
      const uint16_t pcs = scalePitchClasses(k, sc);
      double in = 0;
      for (int q = 0; q < 12; ++q)
        if ((pcs >> q) & 1) in += pc[q];
      // a major key and its relative minor share their notes: the tonic and its fifth decide
      const double tonic = (pc[k] + 0.5 * pc[(k + 7) % 12] + 0.25 * pc[(k + (sc == 1 ? 4 : 3)) % 12]) / total;
      const double score = in / total + 0.15 * tonic;
      if (score > best) best = score, key = k, scale = sc, share = static_cast<float>(in / total);
    }
  return true;
}

int harmonySemis(int note, int interval, uint16_t scalePcs) { return core::harmonyInterval(note, interval, scalePcs); }

// ------------------------------------------------------------------ pack entry points

std::unique_ptr<Generator> createGenerator(const std::string&) { return nullptr; }

std::unique_ptr<Effect> createEffect(const std::string& type) {
  if (type == kType) return std::make_unique<AutoxFx>();
  return nullptr;
}

bool prepareAux(const PluginState&, ChannelAux&) { return false; }

}  // namespace gl::packs::autox
