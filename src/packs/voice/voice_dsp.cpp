// Gridline - "voice" pack: Voice's runtime. The engine tells it the song's notes ahead (Generator::noteAheadEx), so consonants are
// sung before the beat and the instrument needs no latency; notes played live start with their consonants at once.
// Up to eight lines (core/SingVoice.h); a note goes on in the line that has just finished next to it.
#include <algorithm>
#include <array>
#include <cmath>
#include "../../core/ClampSafe.h"
#include "../../core/HeldFeatures.h"
#include "../../core/SingVoice.h"
#include "../Packs.h"
#include "voice.h"

namespace gl::packs::voice {

namespace {

using singing::Singer;

class VoiceGen final : public Generator {
 public:
  VoiceGen() {
    for (int i = 0; i < kMaxVoices; ++i) singers_[static_cast<size_t>(i)].seed(static_cast<uint32_t>(i) + 1);
    rate(44100);
  }
  bool active() const override {
    return tail_ > 0 || dc_ != 0 || coming_ > 0 || std::any_of(singers_.begin(), singers_.end(), [](const Singer& s) { return !s.idle(); });
  }
  void setInstanceKey(uint32_t key) override {
    for (int i = 0; i < kMaxVoices; ++i) singers_[static_cast<size_t>(i)].seed(key * 101u + static_cast<uint32_t>(i) + 1);
  }
  bool wantsNoteLookahead() const override { return true; }
  double noteLookaheadSec() const override { return Singer::kAhead + 0.05; }
  void noteAhead(double, int64_t) override {}
  void noteAheadEx(double pitch, int64_t ahead, int64_t end, float velocity, const NoteProps& props) override {
    const int64_t at = clock_ + ahead;
    Singer::Coming c = make(pitch, velocity, props);
    c.at = at, c.end = clock_ + std::max(end, ahead + 1), c.seen = turn_;
    for (int i = 0; i < coming_; ++i)
      if (Singer::Coming& q = queue_[static_cast<size_t>(i)]; std::llabs(q.at - at) <= 2 && std::fabs(q.pitch - pitch) < 1e-4) {
        c.at = q.at, q = c;  // (as it is now)
        return;
      }
    for (Singer& s : singers_)
      if (s.again(c)) return;
    if (static_cast<double>(at - clock_) < Singer::quickOnset(c.sung) * rate_) {  // no time for its consonants: it waits for its start
      starting_[static_cast<size_t>(startings_++ % starting_.size())] = c;
      return;
    }
    if (coming_ == static_cast<int>(queue_.size())) return;
    // In the order they start, the high one first.
    int i = coming_++;
    for (; i > 0; --i) {
      const Singer::Coming& b = queue_[static_cast<size_t>(i - 1)];
      if (b.at < c.at || (b.at == c.at && b.pitch >= c.pitch)) break;
      queue_[static_cast<size_t>(i)] = b;
    }
    queue_[static_cast<size_t>(i)] = c;
  }

