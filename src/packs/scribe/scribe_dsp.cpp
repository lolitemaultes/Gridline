// Gridline - "scribe" pack: Scribe's runtime. It plays prepared samples only: the take (its audio with
// the note edits, rendered on a worker by engine/pitch/ScribeLink) or, bypassed or before the take
// is ready, the audio itself. The program builder hands both over (prepareAux, UI thread); a new take
// arrives with the next program. Audio thread: no allocation, no locks, no I/O.
#include <algorithm>
#include <cmath>
#include "../../engine/pitch/ScribeLink.h"
#include "../Packs.h"
#include "scribe.h"
#include "../../core/Automation.h"
#include "../../core/Fades.h"
#include "../../core/HeldFeatures.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::scribe {

namespace {

constexpr double kFadeSec = 0.010;    // declick at starts, stops, jumps and the bypass switch
constexpr double kResyncSec = 0.002;
constexpr double kDeclickSec = 0.002;  // 0.8.0: a cut edge, as an audio clip's (engine/AudioClips kDeclick)  // the song moved further than this from where the take is: jump

class ScribeGen final : public Generator {
 public:
  bool active() const override { return playing_ || note_ || level_ > 0.0; }
  bool mayRest() const override { return false; }  // it plays without notes (follow mode)

 protected:
  void onNoteOn(uint32_t id, double, float) override {
    if (follow_) return;
    noteId_ = id;
    note_ = true;
    pos_ = offset_;
    level_ = 0;
  }
  void onNoteOff(uint32_t id) override {
    if (id == noteId_) note_ = false;
  }
  void onAllOff() override { note_ = false; }
  void onKill() override {
    note_ = false;
    level_ = 0;
  }
  void configure(const PluginState& st, const ChannelAux& aux, const ProcessContext& ctx) override {
    auto par = [&](int k, double d) { return k < static_cast<int>(st.params.size()) ? static_cast<double>(st.params[static_cast<size_t>(k)]) : d; };
    play_ = aux.sample(0).get();
    orig_ = aux.sample(1).get();
    if (!orig_) orig_ = play_;
    bypass_ = par(PBypass, 0) >= 0.5;
    if (first_) mix_ = bypass_ ? 1.0 : 0.0, first_ = false;  // (no crossfade into the first block)
    follow_ = par(PFollow, 1) >= 0.5;
    gain_ = std::pow(10.0, std::clamp(par(PLevel, 0), -24.0, 12.0) / 20.0);
    startBeat_ = std::clamp(par(PStartBeat, 0), 0.0, 16384.0);
    offset_ = std::clamp(par(POffset, 0), 0.0, 3600.0);
    const double end = std::clamp(par(PEnd, 0), 0.0, 3600.0);
    end_ = end > offset_ ? end : 0.0;  // (0, or not after the offset: to the file's end)
    fadeIn_ = std::clamp(par(PFadeIn, 0), 0.0, 10000.0) / 1000.0;
    fadeOut_ = end_ > 0.0 ? std::clamp(par(PFadeOut, 0), 0.0, 10000.0) / 1000.0 : 0.0;  // (needs an end to fade to)
    fin_ = fadeIn_ > 0.0 ? fadeIn_ : offset_ > 0.0 ? kDeclickSec : 0.0;
    fout_ = fadeOut_ > 0.0 ? fadeOut_ : end_ > 0.0 ? kDeclickSec : 0.0;
    sr_ = ctx.sampleRate > 0 ? ctx.sampleRate : 44100.0;
    nIn_ = fadeSamples(fadeIn_, sr_), nOut_ = fadeSamples(fadeOut_, sr_);
    if (!follow_) {
      playing_ = false;
      return;
    }
    note_ = false;
    // Follow mode plays in song mode only (as the song's audio clips do): a pattern played on its own
    // has no song position to follow, so it is silent there.
    playing_ = ctx.playing && ctx.songMap;
    if (!playing_) return;
    // Where the song is, through its whole tempo map (ramps and changes before or during the take).
    const TempoMap& map = *ctx.songMap;
    const double want = offset_ + map.secondsAt(ctx.tick) - map.secondsAt(startBeat_ * map.ppq());
    if (ctx.jumped || std::fabs(want - pos_) > kResyncSec) {
      pos_ = want;
      level_ = 0;  // fades in from the new place
    }
  }
  void render(float* L, float* R, int n) override {
    const bool on = playing_ || note_;
    const double fadeStep = 1.0 / (kFadeSec * sr_);
    const double dt = 1.0 / sr_;
    const double mixTarget = bypass_ ? 1.0 : 0.0;
    for (int i = 0; i < n; ++i) {
      level_ = on ? std::min(1.0, level_ + fadeStep) : std::max(0.0, level_ - fadeStep);
      mix_ += gl::clampSafe(mixTarget - mix_, -fadeStep, fadeStep);
      if (level_ <= 0.0 && !on) break;
      float al = 0, ar = 0, bl = 0, br = 0;
      if (pos_ >= offset_ && (end_ <= 0.0 || pos_ < end_)) {  // the audio's part from the offset to its end only
        if (mix_ < 1.0) read(play_, pos_, al, ar);
        if (mix_ > 0.0) read(orig_, pos_, bl, br);
      }
      double g = gain_ * level_;
      // 0.8.0: the edges as an audio clip plays them (engine/AudioClips): a sent clip's fades on the clips' fade
      // law, else a 2 ms straight declick where the audio is cut (a trimmed start, an end before the file's)
      if (fin_ > 0.0) {
        const double u = pos_ - offset_;
        if (u < fin_) g *= fadeIn_ > 0.0 ? law_.gain(fadeProgressIn(u * sr_, nIn_)) : std::max(0.0, u / fin_);
      }
      if (fout_ > 0.0) {
        const double rest = end_ - pos_;
        if (rest < fout_) g *= fadeOut_ > 0.0 ? law_.gain(fadeProgressOut(rest * sr_, nOut_)) : std::max(0.0, rest / fout_);
      }
      L[i] += static_cast<float>(g * (al + mix_ * (bl - al)));
      R[i] += static_cast<float>(g * (ar + mix_ * (br - ar)));
      pos_ += dt;
    }
  }

