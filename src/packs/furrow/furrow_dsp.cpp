// Gridline - K-541 Furrow (gl.furrow): the effect around the engine (furrow_engine.h).
// Glide and Shift with every restart, layers, comb offset, feedback, kept bands, levels, the trigger, the
// LFOs and the effects.
#include <atomic>
#include <cstring>
#include <type_traits>
#include "../../core/Lfo.h"
#include "../../engine/Denormals.h"
#include "../../engine/EffectRest.h"
#include "../../engine/Effects.h"
#include "../../engine/Generators.h"
#include "../Packs.h"
#include "furrow.h"
#include "furrow_engine.h"
#include "furrow_mod.h"
#include "furrow_view.h"

namespace gl::packs::furrow {

namespace {

class FurrowFx final : public Effect {
 public:
  FurrowFx() { reset(); }
  void reset() override {
    started_ = false;
    engine_.reset(rate_);
    detector_.reset();
    mod_.reset();
    extra_ = 0;
    hit_ = note_ = false;
    key_ = -1;
  }
  void setSideIo(const SideIo& io) override { side_ = io; }
  // An echo of the feedback comes back after its time: the engine must not take that gap for the end.
  int faintGap() const override { return echo_; }

  void process(const PluginState& st, const ProcessContext& ctx, float* L, float* R, int n) override { render(st, nullptr, ctx, L, R, n); }
  void processAux(const PluginState& st, const ChannelAux& aux, const ProcessContext& ctx, float* L, float* R, int n) override {
    render(st, dynamic_cast<const ModAux*>(aux.custom.get()), ctx, L, R, n);
  }

  // Its state is its signal, so it rests once the last echo is gone. The motion goes on meanwhile.
  bool restsWhenFaint() const override { return true; }
  void rested(const PluginState& st, const ChannelAux& aux, const ProcessContext& ctx, int n) override { restRenderFx(*this, st, aux, ctx, n); }

  void look(Live& out) const { seen_.read(out); }
  void look(Hits& out) const {
    watched_.store(static_cast<int>(rate_.load(std::memory_order_relaxed)), std::memory_order_relaxed);  // (for one more second)
    trace_.read(out);
  }

 private:
  // The last block's Live for the editor: the audio thread writes, the UI reads and tries again when a write came between.
  class Seen {
   public:
    void write(const Live& l) {
      std::array<uint64_t, kWords> v{};
      std::memcpy(v.data(), &l, sizeof l);
      const uint32_t n = turn_.load(std::memory_order_relaxed);
      turn_.store(n + 1, std::memory_order_relaxed);
      std::atomic_thread_fence(std::memory_order_release);
      for (size_t i = 0; i < kWords; ++i) at_[i].store(v[i], std::memory_order_relaxed);
      turn_.store(n + 2, std::memory_order_release);
    }
    void read(Live& l) const {
      std::array<uint64_t, kWords> v{};
      for (int tries = 0; tries < 8; ++tries) {
        const uint32_t n = turn_.load(std::memory_order_acquire);
        for (size_t i = 0; i < kWords; ++i) v[i] = at_[i].load(std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_acquire);
        if (!(n & 1) && turn_.load(std::memory_order_relaxed) == n) break;
      }
      std::memcpy(static_cast<void*>(&l), v.data(), sizeof l);
    }

   private:
    static_assert(std::is_trivially_copyable_v<Live> && sizeof(Live) % sizeof(uint64_t) == 0);
    static constexpr size_t kWords = sizeof(Live) / sizeof(uint64_t);
    std::array<std::atomic<uint64_t>, kWords> at_{};
    std::atomic<uint32_t> turn_{0};
  };

