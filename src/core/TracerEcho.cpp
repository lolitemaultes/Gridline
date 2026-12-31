// Gridline - c080: Tracer's echo picture (see TracerEcho.h).
#include "TracerEcho.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <string>
#include "../engine/Effects.h"
#include "ClampSafe.h"
#include "I18n.h"
#include "KeyCaps.h"

namespace gl::tracer {

namespace {
std::atomic<uint64_t> gRendered{0};
std::mutex gThreadMu;  // guards gLastThread (UI side only; never taken on the audio thread)
std::thread::id gLastThread;

uint64_t keyOf(const PluginState& st, double sr, double tempo) {
  uint64_t h = 1469598103934665603ull;
  auto mix = [&](const void* p, size_t n) {
    const unsigned char* b = static_cast<const unsigned char*>(p);
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
  };
  mix(st.type.data(), st.type.size());
  if (!st.params.empty()) mix(st.params.data(), st.params.size() * sizeof(st.params[0]));
  mix(&sr, sizeof sr);
  mix(&tempo, sizeof tempo);
  return h | 1;  // never 0 (0: nothing rendered yet)
}

constexpr float kLoud = 0.002f;   // the end of the picture: the last sample above this
constexpr float kHeard = 0.01f;   // a provisional first echo (the render's early stop)
}  // namespace

EchoPicture::EchoPicture() = default;
EchoPicture::~EchoPicture() = default;

uint64_t EchoPicture::renderedSamples() { return gRendered.load(std::memory_order_relaxed); }
std::thread::id EchoPicture::lastRenderThread() {
  std::lock_guard<std::mutex> lk(gThreadMu);
  return gLastThread;
}

bool EchoPicture::update(const PluginState& st, double sr, double tempo, size_t budget) {
  if (sr <= 0) sr = 48000;
  const uint64_t key = keyOf(st, sr, tempo);
  if (key == doneKey_ && !busy_) return false;
  if (key != key_) {  // start over (the state, rate or tempo changed)
    key_ = key;
    st_ = st, sr_ = sr, tempo_ = tempo;
    fx_ = createEffect("gl.delay");
    total_ = static_cast<size_t>(sr * kMaxSeconds);
    stopAt_ = total_;
    pos_ = 0, quietSince_ = 0, heardAt_ = 0, heard_ = false;
    work_.l.assign(total_, 0.f), work_.r.assign(total_, 0.f);
    busy_ = true;
  }
  if (!busy_) return false;
  {
    std::lock_guard<std::mutex> lk(gThreadMu);
    gLastThread = std::this_thread::get_id();
  }
  ProcessContext c;
  c.sampleRate = sr_, c.tempo = tempo_, c.playing = true;
  constexpr int kB = 256;
  float L[kB], R[kB];
  const size_t skip = static_cast<size_t>(sr_ * 0.004);
  size_t left = std::max<size_t>(budget, kB);
  while (pos_ < stopAt_ && left > 0) {
    const int n = static_cast<int>(std::min({static_cast<size_t>(kB), stopAt_ - pos_, left}));
    std::fill(L, L + n, 0.f), std::fill(R, R + n, 0.f);
    if (pos_ == 0) L[0] = R[0] = 1.f;
    if (fx_) fx_->process(st_, c, L, R, n);
    for (int i = 0; i < n; ++i) {
      const size_t at = pos_ + static_cast<size_t>(i);
      const float l = std::fabs(L[i]), r = std::fabs(R[i]);
      work_.l[at] = std::isfinite(l) ? l : 0.f, work_.r[at] = std::isfinite(r) ? r : 0.f;
      const float m = std::max(work_.l[at], work_.r[at]);
      if (at < skip) continue;
      if (m > kLoud) quietSince_ = at;
      if (!heard_ && m > kHeard) {  // the first echo, roughly: nothing past 9 of them is shown
        heard_ = true, heardAt_ = at;
        stopAt_ = std::min(total_, at * 9 + static_cast<size_t>(sr_ * 0.05));
      }
    }
    pos_ += static_cast<size_t>(n), left -= static_cast<size_t>(n);
    gRendered.fetch_add(static_cast<uint64_t>(n), std::memory_order_relaxed);
    // after the first echo, a long quiet (longer than the wait for that echo): the picture is complete
    if (heard_) {
      const size_t quiet = std::max(static_cast<size_t>(sr_ * 1.5), heardAt_ + heardAt_ / 4);
      if (pos_ > quietSince_ + quiet) stopAt_ = pos_;
    }
  }
  if (pos_ < stopAt_) return false;
  finish();
  return true;
}

void EchoPicture::finish() {
  busy_ = false;
  doneKey_ = key_;
  fx_.reset();
  EchoShape& e = work_;
  e.valid = true, e.sr = sr_, e.tempo = tempo_;
  const size_t total = pos_;
  e.l.resize(total), e.r.resize(total);
  // The first echo: the first loud sample after the dry hit has died away.
  const size_t skip = static_cast<size_t>(sr_ * 0.004);
  size_t first = 0;
  float pk = 0;
  for (size_t i = skip; i < total; ++i) pk = std::max({pk, e.l[i], e.r[i]});
  for (size_t i = skip; i < total && pk > 1e-5f; ++i)
    if (std::max(e.l[i], e.r[i]) > pk * 0.25f) {
      first = i;
      break;
    }
  size_t last = 0;
  for (size_t i = total; i-- > skip;)
    if (std::max(e.l[i], e.r[i]) > kLoud) {
      last = i;
      break;
    }
  e.tap = first ? static_cast<double>(first) / sr_ : 0;
  double span = last ? static_cast<double>(last) / sr_ * 1.06 : 1.0;
  if (e.tap > 0) span = std::min(span, e.tap * 8.6);
  e.span = gl::clampSafe(span, 0.25, std::max(0.25, static_cast<double>(total) / sr_));
  // dB per echo: the strongest sample around the first and the second echo.
  e.perEcho = 0;
  if (e.tap > 0) {
    auto peakAround = [&](double at) {
      const size_t c0 = static_cast<size_t>(std::max(0.0, at - e.tap * 0.4) * sr_), c1 = std::min(total, static_cast<size_t>((at + e.tap * 0.4) * sr_));
      float m = 0;
      for (size_t i = c0; i < c1; ++i) m = std::max({m, e.l[i], e.r[i]});
      return m;
    };
    const float p1 = peakAround(e.tap), p2 = peakAround(e.tap * 2);
    if (p1 > 1e-6f && p2 > 1e-6f) e.perEcho = 20 * std::log10(p2 / p1);
  }
  // keep what is shown (the span), drop the rest
  const size_t keep = std::min(total, static_cast<size_t>(e.span * sr_) + 2);
  e.l.resize(keep), e.r.resize(keep);
  e.l.shrink_to_fit(), e.r.shrink_to_fit();
  std::swap(shown_, work_);
  work_ = EchoShape();
}

std::string echoNote(const EchoShape& e, const std::string& timeText) {
  char buf[96];
  if (!e.valid) return "";
  if (e.tap <= 0) return i18n::tr("no echoes");
  if (std::fabs(e.perEcho) < 0.05) return keycaps::fill(i18n::N_("every %s  \xC2\xB7  steady"), {timeText});
  std::snprintf(buf, sizeof buf, "%+.1f dB", e.perEcho);
  return keycaps::fill(i18n::N_("every %s  \xC2\xB7  %s each"), {timeText, buf});
}

}  // namespace gl::tracer