 protected:
  void onNoteOn(uint32_t id, double pitch, float velocity) override { onNoteOnEx(id, pitch, velocity, {}); }
  void onNoteOnEx(uint32_t id, double pitch, float velocity, const NoteProps& props) override {
    Singer::Coming* best = nullptr;
    for (Singer& s : singers_)
      if (Singer::Coming* c = s.unstarted(clock_, pitch); c && (!best || std::fabs(c->pitch - pitch) < std::fabs(best->pitch - pitch))) best = c;
    if (best) {
      best->id = id, best->pitch = pitch;
      return;
    }
    // Played live (or where playback started): its consonants first, then its vowel.
    Singer::Coming c = make(pitch, velocity, props);
    c.id = id, c.at = clock_;
    for (const Singer::Coming& k : starting_)
      if (turn_ - k.seen <= 1 && std::llabs(k.at - clock_) <= 2 && std::fabs(k.pitch - pitch) < 1.5) c.end = k.end;
    pick(c, true).add(c, clock_);
  }
  void onNoteOff(uint32_t id) override {
    for (Singer& s : singers_) s.end(id, clock_);
  }
  void onGlide(uint32_t id, double pitch, double seconds) override {
    for (Singer& s : singers_) s.glide(id, pitch, seconds, clock_);
  }
  void onAllOff() override {
    coming_ = 0;
    for (Singer& s : singers_) s.stop(clock_);
  }
  void onKill() override {
    coming_ = 0, tail_ = 0;
    for (Singer& s : singers_) s.reset();
    past_.fill(0);
    dc_ = 0;
  }
  void configure(const PluginState& st, const ChannelAux&, const ProcessContext& ctx) override {
    if (ctx.sampleRate != rate_) rate(ctx.sampleRate);
    // Every coming note is announced anew in every block. One that was not in this block nor in the last (where those starting
    // now were) has been deleted or moved, or playback goes elsewhere.
    int kept = 0;
    for (int i = 0; i < coming_; ++i)
      if (const Singer::Coming& c = queue_[static_cast<size_t>(i)]; c.at < clock_ || turn_ - c.seen <= 1) queue_[static_cast<size_t>(kept++)] = c;
    coming_ = kept;
    for (Singer& s : singers_) s.forget(turn_ - 1, clock_);
    ++turn_;
    const auto p = [&](int k, double lo, double hi, double d) {
      const double x = static_cast<size_t>(k) < st.params.size() ? static_cast<double>(st.params[static_cast<size_t>(k)]) : d;
      return std::isfinite(x) ? gl::clampSafe(x, lo, hi) : d;
    };
    const int style = static_cast<int>(p(PStyle, 0, StyleCount - 1, kStartStyle) + 0.5);
    singing::Manner m;
    m.size = p(PSize, 0.7, 1.4, 1), m.breathy = p(PBreath, 0, 1, 0.12), m.strength = p(PStrength, -1, 1, 0), m.rough = p(PRough, 0, 1, 0);
    m.slide = p(PSlide, 5, 400, 120) / 1000, m.vibrato = p(PVibrato, 0, 1.5, 0.4), m.vibratoRate = p(PVibratoRate, 3, 8, 5.8), m.vibratoAfter = p(PVibratoAfter, 0, 2, 0.28);
    m.natural = p(PNatural, 0, 1, 0.5), m.breaths = p(PBreaths, 0, 1, 0.4);
    m.start = static_cast<singing::Manner::Start>(static_cast<int>(p(PStart, 0, 3, 0) + 0.5)), m.ring = p(PRing, 0, 1, 0.6), m.phrase = p(PPhrase, 0, 1, 0.5);
    if (style == Straight) m.natural = 0, m.phrase = 0, m.vibrato = 0, m.slide = std::min(m.slide, 0.012);
    if (style == Machine) m.natural = 0, m.vibrato = 0, m.breaths = 0, m.robot = 1, m.folds = false, m.slide = std::min(m.slide, 0.012);
    for (Singer& s : singers_) s.manner(m);
    voices_ = static_cast<int>(p(PVoices, 0, kMaxVoices - 1, kMaxVoices - 1) + 0.5) + 1;
    level_ = std::pow(10.0, p(PLevel, -36, 12, 0) / 20);
    if (!(gain_ >= 0)) gain_ = level_;
  }
  void render(float* L, float* R, int n) override {
    for (int done = 0; done < n;) {
      // The next note a line has to know of.
      const auto ahead = static_cast<int64_t>(Singer::kAhead * rate_);
      while (coming_ && queue_[0].at - ahead <= clock_) {
        const Singer::Coming c = queue_[0];
        for (int i = 1; i < coming_; ++i) queue_[static_cast<size_t>(i - 1)] = queue_[static_cast<size_t>(i)];
        --coming_;
        if (c.at >= clock_) pick(c, false).add(c, clock_);
      }
      int m = std::min(n - done, kPiece);
      if (coming_) m = static_cast<int>(std::min<int64_t>(m, queue_[0].at - ahead - clock_));
      piece(L + done, R + done, m);
      done += m;
    }
  }

 private:
  static constexpr int kPiece = 64;
  static constexpr int kMaxInner = 12, kTaps = 16;  // the filter back to the rate: kTaps output samples to each side