  // The trigger's last three seconds for the editor: a ring the audio thread writes a column at a time. A column holds
  // the most the sound stood above what went before it (dB); a hit in it adds kHit.
  class Trace {
   public:
    void add(const Detector* d) {  // a frame; nullptr: nothing listens to the sound
      if (d && d->fast() > Detector::kFloor && d->fast() * slow_ > fast_ * d->slow()) fast_ = d->fast(), slow_ = std::max(d->slow(), 1e-9);
      ++frames_;
    }
    void add(int frames) { frames_ += frames; }
    void hit() { hit_ = true; }
    void close(double fs) {  // (a column may end up to a tick late: the next one is shorter)
      const int step = static_cast<int>(fs * Hits::kSeconds / Hits::kColumns);
      while (frames_ >= step) {
        const double db = std::clamp(20 * std::log10(std::max(fast_ / slow_, 1.0)), 0.0, 60.0);
        const uint32_t n = count_.load(std::memory_order_relaxed);
        at_[n % kRing].store(static_cast<float>(db + (hit_ ? kHit : 0)), std::memory_order_relaxed);
        count_.store(n + 1, std::memory_order_release);
        frames_ -= step, fast_ = 0, slow_ = 1, hit_ = false;
      }
    }
    void read(Hits& out) const {
      const uint32_t n = count_.load(std::memory_order_acquire);
      for (uint32_t i = 0; i < Hits::kColumns; ++i) {
        const float v = n + i < Hits::kColumns ? 0 : at_[(n - Hits::kColumns + i) % kRing].load(std::memory_order_relaxed);
        out.hit[i] = v >= kHit, out.db[i] = v >= kHit ? v - kHit : v;
      }
    }

   private:
    static constexpr float kHit = 1000;
    static constexpr uint32_t kRing = 512;  // (more than the picture needs: a column written while it is read is not in it)
    std::array<std::atomic<float>, kRing> at_{};
    std::atomic<uint32_t> count_{0};
    double fast_ = 0, slow_ = 1;
    int frames_ = 0;
    bool hit_ = false;
  };

  using Values = std::array<double, FwParamCount>;
  // A tick's settings from its values; `beats`: the length of a cycle (Note clock, else 0).
  Settings settings(const Values& v, double tempo, double beats) const {
    auto on = [&](Param p) { return v[p] >= 0.5; };
    Settings s;
    s.shape = {v[FwCount], v[FwFocus], v[FwPinch], v[FwSharp], v[FwSpacing], v[FwSkew]};
    s.shift = on(FwMode);
    s.rate = beats > 0 ? (on(FwDirection) ? 1 : -1) * tempo / 60.0 / beats : v[FwRate];
    s.phase = v[FwPhase] / 360.0;
    s.stereo = 0.5 * v[FwStereo];
    s.layers = 1 + static_cast<int>(v[FwLayers]);
    s.spread = v[FwSpread];
    s.offsetMs = v[FwOffset];
    if (on(FwFbOn)) s.loop = (on(FwFbPolarity) ? -1 : 1) * v[FwFbAmount];
    s.loopMs = v[FwFbTime], s.loopDamp = v[FwFbDamp], s.ceilingDb = v[FwFbCeiling];
    s.loopClip = on(FwFbClip), s.loopDc = on(FwFbDc);
    s.lowOn = on(FwLowOn), s.highOn = on(FwHighOn), s.steep = on(FwSlope);
    s.lowFreq = v[FwLowFreq], s.highFreq = v[FwHighFreq];
    s.wetDb = v[FwWet], s.mix = v[FwMix], s.outDb = v[FwOut];
    s.autoLevel = on(FwAuto);
    s.scope = on(FwScope);
    s.fx.key = key_;
    for (int p = kFxFirst; p < kFxFirst + kFxCount; ++p) s.fx.v[static_cast<size_t>(p - kFxFirst)] = v[static_cast<size_t>(p)], s.fx.quick[static_cast<size_t>(p - kFxFirst)] = mod_.moves(p);
    constexpr std::pair<Param, uint32_t> kBits[] = {{FwCount, kQuickCount}, {FwFocus, kQuickFocus}, {FwPinch, kQuickPinch}, {FwSharp, kQuickSharp}, {FwSpacing, kQuickSpacing},
        {FwSkew, kQuickSkew}, {FwRate, kQuickRate}, {FwPhase, kQuickPhase}, {FwStereo, kQuickStereo}, {FwSpread, kQuickSpread}, {FwOffset, kQuickOffset},
        {FwLowFreq, kQuickLowFreq}, {FwHighFreq, kQuickHighFreq}, {FwWet, kQuickWet}, {FwMix, kQuickMix}, {FwOut, kQuickOut}, {FwFbAmount, kQuickLoop},
        {FwFbTime, kQuickLoopTime}, {FwFbDamp, kQuickLoopDamp}};
    for (const auto& [p, bit] : kBits)
      if (mod_.moves(p)) s.quick |= bit;
    return s;
  }

