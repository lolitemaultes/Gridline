// Gridline — mixer insert effect runtime. One instance per occupied slot,
// used only by the audio thread (or the offline renderer).
#pragma once
#include <memory>
#include <string>
#include "../core/PluginInfo.h"
#include "Generators.h"  // ProcessContext

namespace gl {

// Extra audio connections of a mixer slot, set by the engine before every
// processAux() call (all null when unused). Buffers hold the block's frames.
struct SideIo {
  const float* scL = nullptr;  // sidechain input of the slot's mixer track
  const float* scR = nullptr;
  float* sendL = nullptr;      // destination for send effects (added to)
  float* sendR = nullptr;
  const float* recvL = nullptr;  // named audio bus for return effects
  const float* recvR = nullptr;
  float* multiL[kMaxSendOutputs] = {};  // PluginInfo::sendParams outputs (added to; null = unrouted)
  float* multiR[kMaxSendOutputs] = {};
};

class Effect {
 public:
  virtual ~Effect() = default;
  // In-place stereo processing of n frames.
  virtual void process(const PluginState& state, const ProcessContext& ctx, float* L, float* R, int n) = 0;
  // Same with the slot's prepared data (impulse responses etc., see packs::prepareAux).
  // The engine calls this one; effects that need aux data override it.
  virtual void processAux(const PluginState& state, const ChannelAux& aux, const ProcessContext& ctx, float* L, float* R,
                          int n) {
    (void)aux;
    process(state, ctx, L, R, n);
  }
  virtual void reset() = 0;
  // True when a parameter can change at a frame inside a block (ProcessContext::steps).
  virtual bool takesParamSteps() const { return false; }
  // K-480 S6a: a surround bed (the Master or a surround bus of a 5.1 / 7.1 song) through this effect,
  // linked: one detector over every channel but the LFE, one gain on all of them. prepareBed (UI thread,
  // the builder): true when the effect can; it allocates what it needs for spatial::kMaxBed planes once
  // (later calls change nothing, so a running Program never sees it move). processBed (audio thread, only
  // after prepareBed said true): in place over planes[0..nch), `lfe` the LFE plane (-1: none). Effects
  // that say false run as copies per channel pair instead (AudioEngine::runSlotOnBed).
  virtual bool prepareBed() { return false; }
  virtual void processBed(const PluginState& state, const ProcessContext& ctx, float* const* planes, int nch, int lfe, int n) {
    (void)state, (void)ctx, (void)planes, (void)nch, (void)lfe, (void)n;
  }
  // K-476 M3: as Generator::linkBase (a board source moved parameter `param` around `base`).
  virtual void linkBase(int param, float base) {
    (void)param;
    (void)base;
  }
  // J-110: the user's Stop (transport button, Space, a MIDI / remote / host
  // Stop; also a focus loss's release): end the playback this effect started
  // itself (an editor's Play, a free-running bar repeat). Its tails and other
  // state stay; reset() is the panic. Audio thread: no allocation, no locks.
  virtual void stopSound() {}
  // J-112: the effect is making sound through its own playback right now
  // (an editor's Play in the slot, a free-running bar repeat), so Play with
  // the transport stopped calls stopSound() instead of starting the song.
  // Audio thread, after a block.
  virtual bool ownPlayback() const { return false; }
  // GitHub #66: may the engine leave this effect out while it is fed silence, the transport is
  // stopped and its output has stayed inaudible (hosted plugins that take no notes)? Audio thread.
  virtual bool restsWhenFaint() const { return false; }
  // K-546: a hosted plugin's rest while the transport plays: frames of exact silence in (side input
  // included) and out after which the engine may leave it out (its reported tail and a hold), -1: never.
  // Audio thread, cheap.
  virtual int restFramesNow() const { return -1; }
  // K-546: the effect has something to take in the coming block (a parameter change, an event): it runs
  // even when it could rest. Audio thread, no allocation, no locks.
  virtual bool wantsBlock(const PluginState& state) const {
    (void)state;
    return false;
  }
  // K-142 (0.7.8): the engine left this effect out of a block of n frames (it rests: K-64 on exact
  // silence, GitHub #66 by the faint rule, or its whole track at rest). Move on whatever runs by
  // itself (LFOs, clocks, pitch engines, smoothers, a faint tail) exactly as n frames of silence
  // through processAux() with these arguments would have, so it sounds after the rest as if it had
  // never rested (see EffectRest.h). Audio thread, realtime only (renders never leave an effect
  // out). The default: nothing moves by itself (its whole state is its signal).
  virtual void rested(const PluginState& state, const ChannelAux& aux, const ProcessContext& ctx, int n) {
    (void)state;
    (void)aux;
    (void)ctx;
    (void)n;
    restedIsNoop_ = true;
  }
  // K-142e: true when rested() is either a no-op (base rested() ran) or settled onto O(1) clocks
  // that restedLong(int64_t) catches up on wakeup in O(1) time. Subclasses with per-sample
  // restRenderFx leave this false until settled so whole-graph deep sleep never skips them.
  virtual bool canDeferRest(const PluginState& state, const ProcessContext& ctx) const {
    (void)state;
    (void)ctx;
    return restedIsNoop_;
  }
  virtual void restedLong(const PluginState& state, const ChannelAux& aux, const ProcessContext& ctx, int64_t n) {
    (void)state;
    (void)aux;
    (void)ctx;
    (void)n;
  }
  // K-142 (0.7.8 close): whether rested() now moves only its clocks (its signal state has settled to
  // zero), not an unheard render. For the tests; false where an effect has no such stage.
  virtual bool restSettled() const { return false; }
  // K-142 (0.7.8): frames its output may stay inaudible and still sound again with nothing coming in
  // (the longest echo of a delay at its current time): the faint rule holds at least this long
  // before it rests, and sound after such a gap is not counted as sound of its own. Audio thread.
  virtual int faintGap() const { return 0; }
  // Gain reduction etc. for the UI (dB, <= 0); 0 when not applicable.
  virtual float meter() const { return 0.0f; }
  // Additional per-band meters (e.g. multiband gain reduction); returns count written.
  virtual int meters(float* out, int max) const {
    (void)out;
    (void)max;
    return 0;
  }
  // Detector input level in dB (dynamics editors draw it on the transfer curve).
  virtual float inputLevel() const { return -120.0f; }
  // Sidechain / send / return buffers for the next processAux() (default: ignored).
  virtual void setSideIo(const SideIo& io) { (void)io; }
  // K-101: an effect that writes to a device output pair of its own (Hardware Insert's send):
  // pair k of ProcessContext::directOutPairs and its frames of the last process() call. The
  // engine adds them to that pair after the mixer (see Generator::directOutput).
  virtual bool directOutput(int& pair, const float*& L, const float*& R) const {
    (void)pair;
    (void)L;
    (void)R;
    return false;
  }
  // Hosted plugins: see Generator::prepareHost (UI thread, every Program build).
  virtual void prepareHost(const PluginState& state, double sampleRate) {
    (void)state;
    (void)sampleRate;
  }
  // Processing latency in samples (for plugin delay compensation): the live
  // value reported by hosted plugins. Built-in effects report through
  // latencyFor() instead; this returns 0 for them.
  virtual int latencySamples() const { return 0; }
  // Latency (samples) this effect adds to its input when it runs with `state`
  // at `sampleRate` — the delay of a unit impulse through the wet path (and the
  // dry path, which latent effects align internally). Called on the UI thread
  // whenever a Program is built (plugin delay compensation), so it must be a
  // pure function of its arguments and must not touch audio-thread state.
  // Effects whose latency depends on their settings (linear-phase modes,
  // look-ahead, oversampling, FFT sizes) override it; the default forwards
  // latencySamples() so hosted plugins report their own value.
  virtual int latencyFor(const PluginState& state, double sampleRate) const {
    (void)state;
    (void)sampleRate;
    return latencySamples();
  }
  // UI thread, Program build: true when this instance must be replaced (see Generator::stale).
  virtual bool stale() const { return false; }
  // K-400b: true when this effect, with `state`, is meant to be monitored through while recording
  // (a live pitch corrector's few ms): low-latency monitoring keeps it in the path even though it
  // reports a latency. Called on the UI thread with latencyFor().
  virtual bool liveMonitorSafe(const PluginState& state, double sampleRate) const {
    (void)state;
    (void)sampleRate;
    return false;
  }
  // Controller effects: current control outputs (0..1), as listed in
  // PluginInfo::outputs. Returns how many were written. Read after processAux().
  virtual int controlOutputs(float* out, int max) const {
    (void)out;
    (void)max;
    return 0;
  }