 private:
  // Linear read at `sec` seconds of `s` (silence outside it).
  static void read(const Sample* s, double sec, float& l, float& r) {
    if (!s || sec < 0) return;
    const double f = sec * s->sampleRate;
    const auto i = static_cast<int64_t>(f);
    if (i + 1 >= static_cast<int64_t>(s->frames())) return;
    const float u = static_cast<float>(f - static_cast<double>(i));
    const size_t k = static_cast<size_t>(i);
    l = s->left[k] + u * (s->left[k + 1] - s->left[k]);
    r = s->right[k] + u * (s->right[k + 1] - s->right[k]);
  }
  const Sample* play_ = nullptr;
  const Sample* orig_ = nullptr;
  bool bypass_ = false, follow_ = true, playing_ = false, note_ = false, first_ = true;
  uint32_t noteId_ = 0;
  double gain_ = 1, startBeat_ = 0, offset_ = 0, end_ = 0, fadeIn_ = 0, fadeOut_ = 0, fin_ = 0, fout_ = 0, nIn_ = 1, nOut_ = 1, sr_ = 44100;
  const FadeLaw law_ = FadeLaw::make(FadeShape::Smooth, 0.f);  // (the clips' default fade)
  double pos_ = -1e9, level_ = 0, mix_ = 0;
};

}  // namespace

std::unique_ptr<Generator> createGenerator(const std::string& type) {
  if (type == kType && held::scribe()) return std::make_unique<ScribeGen>();  // held for 0.8.0: silent
  return nullptr;
}

std::unique_ptr<Effect> createEffect(const std::string&) { return nullptr; }

bool prepareAux(const PluginState& state, ChannelAux& aux) {
  if (state.type != kType || !held::scribe()) return false;
  aux.samples.clear();
  SamplePtr src = state.data.empty() ? nullptr : sampleCache().get(state.data);  // (a program build: never waits)
  SamplePtr take;
  if (src && !state.model.empty())
    take = pitch::link::Service::get().takeForModelText(
        pitch::link::pluginOwner(state.data), state.model, src, !SampleCache::NonBlocking::active(),
        // K-477 H5: following the song, its take starts at Start beat (its key from the song there)
        state.params.size() > static_cast<size_t>(PStartBeat) && state.params.size() > static_cast<size_t>(PFollow) && state.params[PFollow] >= 0.5f
            ? static_cast<double>(state.params[PStartBeat]) : -1.0);
  aux.samples.push_back(take ? take : src);
  aux.samples.push_back(src);
  return true;
}

}  // namespace gl::packs::scribe