  void render(const PluginState& st, const ModAux* mod, const ProcessContext& ctx, float* L, float* R, int n) {
    const ScopedFlushDenormals fz;
    const double rate = ctx.sampleRate;
    if (!started_ || rate_ != rate) {
      rate_ = rate;
      reset();
      started_ = true;
    }
    auto num = [&](Param p) { return static_cast<double>(st.params[static_cast<size_t>(p)]); };
    auto on = [&](Param p) { return num(p) >= 0.5; };
    const double beats = on(FwClock) ? lfo::rateBeats(static_cast<int>(num(FwNote)), static_cast<int>(num(FwFeel))) : 0;
    echo_ = on(FwFbOn) ? static_cast<int>((mod_.moves(FwFbTime) ? 250 : num(FwFbTime)) * 0.001 * rate) + 1 : 0;
    const int restart = static_cast<int>(num(FwRestart)), source = static_cast<int>(num(FwTrSource));
    const bool song = ctx.playing && restart == RestartSong;
    // "On hits" listens to the sound (its own or the sidechain's) or, with the source MIDI, to the notes. A hit or a note
    // counts from the next tick on.
    bool hits = restart == RestartHits;
    for (int i = 0; mod && i < kLfos; ++i)
      if (mod->used[static_cast<size_t>(i)] && static_cast<int>(st.params[static_cast<size_t>(lfoParam(i, LfRestart))]) == RestartHits) hits = true;
    const bool listens = hits && source != kMidi;
    const float *hearL = source == kSidechain ? side_.scL : L, *hearR = source == kSidechain ? side_.scR : R;
    if (listens) detector_.aim(rate, num(FwTrSens), num(FwTrAttack), num(FwTrRelease), num(FwTrHold));
    else detector_.reset();
    // The editor's picture of it goes on while nothing restarts on hits: with a detector of its own, the sound is not touched.
    const int watched = watched_.load(std::memory_order_relaxed);
    const bool shows = watched > 0, looks = shows && !listens && source != kMidi && hearL && hearR;
    if (shows) watched_.store(std::max(0, watched - n), std::memory_order_relaxed);
    if (looks) shown_.aim(rate, num(FwTrSens), num(FwTrAttack), num(FwTrRelease), num(FwTrHold));
    else shown_.reset();
    auto level = [&](int k) { return 0.5 * (std::fabs(static_cast<double>(hearL[k])) + std::fabs(static_cast<double>(hearR[k]))); };
    int seen = -1;  // the notes up to this frame are taken
    auto take = [&](int upTo) {
      if (!ctx.hits) return;
      for (int k = 0; k < ctx.hits->count; ++k) {
        const NoteHitBus::Hit& h = ctx.hits->hits[static_cast<size_t>(k)];
        const bool ours = h.kind == NoteHitBus::Input || (h.kind == NoteHitBus::Note && h.port >= 0);  // MIDI in, and what goes to a MIDI port
        if (ours && h.offset > seen && h.offset <= upTo) note_ = true, key_ = h.note;
      }
      seen = upTo;
    };
    for (int i = 0; i < n;) {
      if (engine_.due()) {
        take(i);
        const bool note = note_, hit = source == kMidi ? note_ : hit_;
        hit_ = note_ = false;
        if (note && source == kMidi) trace_.hit();
        if (shows) trace_.close(rate);
        Values v;
        for (size_t p = 0; p < v.size(); ++p) v[p] = static_cast<double>(st.params[p]);
        if (on(FwTrFollow) && key_ >= 0) v[FwFocus] = std::clamp(440 * std::pow(2.0, (key_ - 69) / 12.0), 20.0, 20000.0);
        // Where the song is at the end of the tick, where the ramps arrive.
        const double tick = ctx.tick + (i + kTick) * ctx.tempo * ctx.ppq / 60.0 / ctx.sampleRate;
        const double songSeconds = ctx.songMap ? ctx.songMap->secondsAt(tick) : tick / ctx.ppq * 60.0 / ctx.tempo;
        mod_.tick(mod, v, kTick / ctx.sampleRate, ctx.tempo, ctx.playing, tick / ctx.ppq, songSeconds, hit, note);
        const Settings s = settings(v, ctx.tempo, beats);
        double at = 0;
        extra_ = song && beats <= 0 && mod_.moves(FwRate) ? extra_ + (s.rate - num(FwRate)) * kTick / ctx.sampleRate : 0;  // what an LFO on Rate adds to the song's place
        if (song) at = beats > 0 ? (s.rate < 0 ? -1 : 1) * tick / ctx.ppq / beats : num(FwRate) * songSeconds + extra_;
        const bool over = restart == RestartNotes ? note : restart == RestartHits && hit;
        engine_.tick(s, song, at, over);
      }
      const int m = std::min(n - i, engine_.left());
      if (listens && hearL && hearR)
        for (int k = i; k < i + m; ++k) {
          if (detector_.run(level(k))) hit_ = true, trace_.hit();
          if (shows) trace_.add(&detector_);
        }
      else if (looks)
        for (int k = i; k < i + m; ++k) {
          if (shown_.run(level(k))) trace_.hit();
          trace_.add(&shown_);
        }
      else if (shows) trace_.add(m);
      engine_.run(L + i, R + i, m);
      i += m;
    }
    take(n - 1);
    Live live = engine_.live();
    for (int i = 0; i < kLfos; ++i) live.lfoAt[i] = mod_.at(i), live.lfoOut[i] = mod_.out(i);
    live.key = key_;
    seen_.write(live);
  }