 private:
  bool restedIsNoop_ = false;  // K-142e: set when base rested() runs (not overridden)
};

std::unique_ptr<Effect> createEffect(const std::string& type);
// K-471 P7 (tests): the delay lines of the built-in effects (Delay and the others built on the same line)
// a reset zeroed since resetEffectLineClears().
uint64_t effectLineClears();
void resetEffectLineClears();
// Tests: an extra factory consulted before the built-in ones (nullptr clears).
// Lets engine tests insert synthetic effects (e.g. a pure latent delay).
using EffectFactory = std::unique_ptr<Effect> (*)(const std::string& type);
void setTestEffectFactory(EffectFactory f);
EffectFactory testEffectFactory();  // the factory set above (nullptr when none)
// Latency of `type` with `state` at `sampleRate`, from a scratch instance
// (UI thread; 0 for unknown types). Editors and the mixer readout use it.
int effectLatency(const PluginState& state, double sampleRate);
// Waveshaper transfer function (shared with its editor).
double waveshaperCurve(const PluginState& s, double x);
// Analyzer (gl.analyzer): lock-free read of the newest stereo L/R frames (false if unavailable).
bool analyzerReadStereo(const Effect* fx, float* outL, float* outR, size_t n, size_t* written = nullptr);

}  // namespace gl