  Singer::Coming make(double pitch, float velocity, const NoteProps& props) const {
    Singer::Coming c;
    const double v = std::clamp(static_cast<double>(velocity), 0.0, 1.0);
    c.pitch = pitch, c.strength = std::clamp((v - 0.8) * 1.5, -1.0, 1.0);
    c.loud = v <= 0 ? 0 : std::pow(10.0, (v - 0.8) * 18 / 20);
    if (props.sung) c.sung = *props.sung;
    else c.sung = ah_;
    return c;
  }
  void rate(double sr) {
    rate_ = sr, coming_ = 0;
    for (Singer& s : singers_) s.prepare(sr);
    k_ = singers_[0].inner();
    const int half = k_ > 1 ? kTaps * k_ : 0;
    double sum = 0;
    for (int i = -half; i <= half; ++i) {
      constexpr double kPi = 3.14159265358979323846;
      const double c = 0.9 / k_, w = half ? 0.42 + 0.5 * std::cos(kPi * i / half) + 0.08 * std::cos(2 * kPi * i / half) : 1;
      sum += taps_[static_cast<size_t>(i + half)] = (i ? std::sin(kPi * c * i) / (kPi * i) : c) * w;
    }
    for (int i = 0; i <= 2 * half; ++i) taps_[static_cast<size_t>(i)] /= sum;
    past_.fill(0);
    kDc_ = 1 - std::exp(-2 * 3.14159265358979323846 * 30 / sr);
    dc_ = 0, tail_ = 0;
  }
  // The line that sings `c`: the one whose note has just ended beside it, else one that rests, else the one that ends first.
  Singer& pick(const Singer::Coming& c, bool live) {
    int best = 0;
    double cost = 1e300;
    for (int i = 0; i < voices_; ++i) {
      const Singer& s = singers_[static_cast<size_t>(i)];
      if (s.leaving()) continue;
      const Singer::Coming* b = s.lastNote();
      const double away = std::fabs((b ? b->pitch : s.lastPitch()) - c.pitch);
      double x = 0;
      if (!b) {
        x = (s.sounding() ? 400 : 200) + (i ? away * 0.01 : 0) + i;  // rests
      } else {
        const double late = b->end < 0 ? 1e6 : static_cast<double>(b->end - c.at) / rate_;  // > 0: it still sings
        if (b->at >= c.at) x = 1e6 + i;                       // a note of the same chord
        else if (late > 0.06) x = 1e4 + std::min(late, 90.0) * 10 + i;  // taken away from its note
        else if (live) x = 300 + away;                        // still letting go: another line answers sooner
        else x = (late > -0.25 ? 0 : 150) + away;
      }
      if (x < cost) cost = x, best = i;
    }
    return singers_[static_cast<size_t>(best)];
  }
  void piece(float* L, float* R, int n) {
    std::fill(mix_.begin(), mix_.begin() + n * k_, 0.0);
    const int half = k_ > 1 ? kTaps * k_ : 0, size = 2 * half;
    bool any = false;
    for (Singer& s : singers_) {
      s.cancelLate(clock_);
      if (s.idle()) continue;
      s.render(mix_.data(), n, clock_);
      any = true;
    }
    clock_ += n;
    // What is left in the filters rings out to exactly nothing, so it does not matter where a block ends.
    if (any) tail_ = 2 * kTaps + n;
    else if (tail_ <= 0 && dc_ == 0) return;
    else tail_ = std::max(0, tail_ - n);
    const double glide = 1 - std::exp(-1 / (0.01 * rate_));
    for (int i = 0; i < n; ++i) {
      double y = 0;
      if (half) {
        // `past_` holds the last 2 * half inner samples, twice, so that they are read in one go.
        for (int j = 0; j < k_; ++j) {
          past_[static_cast<size_t>(put_)] = past_[static_cast<size_t>(put_ + size)] = mix_[static_cast<size_t>(i * k_ + j)];
          if (++put_ == size) put_ = 0;
          if (j == 0) {
            const double* x = past_.data() + put_;
            for (int t = 0; t < size; ++t) y += x[t] * taps_[static_cast<size_t>(t)];
          }
        }
      } else {
        y = mix_[static_cast<size_t>(i)];
      }
      dc_ += (y - dc_) * kDc_;
      if (y == 0 && std::fabs(dc_) < 1e-9) dc_ = 0;
      gain_ += (level_ - gain_) * glide;
      const float v = static_cast<float>((y - dc_) * gain_);
      L[i] += v, R[i] += v;
    }
  }

  std::array<Singer, kMaxVoices> singers_;
  std::array<Singer::Coming, 96> queue_;
  const singing::SungNote ah_ = singing::plainNote();
  std::array<Singer::Coming, 16> starting_;  // announced too late to prepare: their ends
  uint32_t startings_ = 0;
  int coming_ = 0, voices_ = kMaxVoices, k_ = 2, put_ = 0, tail_ = 0;
  uint32_t turn_ = 1;       // counts the blocks
  int64_t clock_ = 1 << 20;  // samples; (what is due before the start stays above 0)
  double rate_ = 0, level_ = 1, gain_ = std::nan(""), dc_ = 0, kDc_ = 0.004;
  std::array<double, kPiece * kMaxInner> mix_{};
  std::array<double, 2 * kTaps * kMaxInner + 1> taps_{};
  std::array<double, 4 * kTaps * kMaxInner> past_{};
};

}  // namespace

std::unique_ptr<Generator> createGenerator(const std::string& type) {
  if (type == kType && held::voice()) return std::make_unique<VoiceGen>();
  return nullptr;
}

std::unique_ptr<Effect> createEffect(const std::string&) { return nullptr; }

bool prepareAux(const PluginState& state, ChannelAux&) { return state.type == kType; }

}  // namespace gl::packs::voice