  std::atomic<double> rate_{48000};
  bool started_ = false;
  enum { kInput = 0, kSidechain, kMidi };  // FwTrSource
  Engine engine_;
  Seen seen_;
  Trace trace_;
  mutable std::atomic<int> watched_{0};  // frames the picture of the trigger is still wanted for
  Detector detector_, shown_;            // shown_: only for the picture
  SideIo side_;
  Modulator mod_;
  double extra_ = 0;
  bool hit_ = false, note_ = false;  // since the last tick
  int key_ = -1;                     // the last note
  int echo_ = 0;
};

}  // namespace

std::unique_ptr<Generator> createGenerator(const std::string& type) {
  (void)type;
  return nullptr;
}

std::unique_ptr<Effect> createEffect(const std::string& type) {
  if (type == "gl.furrow") return std::make_unique<FurrowFx>();
  return nullptr;
}

bool liveView(const Effect* fx, Live& out) {
  const auto* f = dynamic_cast<const FurrowFx*>(fx);
  if (!f) return false;
  f->look(out);
  return out.fs > 0;
}

bool hitsView(const Effect* fx, Hits& out) {
  const auto* f = dynamic_cast<const FurrowFx*>(fx);
  if (f) f->look(out);
  return f != nullptr;
}

bool prepareAux(const PluginState& state, ChannelAux& aux) {
  if (state.type != "gl.furrow") return false;
  aux.custom = buildModAux(state.data);
  return true;
}

}  // namespace gl::packs::furrow
