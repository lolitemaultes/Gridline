// Gridline — "utility" pack: visual plugin editors (Scope, Spectrogram,
// Level Meter, Clock, Notes) and the analysis helpers they share.
#include "app/ColourKeep.h"  // K-598
#include "app/GsfLive.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <map>
#include "../../core/I18n.h"
#include "../../core/Params.h"
#include "../../engine/Dsp.h"
#include "utility_candy.h"
#include "utility_widgets.h"
#include "../../app/DuskGridUi.h"
#include "../synths/synths_dusk_ui.h"
#include "../spacefx/k401fx_ui.h"
#include "../dynamics/hb2_parts.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::utility {

using theme::pal;

// ------------------------------------------------------------------ helpers

UtilityFx* liveFx(App& a, const PluginTarget& t) {
  if (t.isChannel()) return nullptr;
  auto rt = a.builder.effectRuntime(t.owner, t.slot);
  return rt && rt->fx ? dynamic_cast<UtilityFx*>(rt->fx.get()) : nullptr;  // owned by the builder's registry
}

bool SpectrumAnalyzer::analyse(const StereoRing* ring, int fftSize, bool window, int channel, uint64_t end, std::vector<float>& outDb) {
  if (fftSize != n_ || window != hann_ || win_.empty()) {
    n_ = fftSize;
    hann_ = window;
    fft_.init(n_);
    re_.assign(static_cast<size_t>(n_), 0.f);
    im_.assign(static_cast<size_t>(n_), 0.f);
    l_.assign(static_cast<size_t>(n_), 0.f);
    r_.assign(static_cast<size_t>(n_), 0.f);
    win_.resize(static_cast<size_t>(n_));
    double sum = 0;
    for (int i = 0; i < n_; ++i) {
      float w = window ? static_cast<float>(0.5 - 0.5 * std::cos(2 * 3.14159265358979 * i / n_)) : 1.0f;
      win_[static_cast<size_t>(i)] = w;
      sum += w;
    }
    norm_ = static_cast<float>(2.0 / sum);
  }
  outDb.assign(static_cast<size_t>(n_ / 2 + 1), -200.f);
  if (!ring) return false;
  bool ok = end ? ring->readAt(end, l_.data(), r_.data(), static_cast<size_t>(n_)) : (ring->readLatest(l_.data(), r_.data(), static_cast<size_t>(n_)), true);
  if (!ok) return false;
  for (int i = 0; i < n_; ++i) {
    size_t k = static_cast<size_t>(i);
    float x = channel == 1 ? l_[k] : channel == 2 ? r_[k] : 0.5f * (l_[k] + r_[k]);
    re_[k] = x * win_[k];
    im_[k] = 0;
  }
  fft_.transform(re_.data(), im_.data(), false);
  for (int k = 0; k <= n_ / 2; ++k) {
    size_t i = static_cast<size_t>(k);
    float mag = std::sqrt(re_[i] * re_[i] + im_[i] * im_[i]) * norm_;
    outDb[i] = 20.0f * std::log10(std::max(mag, 1e-10f));
  }
  return true;
}

float bandDb(const std::vector<float>& bins, double f0, double f1, double sr) {
  if (bins.size() < 2) return -200.f;
  double binHz = sr / (2.0 * static_cast<double>(bins.size() - 1));
  double b0 = f0 / binHz, b1 = f1 / binHz;
  size_t i0 = static_cast<size_t>(std::ceil(b0)), i1 = static_cast<size_t>(std::floor(b1));
  if (i1 >= bins.size()) i1 = bins.size() - 1;
  if (i0 <= i1) {
    float m = -200.f;
    for (size_t i = i0; i <= i1; ++i) m = std::max(m, bins[i]);
    return m;
  }
  double c = gl::clampSafe((b0 + b1) * 0.5, 0.0, static_cast<double>(bins.size() - 1));
  size_t i = static_cast<size_t>(c);
  size_t j = std::min(i + 1, bins.size() - 1);
  double t = c - static_cast<double>(i);
  return static_cast<float>(bins[i] * (1 - t) + bins[j] * t);
}

double axisToHz(double u, double scale, double nyquist) {
  u = std::clamp(u, 0.0, 1.0);
  double lin = 20.0 + u * (nyquist - 20.0), lg = 20.0 * std::pow(nyquist / 20.0, u);
  return std::exp((1 - scale) * std::log(lin) + scale * std::log(lg));
}

double hzToAxis(double hz, double scale, double nyquist) {
  double lo = 0, hi = 1;
  for (int i = 0; i < 40; ++i) {
    double m = (lo + hi) * 0.5;
    (axisToHz(m, scale, nyquist) < hz ? lo : hi) = m;
  }
  return (lo + hi) * 0.5;
}

ImU32 heat(float v) {
  const auto& P = pal();
  v = std::clamp(v, 0.f, 1.f);
  if (v > 0.88f) return theme::mix(P.paper, P.accent, (v - 0.88f) / 0.12f);
  return theme::mix(P.surface950, P.paper, std::pow(v / 0.88f, 2.2f));
}

void Sonogram::update(const StereoRing* ring, double sr, int fftSize, int hop, double rangeDb, double gainDb, double tiltDbOct, double scale,
                      int columns, int rowCount) {
  if (columns != cols || rowCount != rows) {
    cols = std::max(1, columns);
    rows = std::max(1, rowCount);
    img.assign(static_cast<size_t>(cols * rows), 0.f);
    head = 0;
    lastPos = 0;
  }
  if (!ring) return;
  uint64_t w = ring->written();
  lastPos = StereoRing::resume(lastPos, w, static_cast<size_t>(fftSize), static_cast<size_t>(hop));
  int added = 0;
  while (lastPos + static_cast<uint64_t>(hop) <= w && added < 32) {
    lastPos += static_cast<uint64_t>(hop);
    ++added;
    if (lastPos < static_cast<uint64_t>(fftSize)) continue;
    if (!an.analyse(ring, fftSize, true, 0, lastPos, bins)) continue;  // no column for sound that is gone
    float* col = &img[static_cast<size_t>(head * rows)];
    double nyq = sr * 0.5;
    for (int r = 0; r < rows; ++r) {
      double u0 = static_cast<double>(r) / rows, u1 = static_cast<double>(r + 1) / rows;
      double f0 = axisToHz(u0, scale, std::min(nyq, 20000.0)), f1 = axisToHz(u1, scale, std::min(nyq, 20000.0));
      double db = bandDb(bins, f0, f1, sr) + gainDb + tiltDbOct * std::log2(std::max(20.0, (f0 + f1) * 0.5) / 1000.0);
      col[r] = static_cast<float>(std::clamp((db + rangeDb) / rangeDb, 0.0, 1.0));
    }
    head = (head + 1) % cols;
  }
}

void Sonogram::draw(ImDrawList* dl, ImVec2 p0, ImVec2 p1) const {
  if (cols <= 0 || rows <= 0) return;
  float cw = (p1.x - p0.x) / cols, rh = (p1.y - p0.y) / rows;
  for (int c = 0; c < cols; ++c) {
    int src = (head + c) % cols;  // oldest on the left
    const float* col = &img[static_cast<size_t>(src * rows)];
    float x0 = p0.x + c * cw, x1 = x0 + cw + 0.5f;
    int r = 0;
    while (r < rows) {
      int q = static_cast<int>(col[r] * 40.0f);
      int e = r + 1;
      while (e < rows && static_cast<int>(col[e] * 40.0f) == q) ++e;
      if (q > 0) dl->AddRectFilled(ImVec2(x0, p1.y - e * rh), ImVec2(x1, p1.y - r * rh + 0.5f), heat(static_cast<float>(q) / 40.0f));
      r = e;
    }
  }
}

ImU32 captionInk() { return dusk::colors().textFaint; }  // K-660: the older display's captions and scales in the ink of the newer one's
void panelBg(ImDrawList* dl, ImVec2 p0, ImVec2 p1) { dl->AddRectFilled(p0, p1, pal().surface950, 6); }

void textAt(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, ImU32 col, const char* text) {
  ImGui::PushFont(font, size);
  dl->AddText(pos, col, text);
  ImGui::PopFont();
}

void textCentred(ImDrawList* dl, ImFont* font, float size, ImVec2 c, ImU32 col, const char* text) {
  ImGui::PushFont(font, size);
  ImVec2 ts = ImGui::CalcTextSize(text);
  dl->AddText(ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), col, text);
  ImGui::PopFont();
}

std::string fmtDb(float db, const char* suffix) {
  char buf[32];
  if (db <= -100.f)
    std::snprintf(buf, sizeof buf, "-inf%s", suffix);
  else
    std::snprintf(buf, sizeof buf, "%+.1f%s", db, suffix);
  return buf;
}

namespace {

float toDb(float lin) { return lin > 1e-7f ? 20.0f * std::log10(lin) : -140.f; }

// Meter needle state: fall rate, peak hold, clip latch.
struct Ballistic {
  float disp = -140, hold = -140, holdLeft = 0;
  bool clip = false;
  void feed(float db, float dt, float holdSec, float fall) {
    disp = std::max(db, disp - fall * dt);
    if (db >= hold) {
      hold = db;
      holdLeft = holdSec;
    } else if ((holdLeft -= dt) < 0) {
      hold = std::max(disp, hold - fall * dt);
    }
    if (db > 0.0f) clip = true;
  }
};

// Vertical stereo-capable bar with a dB scale on the left.
void meterBar(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float db, float rmsDb, float holdDb, bool clip, float lo, float hi) {
  colourlog::keep(p0, p1, "meter");
  const auto& P = pal();
  auto y = [&](float d) { return p1.y - (gl::clampSafe(d, lo, hi) - lo) / (hi - lo) * (p1.y - p0.y); };
  dl->AddRectFilled(p0, p1, P.dark ? P.surface800 : P.well, 3);  // K-457: an empty bar is a recessed well in Light
  float yv = y(db);
  float y0 = y(0.f), y6 = y(-6.f);
  // Segments coloured by zone: under -6, -6..0, over 0.
  if (db > lo) {
    dl->AddRectFilled(ImVec2(p0.x, std::max(yv, y6)), p1, P.meterLow, 3);
    if (yv < y6) dl->AddRectFilled(ImVec2(p0.x, std::max(yv, y0)), ImVec2(p1.x, y6), P.meterMid);
    if (yv < y0) dl->AddRectFilled(ImVec2(p0.x, yv), ImVec2(p1.x, y0), P.danger);
  }
  if (rmsDb > lo) {
    float yr = y(rmsDb);
    dl->AddRectFilled(ImVec2(p0.x + (p1.x - p0.x) * 0.3f, yr), ImVec2(p1.x - (p1.x - p0.x) * 0.3f, p1.y), P.dark ? theme::withAlpha(P.paper, 0.55f) : theme::withAlpha(P.ink, 0.30f), 2);
  }
  if (holdDb > lo) dl->AddLine(ImVec2(p0.x, y(holdDb)), ImVec2(p1.x, y(holdDb)), holdDb > 0 ? P.danger : P.dark ? P.paper : P.text, 2.0f);
  (void)clip;
}

void dbScale(App& a, ImDrawList* dl, float x, float yTop, float yBot, float lo, float hi, float step, bool right) {
  const auto& P = pal();
  for (float d = hi; d >= lo - 0.01f; d -= step) {
    float yy = yBot - (d - lo) / (hi - lo) * (yBot - yTop);
    char buf[12];
    std::snprintf(buf, sizeof buf, d > 0 ? "+%.0f" : "%.0f", d);
    ImGui::PushFont(a.fontMono, 10.0f);
    ImVec2 ts = ImGui::CalcTextSize(buf);
    dl->AddText(ImVec2(right ? x : x - ts.x, yy - ts.y * 0.5f), std::fabs(d) < 0.01f ? P.text : captionInk(), buf);
    ImGui::PopFont();
  }
}

// ==================================================================== scope

struct ScopeUi {
  std::vector<float> wl, wr, vl, vr;
  std::vector<float> spec, peak, bins;
  SpectrumAnalyzer an;
  Sonogram sono;
  Ballistic bl[2];
  float tpMax = 0;
  std::deque<float> history;  // momentary loudness, 10 per second
  double histClock = 0;
};
std::map<uint64_t, ScopeUi> scopeUis;

float labelWidth(ImFont* f, float pt, const char* s) {
  ImGui::PushFont(f, pt);
  const float w = ImGui::CalcTextSize(s).x;
  ImGui::PopFont();
  return w;
}

void drawWave(App& a, ImDrawList* dl, ImVec2 p0, ImVec2 p1, const StereoRing* ring, double sr, double windowSec, double gainDb, ScopeUi& ui,
              bool frozen) {
  const auto& P = pal();
  panelBg(dl, p0, p1);
  const ImVec2 box0 = p0;
  p0.x += 18, p0.y += 18;  // K-660: the channel names stand left of the waves, the span above them
  size_t n = scopeWaveFrames(windowSec, sr, 64.0);
  if (!frozen || ui.wl.size() != n * 2) {
    ui.wl.assign(n * 2, 0.f);
    ui.wr.assign(n * 2, 0.f);
    if (ring) ring->readLatest(ui.wl.data(), ui.wr.data(), n * 2);
  }
  // Trigger: last rising zero crossing of the mid signal in the older half.
  size_t start = n;
  for (size_t i = n - 1; i > 0; --i) {
    float m0 = ui.wl[i - 1] + ui.wr[i - 1], m1 = ui.wl[i] + ui.wr[i];
    if (m0 < 0 && m1 >= 0) {
      start = i;
      break;
    }
  }
  float g = static_cast<float>(dsp::dbToGain(gainDb));
  float w = p1.x - p0.x, lane = (p1.y - p0.y) * 0.5f;
  const float* ch[2] = {ui.wl.data() + start, ui.wr.data() + start};
  const char* names[2] = {"L", "R"};
  for (int c = 0; c < 2; ++c) {
    float cy = p0.y + lane * (c + 0.5f);
    dl->AddLine(ImVec2(p0.x, cy), ImVec2(p1.x, cy), P.gridBeat);
    int cols = static_cast<int>(w);
    for (int x = 0; x < cols; ++x) {
      size_t a0 = static_cast<size_t>(static_cast<double>(x) / cols * n), a1 = std::max(a0 + 1, static_cast<size_t>(static_cast<double>(x + 1) / cols * n));
      float mn = 1e9f, mx = -1e9f;
      for (size_t i = a0; i < a1 && i < n; ++i) mn = std::min(mn, ch[c][i]), mx = std::max(mx, ch[c][i]);
      if (mn > mx) continue;
      float ya = cy - std::clamp(mx * g, -1.f, 1.f) * lane * 0.45f, yb = cy - std::clamp(mn * g, -1.f, 1.f) * lane * 0.45f;
      dl->AddLine(ImVec2(p0.x + x + 0.5f, ya), ImVec2(p0.x + x + 0.5f, std::max(yb, ya + 1.0f)), c == 0 ? P.paper : theme::withAlpha(P.paper, 0.75f));
    }
    textAt(dl, a.fontMono, 10.5f, ImVec2(box0.x + 6, cy - 7), captionInk(), names[c]);
  }
  char buf[32];
  std::snprintf(buf, sizeof buf, "%.0f ms", scopeWaveShownSec(windowSec, sr, 64.0) * 1000);  // K-535: the span shown
  textAt(dl, a.fontMono, 10.0f, ImVec2(p1.x - 6 - labelWidth(a.fontMono, 10.0f, buf), box0.y + 4), captionInk(), buf);
}

void drawSpectrum(App& a, ImDrawList* dl, ImVec2 p0, ImVec2 p1, const StereoRing* ring, double sr, int fftSize, double rangeDb,
                  double tilt, double gainDb, ScopeUi& ui, bool frozen) {
  const auto& P = pal();
  panelBg(dl, p0, p1);
  const ImVec2 box0 = p0, box1 = p1;
  p0.x += 34, p1.y -= 17;  // K-660: the levels stand left of the curve, the frequencies under it
  float w = p1.x - p0.x, h = p1.y - p0.y;
  const double top = 6.0;
  auto yOf = [&](double db) { return p0.y + static_cast<float>((top - db) / (rangeDb + top)) * h; };
  float lastX = -1e9f;
  for (double f : {50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0}) {
    float x = pui::freqToX(f, p0.x, w);
    dl->AddLine(ImVec2(x, p0.y), ImVec2(x, p1.y), f == 100.0 || f == 1000.0 || f == 10000.0 ? P.gridBar : P.gridStep);
    char buf[48];
    std::snprintf(buf, sizeof buf, f >= 1000 ? "%gk" : "%g", f >= 1000 ? f / 1000 : f);
    if (dusk::lg::tracing()) std::fprintf(stderr, "plottick hz %.4f %.1f %.1f\n", f, x, p0.y + h * 0.5f);  // (dev: k660_graph_pointer_app)
    const float tw = labelWidth(a.fontMono, 10.0f, buf);
    if (x - tw * 0.5f > lastX + 6 && x + tw * 0.5f < box1.x - 2) textAt(dl, a.fontMono, 10.0f, ImVec2(x - tw * 0.5f, box1.y - 14), captionInk(), buf), lastX = x + tw * 0.5f;
  }
  float lastY = -1e9f;
  for (double d = 0; d >= -rangeDb; d -= 12) {
    float y = yOf(d);
    dl->AddLine(ImVec2(p0.x, y), ImVec2(p1.x, y), d == 0 ? P.lineStrong : P.gridStep);
    if (dusk::lg::tracing()) std::fprintf(stderr, "plottick db %.4f %.1f %.1f\n", d, p0.x + w * 0.5f, y);  // (dev: k660_graph_pointer_app)
    if (y - lastY < 11 || y > p1.y - 5) continue;  // (no room for every 12 dB in a small view)
    lastY = y;
    char buf[12];
    std::snprintf(buf, sizeof buf, "%.0f", d);
    textAt(dl, a.fontMono, 10.0f, ImVec2(p0.x - 6 - labelWidth(a.fontMono, 10.0f, buf), std::max(box0.y + 1, y - 6)), captionInk(), buf);
  }
  const int N = std::max(16, static_cast<int>(w / 2));
  if (static_cast<int>(ui.spec.size()) != N) {
    ui.spec.assign(static_cast<size_t>(N), -200.f);
    ui.peak.assign(static_cast<size_t>(N), -200.f);
  }
  float dt = ImGui::GetIO().DeltaTime;
  if (!frozen) {
    ui.an.analyse(ring, fftSize, true, 0, 0, ui.bins);
    for (int k = 0; k < N; ++k) {
      double f0 = 20.0 * std::pow(1000.0, static_cast<double>(k) / N), f1 = 20.0 * std::pow(1000.0, static_cast<double>(k + 1) / N);
      float db = bandDb(ui.bins, f0, f1, sr) + static_cast<float>(gainDb + tilt * std::log2(std::sqrt(f0 * f1) / 1000.0));
      float& s = ui.spec[static_cast<size_t>(k)];
      s = db > s ? s + (db - s) * 0.7f : std::max(db, s - 40.0f * dt);
      float& pk = ui.peak[static_cast<size_t>(k)];
      pk = std::max(s, pk - 8.0f * dt);
    }
  }
  std::vector<ImVec2> line(static_cast<size_t>(N)), peaks(static_cast<size_t>(N));
  for (int k = 0; k < N; ++k) {
    float x = p0.x + w * (k + 0.5f) / N;
    line[static_cast<size_t>(k)] = ImVec2(x, gl::clampSafe(yOf(ui.spec[static_cast<size_t>(k)]), p0.y, p1.y));
    peaks[static_cast<size_t>(k)] = ImVec2(x, gl::clampSafe(yOf(ui.peak[static_cast<size_t>(k)]), p0.y, p1.y));
  }
  for (int k = 0; k + 1 < N; ++k) {
    ImVec2 q[4] = {line[static_cast<size_t>(k)], line[static_cast<size_t>(k + 1)], ImVec2(line[static_cast<size_t>(k + 1)].x, p1.y),
                   ImVec2(line[static_cast<size_t>(k)].x, p1.y)};
    dl->AddConvexPolyFilled(q, 4, theme::withAlpha(P.text, 0.10f));
  }
  dl->AddPolyline(peaks.data(), N, theme::withAlpha(P.accent, 0.6f), 0, 1.0f);
  dl->AddPolyline(line.data(), N, P.paper, 0, 1.5f);
  ImGuiIO& io = ImGui::GetIO();
  if (ImGui::IsMouseHoveringRect(p0, p1)) {
    double hz = pui::xToFreq(io.MousePos.x, p0.x, w);
    float db = static_cast<float>(top - (io.MousePos.y - p0.y) / h * (rangeDb + top));
    static const char* names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    int note = static_cast<int>(std::lround(69 + 12 * std::log2(hz / 440.0)));
    char buf[96];
    std::snprintf(buf, sizeof buf, "%.0f Hz (%s%d) · %.1f dB", hz, names[((note % 12) + 12) % 12], note / 12 - 1, db);
    a.setHint(buf);
  }
}

void drawVector(App& a, ImDrawList* dl, ImVec2 p0, ImVec2 p1, const StereoRing* ring, double gainDb, int style, float corr, ScopeUi& ui,
                bool frozen) {
  const auto& P = pal();
  panelBg(dl, p0, p1);
  const size_t n = 2048;
  if (!frozen || ui.vl.size() != n) {
    ui.vl.assign(n, 0.f);
    ui.vr.assign(n, 0.f);
    if (ring) ring->readLatest(ui.vl.data(), ui.vr.data(), n);
  }
  float side = std::min(p1.x - p0.x, p1.y - p0.y - 26) - 12;
  ImVec2 c((p0.x + p1.x) * 0.5f, p0.y + 6 + side * 0.5f);
  float rad = side * 0.5f;
  dl->AddCircle(c, rad, P.gridBeat, 64);
  dl->AddCircle(c, rad * 0.5f, P.gridStep, 48);
  float d = rad * 0.7071f;
  dl->AddLine(ImVec2(c.x - d, c.y - d), ImVec2(c.x + d, c.y + d), P.gridStep);
  dl->AddLine(ImVec2(c.x + d, c.y - d), ImVec2(c.x - d, c.y + d), P.gridStep);
  dl->AddLine(ImVec2(c.x, c.y - rad), ImVec2(c.x, c.y + rad), P.gridStep);
  dl->AddLine(ImVec2(c.x - rad, c.y), ImVec2(c.x + rad, c.y), P.gridStep);
  float g = static_cast<float>(dsp::dbToGain(gainDb));
  dl->PushClipRect(ImVec2(c.x - rad, c.y - rad), ImVec2(c.x + rad, c.y + rad), true);
  std::vector<ImVec2> pts(n);
  for (size_t i = 0; i < n; ++i) {
    float x = (ui.vr[i] - ui.vl[i]) * 0.5f * g, y = (ui.vl[i] + ui.vr[i]) * 0.5f * g;
    pts[i] = ImVec2(c.x + x * rad, c.y - y * rad);
  }
  if (style == 0)
    dl->AddPolyline(pts.data(), static_cast<int>(n), theme::withAlpha(P.paper, 0.45f), 0, 1.0f);
  else
    for (const auto& q : pts) dl->AddRectFilled(ImVec2(q.x - 0.8f, q.y - 0.8f), ImVec2(q.x + 0.8f, q.y + 0.8f), theme::withAlpha(P.paper, 0.6f));
  dl->PopClipRect();
  ImGui::PushFont(a.fontMono, 10.0f);  // (K-660: after the trace, on the panel's ground)
  dusk::plotLabel(dl, ImVec2(c.x - d - 12, c.y - d - 12), captionInk(), "L", P.surface950);
  dusk::plotLabel(dl, ImVec2(c.x + d + 4, c.y - d - 12), captionInk(), "R", P.surface950);
  dusk::plotLabel(dl, ImVec2(c.x + 6, c.y - rad + 1), captionInk(), "M", P.surface950);
  ImGui::PopFont();
  // Correlation strip.
  float by = p1.y - 16, bx0 = p0.x + 26, bx1 = p1.x - 26;
  dl->AddRectFilled(ImVec2(bx0, by), ImVec2(bx1, by + 6), P.surface800, 3);
  float cx = (bx0 + bx1) * 0.5f;
  dl->AddLine(ImVec2(cx, by - 2), ImVec2(cx, by + 8), P.gridBar);
  float mx = cx + std::clamp(corr, -1.f, 1.f) * (bx1 - bx0) * 0.5f;
  dl->AddRectFilled(ImVec2(std::min(cx, mx), by), ImVec2(std::max(cx, mx), by + 6), corr < 0 ? P.danger : P.text, 3);
  textAt(dl, a.fontMono, 10.0f, ImVec2(p0.x + 6, by - 4), captionInk(), "-1");
  textAt(dl, a.fontMono, 10.0f, ImVec2(p1.x - 20, by - 4), captionInk(), "+1");
}

void drawLoudness(App& a, ImDrawList* dl, ImVec2 p0, ImVec2 p1, LevelState* lv, int meterMode, float holdSec, float fall, ScopeUi& ui,
                  bool frozen) {
  const auto& P = pal();
  panelBg(dl, p0, p1);
  float dt = ImGui::GetIO().DeltaTime;
  float pk[2] = {0, 0}, rm[2] = {0, 0}, vu[2] = {0, 0};
  if (lv && !frozen) {
    pk[0] = lv->peakL.exchange(0);
    pk[1] = lv->peakR.exchange(0);
    rm[0] = lv->rmsL.load();
    rm[1] = lv->rmsR.load();
    vu[0] = lv->vuL.load();
    vu[1] = lv->vuR.load();
    for (int c = 0; c < 2; ++c) {
      float v = meterMode == 1 ? rm[c] : meterMode == 2 ? vu[c] : pk[c];
      ui.bl[c].feed(toDb(v), dt, holdSec, fall);
    }
    ui.histClock += dt;
    while (ui.histClock >= 0.1) {
      ui.histClock -= 0.1;
      ui.history.push_back(lv->momentary.load());
      while (ui.history.size() > 300) ui.history.pop_front();
    }
  }
  // Bars.
  const float lo = -60, hi = 6;
  float bt = p0.y + 22, bb = p1.y - 12;
  float bx = p0.x + 34, bw = (p1.y - p0.y) > 220 ? 22.f : 14.f;
  textAt(dl, a.fontMono, 10.0f, ImVec2(bx + bw * 2 + 10, bb - 12), captionInk(), meterMode == 1 ? "RMS" : meterMode == 2 ? "VU" : "PEAK");
  dbScale(a, dl, p0.x + 28, bt, bb, lo, hi, 6, false);
  for (int c = 0; c < 2; ++c) {
    ImVec2 q0(bx + c * (bw + 6), bt), q1(bx + c * (bw + 6) + bw, bb);
    meterBar(dl, q0, q1, ui.bl[c].disp, meterMode == 3 ? toDb(lv ? (c ? lv->rmsR.load() : lv->rmsL.load()) : 0) : -200, ui.bl[c].hold, ui.bl[c].clip, lo, hi);
    dl->AddCircleFilled(ImVec2((q0.x + q1.x) * 0.5f, p0.y + 12), 4, ui.bl[c].clip ? P.danger : P.surface700);
  }
  // Readouts.
  float rx = bx + bw * 2 + 50, ry = p0.y + 8;
  auto readout = [&](const char* label, const std::string& value, float size, ImU32 col) {
    textAt(dl, a.fontMono, 10.0f, ImVec2(rx, ry), captionInk(), label);
    textAt(dl, a.fontMonoBold, size, ImVec2(rx, ry + 12), col, value.c_str());
    ry += size + 18;
  };
  auto lu = [](float v) { return v <= kNoLoudness + 1 ? std::string("--.-") : fmtDb(v); };
  float M = lv ? lv->momentary.load() : kNoLoudness, S = lv ? lv->shortTerm.load() : kNoLoudness, I = lv ? lv->integrated.load() : kNoLoudness;
  float colW = std::max(110.f, (p1.x - rx) * 0.5f);
  float ry0 = ry;
  readout("MOMENTARY LUFS", lu(M), 24, P.paper);
  readout("SHORT-TERM LUFS", lu(S), 20, P.text);
  readout("INTEGRATED LUFS", lu(I), 20, P.text);
  float rowEnd = ry;
  rx += colW;
  ry = ry0;
  char buf[32];
  std::snprintf(buf, sizeof buf, "%.1f LU", lv ? lv->range.load() : 0.f);
  readout("RANGE", buf, 16, P.text);
  float tp = lv ? lv->maxTruePeak.load() : 0.f;
  readout("TRUE PEAK MAX", fmtDb(toDb(tp), " dBTP"), 16, tp > 1.0f ? P.danger : P.text);
  readout("CORRELATION", [&] {
    char b[16];
    std::snprintf(b, sizeof b, "%+.2f", lv ? lv->correlation.load() : 0.f);
    return std::string(b);
  }(), 16, P.text);
  // Momentary history (last 30 s).
  float hx0 = bx + bw * 2 + 50, hy0 = std::max(rowEnd, ry) + 4, hx1 = p1.x - 8, hy1 = p1.y - 8;
  if (hy1 - hy0 > 24) {
    dl->AddRectFilled(ImVec2(hx0, hy0), ImVec2(hx1, hy1), P.surface900, 4);
    auto hy = [&](float l) { return hy1 - (std::clamp(l, -48.f, 0.f) + 48.f) / 48.f * (hy1 - hy0); };
    for (float ref : {-23.f, -14.f}) {
      dl->AddLine(ImVec2(hx0, hy(ref)), ImVec2(hx1, hy(ref)), P.gridStep);
      std::snprintf(buf, sizeof buf, "%.0f", ref);
      textAt(dl, a.fontMono, 9.5f, ImVec2(hx1 - 22, hy(ref) - 12), captionInk(), buf);
    }
    std::vector<ImVec2> pts;
    size_t k = 0;
    for (float l : ui.history) {
      float x = hx1 - (static_cast<float>(ui.history.size() - k) / 300.f) * (hx1 - hx0);
      ++k;
      if (l <= kNoLoudness + 1) continue;
      pts.push_back(ImVec2(x, hy(l)));
    }
    if (pts.size() > 1) dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), P.paper, 0, 1.5f);
  }
}

}  // namespace

// --------------------------------------------------------- reference skins
namespace {

// Visual-tool family (input / sheet panels, per-sheet wheel colours).
const skin::Skin& scopeSkin() {
  static const skin::Skin k = [] {
    skin::Skin s = skin::Skin::fl(0x31373B, 0x363C40, 0x3B4144, 0x50A0FF, 0x42474A, 0xC1C7CB);
    s.lcdBg = skin::hex(0x262B2F);
    s.lcdText = skin::hex(0x9FA8AD);
    s.handle = skin::hex(0x6196D6);
    s.select = skin::hex(0xFFBC40);
    s.valueBg = skin::hex(0x262B2F);
    s.valueText = skin::hex(0xC1C7CB);
    s.graphBg = skin::hex(0x14181A);
    return s;
  }();
  return k;
}

// Small labelled text in a form row (vertically centred on cy).
void rowLabel(ImDrawList* dl, const skin::Form& F, float x, float cy, const skin::Skin& k, const char* s) {
  float fs = F.font(8.0f);
  skin::text(dl, ImVec2(F.p(x, 0).x, F.p(0, cy).y - fs * 0.62f), k.text, s, fs);
}

}  // namespace

// c080: the reference display engine's editor (Tabs and inspector, at the end of this file).
void editorScopeRef(App& a, const PluginTarget& t, float width);

void editorScope(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  if (val(st, ScEngine) >= 0.5f) {
    editorScopeRef(a, t, width);
    return;
  }
  width = std::floor(width * 860.0f / 960.0f);  // c080: the legacy display keeps its own size (it was 860 wide)
  const skin::Skin K = gl::skin::themed(scopeSkin());
  constexpr float kW = 592, kH = 315;
  skin::Form F = skin::Form::fit(width, kW);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  skin::panel(dl, F.o, F.p(kW, kH), K, 4);
  skin::Scope scope(K);
  const auto& P = pal();
  UtilityFx* fx = liveFx(a, t);
  const StereoRing* ring = fx ? fx->ring() : nullptr;
  LevelState* lv = fx ? fx->levels() : nullptr;
  ScopeUi& ui = scopeUis[t.key()];
  const double sr = a.engine.sampleRate();
  int mode = std::clamp(static_cast<int>(val(st, ScMode) + 0.5f), 0, SvCount - 1);
  bool frozen = val(st, ScFreeze) >= 0.5f;
  const float fs = F.font(8.0f);

  // ---- INPUT panel ----
  soberPanel(dl, F, 7, 7, 116, 204, K, "INPUT");
  skin::vslider(a, t, ScGain, F.p(14, 24), F.sz(34, 112), K, K.fill, true);
  rowLabel(dl, F, 15, 145, K, "GAIN");
  {
    char buf[24];
    std::snprintf(buf, sizeof buf, "%+.1f dB", val(st, ScGain));
    skin::lcd(dl, F.p(56, 24), F.p(116, 40), K, buf, fs);
  }
  if (skin::button("##reset", F.p(56, 92), F.sz(60, 36), K, "RESET", false, fs) && lv) {
    lv->resetRequest.store(true);
    ui.bl[0] = ui.bl[1] = Ballistic{};
    ui.history.clear();
  }
  if (ImGui::IsItemHovered()) a.setHint("Restart the integrated loudness, range and peak memory");
  {
    static const char* eng[2] = {"OLD", "REF"};
    skin::switchSel(a, t, ScEngine, F.p(56, 139), F.sz(60, 14), K, eng, 2, true);
  }
  skin::toggle(a, t, ScFreeze, F.p(13, 156), F.sz(104, 48), K, i18n::tr(frozen ? "FROZEN" : "HOLD"), F.font(10));

  // ---- visual ----
  ImVec2 p = F.p(131, 7), e = F.p(585, 211);
  ImVec2 sz(e.x - p.x, e.y - p.y);
  ImGui::SetCursorScreenPos(p);
  ImGui::InvisibleButton("##display", sz);
  double gain = val(st, ScGain), win = val(st, ScWindow, 0.04), range = val(st, ScRange, 96), tilt = val(st, ScTilt, 3);
  int fftSize = 1024 << std::clamp(static_cast<int>(val(st, ScRes, 2) + 0.5f), 0, 3);
  int meterMode = static_cast<int>(val(st, ScMeterMode, 3) + 0.5f);
  float hold = val(st, ScHold, 1.5f), fall = val(st, ScDecay, 18);
  int vecMode = static_cast<int>(val(st, ScVecMode) + 0.5f);
  float corr = lv ? lv->correlation.load() : 0.f;
  auto sonogram = [&](ImVec2 q0, ImVec2 q1) {
    panelBg(dl, q0, q1);
    const ImVec2 s0(q0.x + 34, q0.y);  // K-660: the frequencies stand in the gutter
    if (!frozen)
      ui.sono.update(ring, sr, std::min(fftSize, 4096), 512, range, gain, tilt, 1.0, std::max(32, static_cast<int>((q1.x - s0.x) / 3)),
                     std::max(24, static_cast<int>((q1.y - q0.y) / 3)));
    ui.sono.draw(dl, s0, q1);
    for (double f : {100.0, 1000.0, 10000.0}) {
      float y = q1.y - static_cast<float>(hzToAxis(f, 1.0, std::min(sr * 0.5, 20000.0))) * (q1.y - q0.y);
      char buf[12];
      std::snprintf(buf, sizeof buf, f >= 1000 ? "%gk" : "%g", f >= 1000 ? f / 1000 : f);
      dl->AddLine(ImVec2(s0.x - 4, y), ImVec2(s0.x, y), P.text);
      textAt(dl, a.fontMono, 10.0f, ImVec2(s0.x - 7 - labelWidth(a.fontMono, 10.0f, buf), y - 7), P.text, buf);
    }
  };
  switch (mode) {
    case SvOsc: drawWave(a, dl, p, e, ring, sr, win, gain, ui, frozen); break;
    case SvSpectrum: drawSpectrum(a, dl, p, e, ring, sr, fftSize, range, tilt, gain, ui, frozen); break;
    case SvSonogram: sonogram(p, e); break;
    case SvVector: drawVector(a, dl, p, e, ring, gain, vecMode, corr, ui, frozen); break;
    case SvMeters: drawLoudness(a, dl, p, e, lv, meterMode, hold, fall, ui, frozen); break;
    default: {
      float hw = (sz.x - 6) * 0.5f, hh = (sz.y - 6) * 0.5f;
      float vw = std::min(hh + 20, hw * 0.45f);
      drawWave(a, dl, p, ImVec2(p.x + hw, p.y + hh), ring, sr, win, gain, ui, frozen);
      drawSpectrum(a, dl, ImVec2(p.x + hw + 6, p.y), ImVec2(e.x, p.y + hh), ring, sr, fftSize, range, tilt, gain, ui, frozen);
      drawVector(a, dl, ImVec2(p.x, p.y + hh + 6), ImVec2(p.x + vw, e.y), ring, gain, vecMode, corr, ui, frozen);
      drawLoudness(a, dl, ImVec2(p.x + vw + 6, p.y + hh + 6), e, lv, meterMode, hold, fall, ui, frozen);
      break;
    }
  }
  if (!ring) textCentred(dl, a.fontRegular, 13, ImVec2((p.x + e.x) * 0.5f, (p.y + e.y) * 0.5f), P.textDim, i18n::tr("Waiting for audio…"));
  // (K-539: no "FROZEN" stamp in the display: it lay on the views' axis labels; the lit Freeze switch beside it
  // reads FROZEN)

  // ---- settings sheet for the current view ----
  static const char* sheetNames[SvCount] = {"OSCILLOSCOPE", "SPECTRUM", "SONOGRAM", "VECTORSCOPE", "METER", "GRID"};
  constexpr float sx = 7, sy = 219;
  soberPanel(dl, F, sx, sy, 578, 57, K, sheetNames[mode]);
  const ImU32 blue = skin::hex(0x50A0FF), orange = skin::hex(0xFFA600), lime = skin::hex(0xBCFF40), red = skin::hex(0xFF4060);
  auto wheelAt = [&](int param, float x, ImU32 fill) {
    skin::wheel(a, t, param, F.p(sx + x, sy + 12), 40 * F.s, K, skin::WheelBigLine, fill);
  };
  auto label = [&](float x, const char* s) { rowLabel(dl, F, sx + x, sy + 32, K, s); };
  auto menu = [&](int param, float x, float w) { skin::menuBox(a, t, param, F.p(sx + x, sy + 21), F.sz(w, 22), K, fs); };
  auto valueAt = [&](int param, float x) {
    auto d = describeParam(a.doc.song(), t.pid(param));
    if (!d) return;
    std::string v = d->format(val(st, param));
    skin::valueStrip(dl, F.p(sx + x, sy + 25), F.p(sx + x + 52, sy + 39), K, v.c_str(), fs);
  };
  if (mode == SvOsc) {
    label(10, "WINDOW");
    wheelAt(ScWindow, 58, blue);
    valueAt(ScWindow, 102);
    label(215, "VECTOR");
    menu(ScVecMode, 262, 101);
  } else if (mode == SvSpectrum || mode == SvSonogram || mode == SvGrid) {
    label(10, "MAX RES");
    menu(ScRes, 70, 80);
    label(162, "SLOPE");
    wheelAt(ScTilt, 205, orange);
    valueAt(ScTilt, 249);
    label(310, "DB RANGE");
    wheelAt(ScRange, 375, orange);
    valueAt(ScRange, 419);
    if (mode == SvGrid) {
      label(478, "WIN");
      wheelAt(ScWindow, 512, blue);
    }
  } else if (mode == SvVector) {
    label(10, "MODE");
    menu(ScVecMode, 52, 101);
  } else if (mode == SvMeters) {
    label(10, "MODE");
    menu(ScMeterMode, 52, 101);
    label(170, "HOLD TIME");
    wheelAt(ScHold, 245, lime);
    valueAt(ScHold, 289);
    label(366, "DECAY");
    wheelAt(ScDecay, 415, lime);
    valueAt(ScDecay, 459);
  }
  (void)red;

  // ---- view tabs ----
  {
    static const char* tabs[SvCount] = {"WAVE", "SPECTRUM", "SONO", "VECTOR", "METER", "GRID"};
    skin::switchSel(a, t, ScMode, F.p(6, 283), F.sz(450, 26), K, tabs, SvCount, true);
  }
  F.end(kW, kH);
}

// ============================================================== spectrogram

namespace {
struct SpectroUi {
  SpectrumAnalyzer an[2];
  std::vector<float> bins[2], bars[2], peaks[2], peakAge[2];
  Sonogram sono;
};
std::map<uint64_t, SpectroUi> spectroUis;

}  // namespace

// Spectrogram (approved Option A): the title band; the display on the left with its frequency axis under it and
// its level axis (0 dB at the top, 90 dB range) at the left; the Display card on the right (mode, stereo, peaks,
// windowing, speed, amp and log scale). The sonogram keeps its heat scale (data); everything else comes from the
// theme. Grid: cards 12 px from the edges and 8 px apart; the display and the card share one top and bottom.
void editorSpectro(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  constexpr float kW = 720, kH = 352, kSplit = 488;
  ImGui::PushID("gl.spectro");
  const dusk::Canvas cv = dusk::begin(width, kW, kH, pui::headerDrawn(t) ? 40.0f : -1.0f);  // B2: the band carries only the name
  dusk::lg::traceCanvas(cv);
  const auto& C = cv.c;
  ImDrawList* dl = cv.dl;
  const ImU32 col = k401fx::familyColour("gl.spectro");
  k401fx::titleBand(a, cv, "gl.spectro", kW);
  UtilityFx* fx = liveFx(a, t);
  const StereoRing* ring = fx ? fx->ring() : nullptr;
  SpectroUi& ui = spectroUis[t.key()];
  const double sr = a.engine.sampleRate(), nyq = std::min(sr * 0.5, 22000.0);
  const int mode = static_cast<int>(val(st, SgMode) + 0.5f);
  const bool stereo = val(st, SgStereo) >= 0.5f, peaksOn = val(st, SgPeaks, 1) >= 0.5f, windowOn = val(st, SgWindow, 1) >= 0.5f;
  const double amp = val(st, SgAmp), scale = val(st, SgScale, 0.8f);
  const int speed = static_cast<int>(val(st, SgSpeed, 1) + 0.5f);
  const float fallRate[3] = {12.f, 30.f, 70.f};
  const double rangeDb = 90;

  // ---- the display (x 12..488, y 44..340): the plot inside with a level gutter left and a frequency strip under it
  const auto [w0, w1] = dusk::well(cv, 12, 44, kSplit - 12, kH - 12 - 44);
  // (K-660: the sonogram has its frequencies in the same gutter; they used to be drawn first and covered by the picture)
  const ImVec2 p(w0.x + cv.d(30.0f), w0.y + cv.d(8.0f)), e(w1.x - cv.d(8.0f), w1.y - cv.d(mode == SpSonogram ? 8.0f : 22.0f));
  const ImVec2 sz(e.x - p.x, e.y - p.y);
  ImGui::SetCursorScreenPos(w0);
  ImGui::InvisibleButton("##spectro", ImVec2(std::max(1.0f, w1.x - w0.x), std::max(1.0f, w1.y - w0.y)));
  const bool hov = ImGui::IsItemHovered();
  ImGui::PushFont(app().fontMono, cv.font(9.5f));
  const float fpx = cv.font(9.5f);
  // (K-660: at a low log scale the low frequencies close up: a label that would touch one already placed is left out)
  const float axis = mode == SpSonogram ? sz.y : sz.x;
  float taken[9][2];
  int nTaken = 0;
  for (double f : {10000.0, 1000.0, 100.0, 5000.0, 500.0, 50.0, 20000.0, 2000.0, 200.0}) {  // the labels that matter most first
    if (f > nyq) continue;
    const float at = static_cast<float>(hzToAxis(f, scale, nyq)) * axis;
    char buf[12];
    std::snprintf(buf, sizeof buf, f >= 1000 ? "%gk" : "%g", f >= 1000 ? f / 1000 : f);
    const bool major = f == 100.0 || f == 1000.0 || f == 10000.0;
    const float tw = ImGui::CalcTextSize(buf).x, half = mode == SpSonogram ? fpx * 0.6f : tw * 0.5f + cv.d(3.0f);
    bool label = major || f == 500.0 || f == 5000.0 || (f == 50.0 && mode != SpSonogram);
    for (int k = 0; k < nTaken; ++k) label = label && (at + half <= taken[k][0] || at - half >= taken[k][1]);
    if (label) taken[nTaken][0] = at - half, taken[nTaken][1] = at + half, ++nTaken;
    if (mode == SpSonogram) {
      if (!label) continue;
      const float y = e.y - at;
      dl->AddLine(ImVec2(p.x - cv.d(3.0f), y), ImVec2(p.x, y), C.textFaint);
      dl->AddText(app().fontMono, fpx, ImVec2(p.x - cv.d(5.0f) - tw, y - fpx * 0.6f), C.textDim, buf);
      if (dusk::lg::tracing()) std::fprintf(stderr, "plottick hz %.4f %.1f %.1f\n", f, p.x + sz.x * 0.5f, y);  // (dev: k660_graph_pointer_app)
    } else {
      const float x = p.x + at;
      dl->AddLine(ImVec2(x, p.y), ImVec2(x, e.y), major ? C.gridLine : C.gridSub);
      if (label) dl->AddText(app().fontMono, fpx, ImVec2(x - tw * 0.5f, e.y + cv.d(5.0f)), C.textDim, buf);
      if (dusk::lg::tracing()) std::fprintf(stderr, "plottick hz %.4f %.1f %.1f\n", f, x, p.y + sz.y * 0.5f);  // (dev: k660_graph_pointer_app)
    }
  }
  if (mode != SpSonogram) {  // level axis: 0 dB at the top of each channel's half
    const int halves = stereo ? 2 : 1;
    for (int c = 0; c < halves; ++c)
      for (int db : {-24, -48, -72}) {
        const float base = stereo ? (p.y + e.y) * 0.5f : e.y, span = stereo ? sz.y * 0.5f - 4 : sz.y - 4;
        const float dir = stereo && c == 1 ? 1.f : -1.f;
        const float y = base + dir * static_cast<float>((db + rangeDb) / rangeDb) * span;
        dl->AddLine(ImVec2(p.x, y), ImVec2(e.x, y), C.gridSub);
        char buf[8];
        std::snprintf(buf, sizeof buf, "%d", db);
        const float tw = ImGui::CalcTextSize(buf).x;
        dl->AddText(app().fontMono, fpx, ImVec2(p.x - cv.d(4.0f) - tw, y - fpx * 0.6f), C.textDim, buf);
      }
  }
  ImGui::PopFont();
  dl->PushClipRect(p, e, true);
  const float dt = ImGui::GetIO().DeltaTime;
  const ImU32 barLo = theme::withAlpha(col, C.dark ? 0.40f : 0.50f);
  if (mode == SpSonogram) {
    const int hop = speed == 0 ? 1024 : speed == 1 ? 512 : 256;
    ui.sono.update(ring, sr, 2048, hop, rangeDb, amp, 0, scale, std::max(32, static_cast<int>(sz.x / 3)), std::max(24, static_cast<int>(sz.y / 3)));
    ui.sono.draw(dl, p, e);
  } else {
    const int bands = mode == SpBars ? 64 : std::max(32, static_cast<int>(sz.x / 2));
    const int chans = stereo ? 2 : 1;
    for (int c = 0; c < chans; ++c) {
      ui.an[c].analyse(ring, 4096, windowOn, stereo ? c + 1 : 0, 0, ui.bins[c]);
      auto& bars = ui.bars[c];
      auto& pk = ui.peaks[c];
      auto& age = ui.peakAge[c];
      if (static_cast<int>(bars.size()) != bands) {
        bars.assign(static_cast<size_t>(bands), -200.f);
        pk.assign(static_cast<size_t>(bands), -200.f);
        age.assign(static_cast<size_t>(bands), 0.f);
      }
      for (int k = 0; k < bands; ++k) {
        const double f0 = axisToHz(static_cast<double>(k) / bands, scale, nyq), f1 = axisToHz(static_cast<double>(k + 1) / bands, scale, nyq);
        const float db = bandDb(ui.bins[c], f0, f1, sr) + static_cast<float>(amp + 1.5 * std::log2(std::sqrt(f0 * f1) / 1000.0));
        float& b = bars[static_cast<size_t>(k)];
        b = db > b ? db : std::max(db, b - fallRate[speed] * dt);
        if (b >= pk[static_cast<size_t>(k)]) {
          pk[static_cast<size_t>(k)] = b;
          age[static_cast<size_t>(k)] = 0;
        } else if ((age[static_cast<size_t>(k)] += dt) > 0.7f) {
          pk[static_cast<size_t>(k)] -= 20.f * dt;
        }
      }
      const float base = stereo ? (p.y + e.y) * 0.5f : e.y, span = stereo ? sz.y * 0.5f - 4 : sz.y - 4;
      const float dir = stereo && c == 1 ? 1.f : -1.f;
      auto h = [&](float db) { return std::clamp((db + static_cast<float>(rangeDb)) / static_cast<float>(rangeDb), 0.f, 1.f) * span; };
      if (mode == SpBars) {
        const float bw = sz.x / bands;
        for (int k = 0; k < bands; ++k) {
          const float x0 = p.x + k * bw + 1, x1 = p.x + (k + 1) * bw - 1;
          const float hh = h(bars[static_cast<size_t>(k)]);
          if (hh > 0.5f)
            dl->AddRectFilled(ImVec2(x0, std::min(base, base + dir * hh)), ImVec2(x1, std::max(base, base + dir * hh)), theme::mix(barLo, col, hh / span),
                              cv.d(1.0f));
          if (peaksOn) {
            const float yp = base + dir * h(pk[static_cast<size_t>(k)]);
            dl->AddRectFilled(ImVec2(x0, yp - 1), ImVec2(x1, yp + 1), C.textHi);
          }
        }
      } else {
        std::vector<ImVec2> pts(static_cast<size_t>(bands)), pp(static_cast<size_t>(bands));
        for (int k = 0; k < bands; ++k) {
          const float x = p.x + sz.x * (k + 0.5f) / bands;
          pts[static_cast<size_t>(k)] = ImVec2(x, base + dir * h(bars[static_cast<size_t>(k)]));
          pp[static_cast<size_t>(k)] = ImVec2(x, base + dir * h(pk[static_cast<size_t>(k)]));
        }
        for (int k = 0; k + 1 < bands; ++k) {
          ImVec2 q[4] = {pts[static_cast<size_t>(k)], pts[static_cast<size_t>(k + 1)], ImVec2(pts[static_cast<size_t>(k + 1)].x, base),
                         ImVec2(pts[static_cast<size_t>(k)].x, base)};
          if (dir > 0) std::swap(q[0], q[3]), std::swap(q[1], q[2]);
          dl->AddConvexPolyFilled(q, 4, theme::withAlpha(col, C.dark ? 0.20f : 0.24f));
        }
        if (peaksOn) dl->AddPolyline(pp.data(), bands, theme::withAlpha(C.textHi, 0.6f), 0, cv.d(1.0f));
        dl->AddPolyline(pts.data(), bands, col, 0, cv.d(1.6f));
      }
      if (stereo) k401fx::tag(cv, kSplit - 22, c ? kH - 12 - 50 : 52, c ? "R" : "L", C.textDim, 1, true);
    }
    if (stereo) dl->AddLine(ImVec2(p.x, (p.y + e.y) * 0.5f), ImVec2(e.x, (p.y + e.y) * 0.5f), C.gridLine);
  }
  dl->PopClipRect();
  if (!ring) k401fx::tag(cv, (12 + kSplit) * 0.5f, (44 + kH - 12) * 0.5f - 8, "waiting for audio", C.textDim, 0);
  if (hov) {
    const ImGuiIO& io = ImGui::GetIO();
    const double u = std::clamp(mode == SpSonogram ? (e.y - io.MousePos.y) / sz.y : (io.MousePos.x - p.x) / sz.x, 0.0f, 1.0f);
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.0f Hz", axisToHz(u, scale, nyq));
    a.setHint(buf);
  }

  // ---- Display card (x 496..708)
  {
    const float x = kSplit + 8, w = kW - 12 - x, ix = x + 12, iw = w - 24;
    k401fx::section(cv, x, 44, w, kH - 12 - 44, "DISPLAY", col);
    static const char* const kModes[3] = {"Bars", "Lines", "Sonogram"};
    dusk::segSwitch(a, t, cv, SgMode, ix, 70, iw, 24, kModes, 3, 11.0f);
    const dusk::OnOffBlock column(ix, iw, {"Stereo", "Show peaks", "Windowing"});  // K-545: one pair width down the column
    dusk::togglePill(a, t, cv, SgStereo, ix, 102, iw, 24, "Stereo", true, col);
    dusk::togglePill(a, t, cv, SgPeaks, ix, 132, iw, 24, "Show peaks", true, col);
    dusk::togglePill(a, t, cv, SgWindow, ix, 162, iw, 24, "Windowing", true, col);
    k401fx::heading(cv, x + 10, 198, iw, "SPEED");
    static const char* const kSpeeds[3] = {"Slow", "Normal", "Fast"};
    dusk::segSwitch(a, t, cv, SgSpeed, ix, 216, iw, 24, kSpeeds, 3, 11.0f);
    k401fx::knob(a, t, cv, SgAmp, k401fx::cellX(ix, iw, 0, 2), 256, "Amp", col, 90, [](double v) {
      char b[16];
      std::snprintf(b, sizeof b, "%+.1f dB", v);
      return std::string(b);
    });
    k401fx::knob(a, t, cv, SgScale, k401fx::cellX(ix, iw, 1, 2), 256, "Log scale", col, 90, k401fx::pct);
  }
  hb2::traceCanvas(a, t, cv);
  dusk::end(cv);
  ImGui::PopID();
}

// ============================================================== level meter

namespace {
struct MeterUi {
  Ballistic pk[2], rms[2];
  float tpHold = 0;
};
std::map<uint64_t, MeterUi> meterUis;

}  // namespace

// Level Meter (approved Option A): the title band; Level (the stereo meter with its clip lights and the dB ruler)
// on the left; Readout (peak hold, RMS, max sample peak and max true peak: click a max field to reset it) and
// Meter (mode, scale, hold, fall, true peak) on the right. Every colour comes from the theme.
// Grid: cards 12 px from the edges and 8 px apart; Level spans the height of the two right-hand cards.
void editorMeter(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  constexpr float kW = 580, kH = 456, kSplit = 188;
  ImGui::PushID("gl.meter");
  const dusk::Canvas cv = dusk::begin(width, kW, kH, pui::headerDrawn(t) ? 40.0f : -1.0f);  // B2: the band carries only the name
  dusk::lg::traceCanvas(cv);
  const auto& C = cv.c;
  ImDrawList* dl = cv.dl;
  const ImU32 col = k401fx::familyColour("gl.meter");
  k401fx::titleBand(a, cv, "gl.meter", kW);
  UtilityFx* fx = liveFx(a, t);
  LevelState* lv = fx ? fx->levels() : nullptr;
  MeterUi& ui = meterUis[t.key()];
  const int mode = static_cast<int>(val(st, LmMode, 2) + 0.5f);
  const int scale = static_cast<int>(val(st, LmRange) + 0.5f);
  const float lo = scale == 0 ? -36.f : scale == 1 ? -60.f : -96.f, hi = 6.f;
  const float hold = val(st, LmHold, 1.5f), fall = val(st, LmDecay, 20);
  const bool tp = val(st, LmTruePeak, 1) >= 0.5f;
  const float dt = ImGui::GetIO().DeltaTime;
  if (lv) {
    const float pl = tp ? lv->truePeakL.exchange(0) : lv->peakL.exchange(0), pr = tp ? lv->truePeakR.exchange(0) : lv->peakR.exchange(0);
    if (tp) {
      lv->peakL.store(0);
      lv->peakR.store(0);
    }
    ui.pk[0].feed(toDb(pl), dt, hold, fall);
    ui.pk[1].feed(toDb(pr), dt, hold, fall);
    ui.rms[0].feed(toDb(lv->rmsL.load()), dt, hold, fall);
    ui.rms[1].feed(toDb(lv->rmsR.load()), dt, hold, fall);
  }
  auto resetAll = [&]() {
    ui.pk[0].clip = ui.pk[1].clip = false;
    ui.pk[0].hold = ui.pk[1].hold = ui.rms[0].hold = ui.rms[1].hold = -140;
    if (lv) lv->resetRequest.store(true);
  };

  // ---- Level (x 12..188, y 44..444): two bars and the ruler
  {
    k401fx::section(cv, 12, 44, kSplit - 12, kH - 12 - 44, "LEVEL", col);
    constexpr float top = 84, bot = 428;
    auto yOf = [&](float d) { return top + (hi - gl::clampSafe(d, lo, hi)) / (hi - lo) * (bot - top); };
    const float step = scale == 2 ? 12.f : 6.f;
    ImGui::PushFont(app().fontMono, cv.font(9.5f));
    const float fpx = cv.font(9.5f);
    for (float d = hi; d >= lo - 0.01f; d -= step) {
      char buf[12];
      std::snprintf(buf, sizeof buf, d > 0.01f ? "+%.0f" : "%.0f", d);
      const float y = yOf(d);
      dl->AddLine(cv.p(132, y), cv.p(140, y), C.textFaint, 1.0f);
      dl->AddText(app().fontMono, fpx, ImVec2(cv.p(144, 0).x, cv.p(0, y).y - fpx * 0.6f), std::fabs(d) < 0.01f ? C.text : C.textDim, buf);
    }
    ImGui::PopFont();
    const ImVec2 m0 = cv.p(28, 70), m1 = cv.p(126, bot);
    ImGui::SetCursorScreenPos(m0);
    ImGui::InvisibleButton("##meter", ImVec2(m1.x - m0.x, m1.y - m0.y));
    gsf::live::item("meter");
    a11ytree::node(a11y::Role::Image, i18n::tr("Level meter"));  // K-475 A8g
    const bool clicked = ImGui::IsItemClicked();
    for (int c = 0; c < 2; ++c) {
      const float x0 = c == 0 ? 32.0f : 82.0f;
      const ImVec2 q0 = cv.p(x0, top), q1 = cv.p(x0 + 40, bot);
      const float pdb = mode == 1 ? ui.rms[c].disp : ui.pk[c].disp;
      const float rdb = mode == 2 ? ui.rms[c].disp : -200.f;
      const float hdb = mode == 1 ? ui.rms[c].hold : ui.pk[c].hold;
      meterBar(dl, q0, q1, pdb, rdb, hdb, ui.pk[c].clip, lo, hi);
      dl->AddRect(q0, q1, C.wellBorder, cv.d(3.0f));
      dl->AddRectFilled(cv.p(x0, 72), cv.p(x0 + 40, 78), ui.pk[c].clip ? C.danger : C.fieldBg, cv.d(1.5f));
      if (!ui.pk[c].clip) dl->AddRect(cv.p(x0, 72), cv.p(x0 + 40, 78), C.fieldBorder, cv.d(1.5f));
    }
    if (clicked) resetAll();
    if (ImGui::IsItemHovered()) a.setHint(i18n::tr("Level meter: click to clear the clip lights and held peaks"));
  }

  // ---- Readout (x 196..568, y 44..262)
  {
    const float x = kSplit + 8, w = kW - 12 - x, ix = x + 12, iw = w - 24;
    k401fx::section(cv, x, 44, w, 218, "READOUT", col);
    const float maxPk = lv ? lv->maxPeak.load() : 0.f, maxTp = lv ? lv->maxTruePeak.load() : 0.f;
    struct Row {
      const char* label;
      std::string value;
      ImU32 colour;
      bool resets;
    };
    const Row rows[4] = {{"Peak hold  L / R", fmtDb(ui.pk[0].hold) + "   " + fmtDb(ui.pk[1].hold) + " dB", C.textHi, false},
                         {"RMS  L / R", fmtDb(ui.rms[0].disp) + "   " + fmtDb(ui.rms[1].disp) + " dB", C.textHi, false},
                         {"Max sample peak", fmtDb(toDb(maxPk), " dB"), maxPk > 1.f ? C.danger : C.textHi, true},
                         // K-535: with True peak off the meter holds the sample peak there: no dBTP figure then
                         {"Max true peak", tp ? fmtDb(toDb(maxTp), " dBTP") : std::string("off"),
                          !tp ? C.textDim : maxTp > 1.f ? C.danger : C.textHi, tp}};
    for (int i = 0; i < 4; ++i) {
      const float y = 68 + 48.0f * static_cast<float>(i);
      k401fx::tag(cv, ix, y, rows[i].label, C.textDim);
      if (rows[i].resets) k401fx::tag(cv, ix + iw, y, "click to reset", C.textFaint, 1);
      ImGui::PushID(i);
      const bool roHit = dusk::lg::field(cv, "##ro", ix, y + 14, iw, 24, rows[i].value.c_str(), false, rows[i].colour, rows[i].resets ? "Click to reset the held maximum" : nullptr, 11.0f); gsf::live::item(("readouts/readout[#readout:" + std::to_string(i + 1) + "]").c_str()); a11ytree::node(rows[i].resets ? a11y::Role::Button : a11y::Role::Label, i18n::tr(rows[i].label), rows[i].value); if (roHit && rows[i].resets)
        resetAll();
      ImGui::PopID();
    }
  }

  // ---- Meter (x 196..568, y 270..444)
  {
    const float x = kSplit + 8, w = kW - 12 - x, ix = x + 12, iw = w - 24;
    k401fx::section(cv, x, 270, w, kH - 12 - 270, "METER", col);
    static const char* const kModes[3] = {"Peak", "RMS", "Peak + RMS"};
    static const char* const kScales[3] = {"36 dB", "60 dB", "96 dB"};
    dusk::segSwitch(a, t, cv, LmMode, ix, 296, iw, 24, kModes, 3, 11.0f);
    dusk::segSwitch(a, t, cv, LmRange, ix, 328, iw, 24, kScales, 3, 11.0f);
    k401fx::knob(a, t, cv, LmHold, k401fx::cellX(ix, iw, 0, 3), 364, "Hold", col, 110, [](double v) {
      char b[16];
      std::snprintf(b, sizeof b, "%.2f s", v);
      return std::string(b);
    });
    k401fx::knob(a, t, cv, LmDecay, k401fx::cellX(ix, iw, 1, 3), 364, "Fall", col, 110, [](double v) {
      char b[16];
      std::snprintf(b, sizeof b, "%.0f dB/s", v);
      return std::string(b);
    });
    k401fx::cellToggle(a, t, cv, LmTruePeak, k401fx::cellX(ix, iw, 2, 3), 364, 104, "True peak", col);
  }
  hb2::traceCanvas(a, t, cv);
  dusk::end(cv);
  ImGui::PopID();
}

// ==================================================================== clock

// Clock (approved Option A): the title band; bar : beat : tick over min : sec : 1/100 (or the sample count), each
// in a recessed digit card with its captions over three equal columns; the play light, tempo and source line; the
// Display and Source switches. The height follows the display (one or two digit cards). Every colour comes from
// the theme. Grid: cards 12 px from the edges and 8 px apart.
void editorClock(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  UtilityFx* fx = liveFx(a, t);
  const TransportState* ts = fx ? fx->transport() : nullptr;
  const int disp = std::clamp(static_cast<int>(val(st, CkDisplay) + 0.5f), 0, 3);
  const bool sincePlay = val(st, CkSource) >= 0.5f;
  const auto& prog = a.engine.program();
  const double tick = ts ? ts->tick.load() : a.engine.position();
  const double tempo = ts ? ts->tempo.load() : (prog ? prog->tempo : 140.0);
  const int ppq = ts ? ts->ppq.load() : (prog ? prog->ppq : 96);
  const double sr = ts ? ts->sampleRate.load() : a.engine.sampleRate();
  const bool playing = ts ? ts->playing.load() : a.engine.playing();
  const int64_t barTicks = prog ? prog->barTicks : ppq * 4, beatTicks = prog ? prog->beatTicks : ppq;
  // K-535: the song position through the song's tempo and meter maps (Song mode); since play, the ticks the
  // transport has actually played (each block at its own tempo).
  const bool songMap = !sincePlay && prog && a.engine.mode() == PlayMode::Song;
  const ClockPos songPos = songMap ? clockSongPos(tick, prog->tempoMap, MeterMap(a.doc.song())) : ClockPos{};
  const double seconds = sincePlay  ? (ts ? static_cast<double>(ts->playedSamples.load()) / sr : 0.0)
                         : songMap  ? songPos.seconds
                                    : tick / std::max(1, ppq) * 60.0 / std::max(1.0, tempo);
  const int64_t samples = sincePlay ? (ts ? ts->playedSamples.load() : 0) : static_cast<int64_t>(seconds * sr);
  const double bt = sincePlay ? (ts ? ts->playedTicks.load() : 0.0) : tick;
  const int64_t it = static_cast<int64_t>(std::floor(bt + 1e-6));
  const int64_t bar = songMap ? songPos.bar : it / std::max<int64_t>(1, barTicks) + 1,
                beat = songMap ? songPos.beat : (it % std::max<int64_t>(1, barTicks)) / std::max<int64_t>(1, beatTicks) + 1,
                tk = songMap ? songPos.tick : it % std::max<int64_t>(1, beatTicks);

  constexpr float kW = 580, kCard = 124;
  const int panels = disp == CdBoth ? 2 : 1;
  const float infoY = 44 + panels * (kCard + 8);
  const float kH = infoY + 22 + 64 + 12;
  ImGui::PushID("gl.clock");
  const dusk::Canvas cv = dusk::begin(width, kW, kH, pui::headerDrawn(t) ? 40.0f : -1.0f);  // B2: the band carries only the name
  dusk::lg::traceCanvas(cv);
  const auto& C = cv.c;
  ImDrawList* dl = cv.dl;
  const ImU32 col = k401fx::familyColour("gl.clock");
  k401fx::titleBand(a, cv, "gl.clock", kW);
  // One digit card: three captioned columns (or one), separators on the column edges.
  auto digitCard = [&](float y, const char* const* caps, const std::string* vals, int n, const char* const* seps, float digitPt) {
    const auto [b0, b1] = dusk::well(cv, 12, y, kW - 24, kCard);
    ImGui::PushID(static_cast<int>(y));
    ImGui::SetCursorScreenPos(b0);
    ImGui::InvisibleButton("##digits", ImVec2(std::max(1.0f, b1.x - b0.x), std::max(1.0f, b1.y - b0.y)));
    gsf::live::item(("cards/card[~card:" + std::to_string(static_cast<int>(y)) + "]").c_str());
    if (a11ytree::collecting()) {  // K-475 A8g: a display, read as "BAR 1, BEAT 01, TICK 000"
      std::string said;
      for (int k = 0; k < n; ++k) said += (k ? ", " : "") + std::string(i18n::tr(caps[k])) + " " + vals[k];
      a11ytree::node(a11y::Role::Label, said);
    }
    if (ImGui::IsItemHovered()) a.setHint(i18n::tr("Clock: follows the transport"));
    ImGui::PopID();
    const float cy = (b0.y + b1.y) * 0.5f + cv.d(10.0f);
    for (int k = 0; k < n; ++k) {
      const float cx = k401fx::cellX(12, kW - 24, k, n);
      k401fx::tag(cv, cx, y + 12, caps[k], C.textDim, 0);
      ImGui::PushFont(app().fontMonoBold, cv.font(digitPt));
      const ImVec2 tsz = ImGui::CalcTextSize(vals[k].c_str());
      dl->AddText(ImVec2(std::round(cv.p(cx, 0).x - tsz.x * 0.5f), std::round(cy - tsz.y * 0.5f)), C.textHi, vals[k].c_str());
      ImGui::PopFont();
      if (seps && k + 1 < n) {
        const float sx = cv.p(12 + (kW - 24) * static_cast<float>(k + 1) / static_cast<float>(n), 0).x;
        if (seps[k][0] == ':') {
          dl->AddCircleFilled(ImVec2(sx, cy - cv.d(9.0f)), cv.d(3.2f), C.textDim, 12);
          dl->AddCircleFilled(ImVec2(sx, cy + cv.d(9.0f)), cv.d(3.2f), C.textDim, 12);
        } else {
          dl->AddCircleFilled(ImVec2(sx, cy + cv.d(14.0f)), cv.d(3.2f), C.textDim, 12);
        }
      }
    }
  };
  float y = 44;
  char b[3][24];
  if (disp == CdBoth || disp == CdBars) {
    std::snprintf(b[0], 24, "%lld", static_cast<long long>(bar));
    std::snprintf(b[1], 24, "%02lld", static_cast<long long>(beat));
    std::snprintf(b[2], 24, "%03lld", static_cast<long long>(tk));
    static const char* const L[] = {"BAR", "BEAT", "TICK"};
    static const char* const S[] = {":", ":"};
    const std::string v[3] = {b[0], b[1], b[2]};
    digitCard(y, L, v, 3, S, 44);
    y += kCard + 8;
  }
  if (disp == CdBoth || disp == CdTime) {
    const int64_t cs = static_cast<int64_t>(seconds * 100.0);
    std::snprintf(b[0], 24, "%lld", static_cast<long long>(cs / 6000));
    std::snprintf(b[1], 24, "%02lld", static_cast<long long>((cs / 100) % 60));
    std::snprintf(b[2], 24, "%02lld", static_cast<long long>(cs % 100));
    static const char* const L[] = {"MIN", "SEC", "1/100"};
    static const char* const S[] = {":", "."};
    const std::string v[3] = {b[0], b[1], b[2]};
    digitCard(y, L, v, 3, S, 44);
    y += kCard + 8;
  }
  if (disp == CdSamples) {
    std::snprintf(b[0], 24, "%lld", static_cast<long long>(samples));
    char cap[48];
    std::snprintf(cap, sizeof cap, "SAMPLES AT %.0f HZ", sr);
    const char* L[] = {cap};
    const std::string v[1] = {b[0]};
    digitCard(y, L, v, 1, nullptr, 40);
  }
  // the play light, tempo and source
  {
    const ImVec2 lc = cv.p(20, infoY + 9);
    dl->AddCircleFilled(lc, cv.d(4.0f), playing ? C.led : C.fieldBg, 12);
    dl->AddCircle(lc, cv.d(4.0f), C.fieldBorder, 12);
    char info[96];
    std::snprintf(info, sizeof info, "%.2f BPM  \xC2\xB7  %s  \xC2\xB7  %s", tempo, sincePlay ? "SINCE PLAY" : "SONG POSITION", playing ? "PLAYING" : "STOPPED");
    k401fx::tag(cv, 30, infoY + 2, info, C.textDim);
  }
  // Display and Source (one card, two groups on one row)
  {
    const float cy = infoY + 22;
    k401fx::section(cv, 12, cy, kW - 24, 64, "DISPLAY", col);
    k401fx::heading(cv, 378, cy + 9, 120, "SOURCE");
    static const char* const dn[4] = {"Bars + time", "Bars", C_("time format", "Time"), "Samples"};
    static const char* const sn[2] = {"Song position", "Since play"};
    dusk::segSwitch(a, t, cv, CkDisplay, 22, cy + 28, 346, 24, dn, 4, 11.0f);
    dusk::segSwitch(a, t, cv, CkSource, 378, cy + 28, kW - 22 - 378, 24, sn, 2, 11.0f);
  }
  hb2::traceCanvas(a, t, cv);
  dusk::end(cv);
  ImGui::PopID();
}

// ======================================================= scope: reference engine
// Display behaviour of the reference visual (ScEngine = 1): refresh-gated
// oscilloscope with span / split / taper / smooth zoom, reassigned spectrum on
// a linear↔log axis, typed meters with hold and fall, styled vectorscope with
// trails, auto view, fade on silence. Colours stay Gridline's.
namespace {

struct VecFrame {
  double t = 0;
  std::vector<float> l, r;
};
struct ScopeRefUi {
  std::vector<float> wl, wr;
  uint64_t waveAt = 0;
  CandySpectrum spec;
  std::vector<float> sl, sr, mono, cols;
  uint64_t specAt = 0;
  CandyMeter meter;
  std::vector<float> ml, mr;
  uint64_t meterAt = 0;
  std::deque<VecFrame> vec;
  uint64_t vecAt = 0;
  std::vector<float> probeL, probeR;
  double lastLoud = -1e9;
};
std::map<uint64_t, ScopeRefUi> scopeRefUis;

// True once `ms` of new audio has arrived since `at` (then moves `at`).
bool due(const StereoRing* ring, uint64_t& at, double ms, double sr) {
  if (!ring) return false;
  uint64_t w = ring->written();
  uint64_t step = static_cast<uint64_t>(std::max(10.0, ms * sr / 1000.0));
  if (w < at) at = 0;
  if (w - at < step) return false;
  at = w;
  return true;
}

std::string scopeTitle(const std::string& data) {
  if (data.compare(0, 8, "GLSCOPE1") != 0) return {};
  size_t p = data.find("\ntitle=");
  if (p == std::string::npos) return {};
  p += 7;
  size_t e = data.find('\n', p);
  return data.substr(p, e == std::string::npos ? std::string::npos : e - p);
}

float taperAt(double x) {
  const double edge = 0.1;
  double w = std::min({1.0, x / edge, (1.0 - x) / edge});
  w = std::max(0.0, w);
  double s = std::sin(1.5707963267948966 * w);
  return static_cast<float>(s * s);
}

// ---- c080 "Tabs and inspector": the displays (the reference engine's own analysis, larger type) ----

namespace lg = dusk::lg;
using dusk::Canvas;

struct ViewTints {
  ImU32 wave, spec, meter, input, family;
};
ViewTints viewTints() {
  ViewTints k;
  k.wave = theme::litRole(theme::role::kPaint);
  k.spec = theme::litRole(theme::role::kSlip);
  k.meter = theme::litRole(theme::role::kPlay);
  k.input = theme::litRole(theme::role::kDraw);
  k.family = packs::synths::duskx::familyColour("gl.scope");
  return k;
}
ImU32 viewTint(int v) {
  const ViewTints k = viewTints();
  return v == SvOsc || v == SvVector ? k.wave : v == SvSpectrum || v == SvSonogram ? k.spec : v == SvMeters ? k.meter : k.family;
}

// Each drawing of a view keeps its own analysis state (the Grid's four panes apart from the big view).
std::map<uint64_t, ScopeRefUi> viewUis;
std::map<uint64_t, Sonogram> viewSonos;

void wellBg(ImDrawList* dl, ImVec2 p0, ImVec2 p1) {
  const auto c = dusk::colors();
  dl->AddRectFilled(p0, p1, c.wellBg, 4);
  dl->AddRect(p0, p1, c.wellBorder, 4, 0, 1.0f);
}
float labelW(ImFont* f, float pt, const char* s) {
  ImGui::PushFont(f, pt);
  const float w = ImGui::CalcTextSize(s).x;
  ImGui::PopFont();
  return w;
}

void vWave(App& a, ImDrawList* dl, ImVec2 p0, ImVec2 p1, const StereoRing* ring, double sr, const PluginState& st, ScopeRefUi& ui, bool frozen, float sc) {
  const auto c = dusk::colors();
  wellBg(dl, p0, p1);
  const ImVec2 box0 = p0;
  p0.y += 22 * sc;  // K-660: the channel names and the span have the top strip to themselves
  const ImU32 col = viewTint(SvOsc), colR = theme::litRole(theme::role::kGraph);
  const size_t n = scopeWaveFrames(val(st, ScWindow, 0.02f), sr, 16.0);
  if (ui.wl.size() != n) ui.wl.assign(n, 0.f), ui.wr.assign(n, 0.f), ui.waveAt = 0;
  if (!frozen && due(ring, ui.waveAt, val(st, ScWaveRefresh, 10), sr)) ring->readLatest(ui.wl.data(), ui.wr.data(), n);
  const float g = static_cast<float>(dsp::dbToGain(val(st, ScGain)));
  const bool split = val(st, ScSplit) >= 0.5f, taper = val(st, ScTaper, 1) >= 0.5f, smooth = val(st, ScSmoothZoom, 1) >= 0.5f;
  const float w = p1.x - p0.x, h = p1.y - p0.y;
  const float gap = split ? h * std::clamp(val(st, ScSplitGap), 0.f, 100.f) / 100.f * 0.5f : 0.f;
  const float laneH = split ? (h - gap) * 0.5f : h;
  dl->PushClipRect(p0, p1, true);
  for (int q = 1; q < 8; ++q) dl->AddLine(ImVec2(p0.x + w * q / 8, p0.y), ImVec2(p0.x + w * q / 8, p1.y), c.gridSub);
  for (int ch = 0; ch < 2; ++ch) {
    const float top = split && ch == 1 ? p1.y - laneH : p0.y;
    const float cy = top + laneH * 0.5f, amp = laneH * 0.44f;
    if (ch == 0 || split) {
      dl->AddLine(ImVec2(p0.x, cy), ImVec2(p1.x, cy), c.gridLine);
      dl->AddLine(ImVec2(p0.x, cy - amp), ImVec2(p1.x, cy - amp), c.gridSub);
      dl->AddLine(ImVec2(p0.x, cy + amp), ImVec2(p1.x, cy + amp), c.gridSub);
    }
    const float* x = ch == 0 ? ui.wl.data() : ui.wr.data();
    const ImU32 cc = ch == 0 ? col : (split ? colR : theme::withAlpha(colR, 0.75f));
    auto sampleY = [&](double v, double pos) { return cy - std::clamp(static_cast<float>(v) * g * (taper ? taperAt(pos) : 1.f), -1.1f, 1.1f) * amp; };
    const int cols = std::max(1, static_cast<int>(w));
    if (static_cast<int>(n) >= cols) {
      for (int px = 0; px < cols; ++px) {
        const size_t a0 = static_cast<size_t>(static_cast<double>(px) / cols * n);
        const size_t a1 = std::max(a0 + 1, static_cast<size_t>(static_cast<double>(px + 1) / cols * n));
        float mn = 1e9f, mx = -1e9f;
        for (size_t i = a0; i < a1 && i < n; ++i) mn = std::min(mn, x[i]), mx = std::max(mx, x[i]);
        const double pos = (px + 0.5) / cols;
        const float ya = sampleY(mx, pos), yb = sampleY(mn, pos);
        dl->AddLine(ImVec2(p0.x + px + 0.5f, ya), ImVec2(p0.x + px + 0.5f, std::max(yb, ya + 1.0f)), theme::withAlpha(cc, 0.85f));
      }
    } else {
      static std::vector<ImVec2> pts;  // UI thread only; reused frame to frame
      pts.clear();
      auto xs = [&](double i) { return p0.x + static_cast<float>(i / static_cast<double>(n - 1)) * w; };
      for (size_t i = 0; i < n; ++i) {
        const double pos = static_cast<double>(i) / static_cast<double>(n - 1);
        pts.push_back(ImVec2(xs(static_cast<double>(i)), sampleY(x[i], pos)));
        if (i + 1 >= n) break;
        if (smooth) {
          const float y0 = x[i > 0 ? i - 1 : 0], y1 = x[i], y2 = x[i + 1], y3 = x[std::min(i + 2, n - 1)];
          const float mid = 0.5625f * (y1 + y2) - 0.0625f * (y0 + y3);
          pts.push_back(ImVec2(xs(i + 0.5), sampleY(mid, (i + 0.5) / static_cast<double>(n - 1))));
        } else {
          pts.push_back(ImVec2(xs(static_cast<double>(i + 1)), sampleY(x[i], pos)));
        }
      }
      dusk::glowPoly(dl, pts.data(), static_cast<int>(pts.size()), cc, 1.4f, c.dark);
    }
  }
  dl->PopClipRect();
  char buf[32];
  std::snprintf(buf, sizeof buf, "%.0f ms", scopeWaveShownSec(val(st, ScWindow, 0.02f), sr, 16.0) * 1000);  // K-535: the span shown
  textAt(dl, a.fontMono, 11 * sc, ImVec2(p1.x - labelW(a.fontMono, 11 * sc, buf) - 8 * sc, box0.y + 6 * sc), c.textFaint, buf);
  textAt(dl, a.fontMono, 11 * sc, ImVec2(p0.x + 8 * sc, box0.y + 6 * sc), col, "L");
  textAt(dl, a.fontMono, 11 * sc, ImVec2(p0.x + 20 * sc, box0.y + 6 * sc), colR, "R");
}

void vSpectrum(App& a, ImDrawList* dl, ImVec2 p0, ImVec2 p1, const StereoRing* ring, double sr, const PluginState& st, ScopeRefUi& ui, bool frozen,
               float sc) {
  const auto c = dusk::colors();
  wellBg(dl, p0, p1);
  const ImU32 col = viewTint(SvSpectrum);
  // the dB scale sits in its own gutter on the left, never on the curve
  ImGui::PushFont(a.fontMono, 11 * sc);
  const float gut = std::round(ImGui::CalcTextSize(val(st, ScRange, 96) > 120 ? "-120" : "-72").x + 12 * sc);  // (K-660: as wide as its longest number)
  const ImVec2 q0(p0.x + gut, p0.y);
  const float w = p1.x - q0.x, h = p1.y - p0.y;
  const double curve = val(st, ScFreqCurve), range = val(st, ScRange, 96), nyq = sr * 0.5;
  int idx = std::clamp(static_cast<int>(val(st, ScSpecBands, 5) + 0.5f), 0, 8);
  if (curve < 1e-3)
    while (idx > 0 && scopeBands(idx) > 1.5 * w) --idx;
  const int fft = scopeFftSize(idx);
  ui.spec.init(fft);
  const int ncol = std::max(16, static_cast<int>(w / 2));
  if (!frozen && ring && (due(ring, ui.specAt, val(st, ScSpecRefresh, 15), sr) || static_cast<int>(ui.cols.size()) != ncol)) {
    ui.sl.resize(static_cast<size_t>(fft)), ui.sr.resize(static_cast<size_t>(fft)), ui.mono.resize(static_cast<size_t>(fft));
    ring->readLatest(ui.sl.data(), ui.sr.data(), static_cast<size_t>(fft));
    for (size_t i = 0; i < ui.mono.size(); ++i) ui.mono[i] = 0.5f * (ui.sl[i] + ui.sr[i]);
    ui.spec.analyse(ui.mono.data(), sr, val(st, ScSharpen, 1) >= 0.5f);
    ui.spec.columns(ncol, curve, val(st, ScPink, 1) >= 0.5f, val(st, ScGain), sr, ui.cols);
  }
  auto xOf = [&](double hz) {
    double lo = 0, hi = 1;
    for (int i = 0; i < 32; ++i) {
      const double m = (lo + hi) * 0.5;
      (candyAxisHz(m, curve, nyq) < hz ? lo : hi) = m;
    }
    return q0.x + static_cast<float>((lo + hi) * 0.5) * w;
  };
  const float gh = h - 18 * sc;
  auto yOf = [&](double db) { return p0.y + static_cast<float>(-db / range) * gh; };
  float lastLabel = -1e9f;
  for (double f : {50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0}) {
    if (f >= nyq) continue;
    const float x = xOf(f);
    const bool major = f == 100.0 || f == 1000.0 || f == 10000.0;
    dl->AddLine(ImVec2(x, p0.y), ImVec2(x, p0.y + gh), major ? c.gridLine : c.gridSub);
    if (x - lastLabel < 34 * sc) continue;
    char buf[12];
    std::snprintf(buf, sizeof buf, f >= 1000 ? "%gk" : "%g", f >= 1000 ? f / 1000 : f);
    const float tw = ImGui::CalcTextSize(buf).x;
    if (x - tw * 0.5f < q0.x + 4 * sc || x + tw * 0.5f > p1.x - 4 * sc) continue;  // never cut at the edges
    lastLabel = x;
    dl->AddText(ImVec2(std::round(x - tw * 0.5f), p1.y - 15 * sc), c.textFaint, buf);
    if (dusk::lg::tracing()) std::fprintf(stderr, "plottick hz %.4f %.1f %.1f\n", f, x, p0.y + gh * 0.5f);  // (dev: k660_graph_pointer_app)
  }
  dl->AddLine(ImVec2(q0.x, p0.y), ImVec2(q0.x, p0.y + gh), c.gridSub);
  for (double d = -24; d > -range; d -= 24) {
    const float y = yOf(d);
    dl->AddLine(ImVec2(q0.x, y), ImVec2(p1.x, y), c.gridSub);
    char buf[12];
    std::snprintf(buf, sizeof buf, "%.0f", d);
    const ImVec2 ts = ImGui::CalcTextSize(buf);
    if (dusk::lg::tracing()) std::fprintf(stderr, "plottick db %.4f %.1f %.1f\n", d, q0.x + w * 0.5f, y);  // (dev: k660_graph_pointer_app)
    if (y + ts.y * 0.5f < p0.y + gh) dl->AddText(ImVec2(q0.x - 6 * sc - ts.x, std::round(y - ts.y * 0.5f)), c.textFaint, buf);
  }
  ImGui::PopFont();
  if (static_cast<int>(ui.cols.size()) == ncol) {
    static std::vector<ImVec2> line;  // UI thread only; reused frame to frame
    line.clear();
    for (int kx = 0; kx < ncol; ++kx) {
      const float v = ui.cols[static_cast<size_t>(kx)];
      if (v <= -199.f) continue;
      line.push_back(ImVec2(q0.x + w * (kx + 0.5f) / ncol, gl::clampSafe(yOf(v), p0.y, p0.y + gh)));
    }
    dl->PushClipRect(q0, p1, true);
    dusk::fillUnder(dl, line.data(), static_cast<int>(line.size()), p0.y + gh, col, c.dark ? 0.42f : 0.32f, 0.04f, p0.y);
    dusk::glowPoly(dl, line.data(), static_cast<int>(line.size()), col, 1.4f, c.dark);
    dl->PopClipRect();
  }
  if (ImGui::IsMouseHoveringRect(q0, p1)) {
    const ImGuiIO& io = ImGui::GetIO();
    const double hz = candyAxisHz((io.MousePos.x - q0.x) / w, curve, nyq);
    char buf[96];
    std::snprintf(buf, sizeof buf, "%.0f Hz · %.1f dB · FFT %d (%d bands)", hz, -(io.MousePos.y - p0.y) / gh * range, fft, fft / 2);
    a.setHint(buf);
  }
}

void vMeter(App& a, ImDrawList* dl, ImVec2 p0, ImVec2 p1, const StereoRing* ring, double sr, const PluginState& st, ScopeRefUi& ui, bool frozen, float sc) {
  const auto c = dusk::colors();
  wellBg(dl, p0, p1);
  CandyMeter::Config cf;
  cf.type = std::clamp(static_cast<int>(val(st, ScMeterType) + 0.5f), 0, SmtCount - 1);
  cf.sr = sr;
  cf.curve = val(st, ScMeterCurve, 0.5f);
  cf.holdMs = val(st, ScHold, 2.5f) * 1000.0;
  cf.holdInfinite = val(st, ScHoldInf) >= 0.5f;
  cf.fallMs = val(st, ScFallTime, 750);
  ui.meter.configure(cf);
  if (!frozen && ring) {
    const uint64_t wpos = ring->written();
    if (ui.meterAt == 0 || wpos < ui.meterAt || wpos - ui.meterAt > StereoRing::kSize / 2) ui.meterAt = wpos - std::min<uint64_t>(wpos, 960);
    const float g = static_cast<float>(dsp::dbToGain(val(st, ScGain)));
    while (ui.meterAt < wpos) {
      const size_t n = static_cast<size_t>(std::min<uint64_t>(wpos - ui.meterAt, 4096));
      ui.ml.resize(n), ui.mr.resize(n);
      if (!ring->readAt(ui.meterAt + n, ui.ml.data(), ui.mr.data(), n)) break;
      for (size_t i = 0; i < n; ++i) ui.ml[i] *= g, ui.mr[i] *= g;
      ui.meter.feed(ui.ml.data(), ui.mr.data(), n);
      ui.meterAt += n;
    }
  }
  const float w = p1.x - p0.x;
  static const char* names[SmtCount] = {i18n::N_("Peak"), "PPM", "RMS", "VU", "Leq (A)", i18n::N_("Loudness")};
  const bool readouts = w > 230 * sc;
  const float bt = p0.y + 14 * sc, bb = p1.y - 14 * sc;
  const float scaleW = 30 * sc;
  const float barsW = std::min(120 * sc, w * 0.36f);
  const float bx = p0.x + 10 * sc + scaleW;
  const float bw = (barsW - 8 * sc) * 0.5f;
  auto yAmp = [&](double amp) { return bb - static_cast<float>(candyMeterPos(amp, cf.curve)) * (bb - bt); };
  ImGui::PushFont(a.fontMono, 11 * sc);
  float lastY = -1e9f;
  for (double db : {6.0, 0.0, -6.0, -12.0, -24.0, -48.0}) {
    const float y = yAmp(std::pow(10.0, db / 20.0));
    if (y - lastY < 11 * sc) continue;  // (K-660: at the scale's lowest curve the quiet levels close up)
    lastY = y;
    char buf[12];
    std::snprintf(buf, sizeof buf, db > 0 ? "+%.0f" : "%.0f", db);
    const float tw = ImGui::CalcTextSize(buf).x;
    dl->AddText(ImVec2(bx - 6 * sc - tw, y - 7 * sc), db == 0 ? c.text : c.textFaint, buf);
    dl->AddLine(ImVec2(bx, y), ImVec2(bx + barsW, y), c.gridSub);
  }
  ImGui::PopFont();
  const float y6 = yAmp(0.5011872), y0 = yAmp(1.0);
  for (int ch = 0; ch < 2; ++ch) {
    const float x0 = bx + ch * (bw + 8 * sc), x1 = x0 + bw;
    dl->AddRectFilled(ImVec2(x0, bt), ImVec2(x1, bb), c.meterWell, 3);
    const float y = bb - static_cast<float>(ui.meter.pos(ch)) * (bb - bt);
    if (y < bb) {
      dl->AddRectFilled(ImVec2(x0, std::max(y, y6)), ImVec2(x1, bb), c.meterLow, 3);
      if (y < y6) dl->AddRectFilled(ImVec2(x0, std::max(y, y0)), ImVec2(x1, y6), c.meterMid);
      if (y < y0) dl->AddRectFilled(ImVec2(x0, y), ImVec2(x1, y0), c.danger);
    }
    const float hy = bb - static_cast<float>(ui.meter.hold(ch)) * (bb - bt);
    if (hy < bb - 1) dl->AddLine(ImVec2(x0, hy), ImVec2(x1, hy), hy < y0 ? c.danger : c.textHi, 2.0f);
    const char* nm = ch ? "R" : "L";
    textAt(dl, a.fontMono, 11 * sc, ImVec2(x0 + (bw - labelW(a.fontMono, 11 * sc, nm)) * 0.5f, bb + 1 * sc), c.textFaint, nm);
  }
  if (readouts) {
    const float rx = bx + barsW + 24 * sc, ry = p0.y + 14 * sc;
    textAt(dl, a.fontMonoBold, 10.5f * sc, ImVec2(rx, ry), c.textFaint, i18n::upper(cf.type == SmtPeak || cf.type == SmtLoudness ? i18n::tr(names[cf.type]) : names[cf.type]).c_str());
    for (int ch = 0; ch < 2; ++ch) {
      const double lv = ui.meter.level(ch);
      const std::string v = lv > 1e-7 ? fmtDb(static_cast<float>(20 * std::log10(lv)), cf.type == SmtLoudness ? " LUFS" : " dB") : std::string("-inf");
      const std::string s = std::string(ch ? "R  " : "L  ") + v;
      textAt(dl, a.fontMonoBold, 20.0f * sc, ImVec2(rx, ry + (18 + ch * 30) * sc), c.textHi, s.c_str());
    }
  }
}

void vVector(App& a, ImDrawList* dl, ImVec2 p0, ImVec2 p1, const StereoRing* ring, double sr, const PluginState& st, ScopeRefUi& ui, bool frozen, float sc) {
  const auto c = dusk::colors();
  wellBg(dl, p0, p1);
  const ImU32 col = viewTint(SvVector);
  const double now = ImGui::GetTime();
  const size_t nb = static_cast<size_t>(std::max(10.0, val(st, ScVecRefresh, 10) * sr / 1000.0));
  if (!frozen && due(ring, ui.vecAt, val(st, ScVecRefresh, 10), sr)) {
    VecFrame f;
    f.t = now;
    f.l.assign(nb, 0.f), f.r.assign(nb, 0.f);
    ring->readLatest(f.l.data(), f.r.data(), nb);
    ui.vec.push_back(std::move(f));
  }
  const double trail = 8.1567;
  while (!ui.vec.empty() && (ui.vec.size() > 64 || (!frozen && now - ui.vec.front().t > 0.6))) ui.vec.pop_front();
  const float side = std::min(p1.x - p0.x, p1.y - p0.y) - 16 * sc;
  const ImVec2 cc((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);
  const float rad = side * 0.5f, d = rad * 0.7071f;
  dl->AddCircle(cc, rad, c.gridSub, 64, 1.0f);
  dl->AddLine(ImVec2(cc.x - d, cc.y - d), ImVec2(cc.x + d, cc.y + d), c.gridSub);
  dl->AddLine(ImVec2(cc.x + d, cc.y - d), ImVec2(cc.x - d, cc.y + d), c.gridSub);
  dl->AddLine(ImVec2(cc.x, cc.y - rad), ImVec2(cc.x, cc.y + rad), c.gridLine);
  dl->AddLine(ImVec2(cc.x - rad, cc.y), ImVec2(cc.x + rad, cc.y), c.gridSub);
  const float g = static_cast<float>(dsp::dbToGain(val(st, ScGain)));
  const int style = std::clamp(static_cast<int>(val(st, ScVecStyle, 2) + 0.5f), 0, 3);
  const float width = std::clamp(val(st, ScVecWidth, 3.5f), 1.f, 6.f);
  const float base = val(st, ScVecAdd, 1) >= 0.5f ? 0.4f : 0.9f;
  dl->PushClipRect(p0, p1, true);
  static std::vector<ImVec2> pts;  // UI thread only; reused frame to frame
  for (const VecFrame& f : ui.vec) {
    const float al = static_cast<float>(std::exp(-(frozen ? 0.0 : now - f.t) * trail)) * base;
    if (al < 0.01f) continue;
    pts.resize(f.l.size());
    for (size_t i = 0; i < f.l.size(); ++i) pts[i] = ImVec2(cc.x + (f.r[i] - f.l[i]) * 0.5f * g * rad, cc.y - (f.l[i] + f.r[i]) * 0.5f * g * rad);
    const int np = static_cast<int>(pts.size());
    switch (style) {
      case SvsThin: dl->AddPolyline(pts.data(), np, theme::withAlpha(col, al), 0, 1.0f); break;
      case SvsRibbon: dl->AddPolyline(pts.data(), np, theme::withAlpha(col, al * 0.6f), 0, width); break;
      case SvsTube:
        dl->AddPolyline(pts.data(), np, theme::withAlpha(col, al * 0.35f), 0, width);
        dl->AddPolyline(pts.data(), np, theme::withAlpha(c.dark ? c.textHi : col, al), 0, std::max(1.0f, width - 1.5f));
        break;
      default:
        dl->AddPolyline(pts.data(), np, theme::withAlpha(col, al * 0.15f), 0, width * 2.5f);
        dl->AddPolyline(pts.data(), np, theme::withAlpha(col, al), 0, 1.0f);
        break;
    }
  }
  dl->PopClipRect();
  ImGui::PushFont(a.fontMono, 11 * sc);
  dusk::plotLabel(dl, ImVec2(cc.x - d - 14 * sc, cc.y - d - 14 * sc), c.textFaint, "L");
  dusk::plotLabel(dl, ImVec2(cc.x + d + 6 * sc, cc.y - d - 14 * sc), c.textFaint, "R");
  dusk::plotLabel(dl, ImVec2(cc.x + 8 * sc, cc.y - d - 14 * sc), c.textFaint, "M");  // on the L / R line, clear of a mono signal's trace
  ImGui::PopFont();
  // the correlation of the newest frame
  if (!ui.vec.empty()) {
    const VecFrame& f = ui.vec.back();
    double lr = 0, ll = 0, rr = 0;
    for (size_t i = 0; i < f.l.size(); ++i) lr += f.l[i] * f.r[i], ll += f.l[i] * f.l[i], rr += f.r[i] * f.r[i];
    if (ll > 1e-12 && rr > 1e-12) {
      char buf[40];
      std::snprintf(buf, sizeof buf, "corr %+.2f", lr / std::sqrt(ll * rr));
      ImGui::PushFont(a.fontMono, 11 * sc);
      dusk::plotLabel(dl, ImVec2(p0.x + 8 * sc, p1.y - 18 * sc), c.textDim, buf);
      ImGui::PopFont();
    }
  }
}

void vSono(App& a, ImDrawList* dl, ImVec2 p0, ImVec2 p1, const StereoRing* ring, double sr, const PluginState& st, Sonogram& so, bool frozen, float sc) {
  const auto c = dusk::colors();
  wellBg(dl, p0, p1);
  const ImVec2 q0(p0.x + 34 * sc, p0.y + 1), q1(p1.x - 1, p1.y - 1);  // (K-660: the frequencies stand in the gutter, not on the picture)
  const int fftSize = 1024 << std::clamp(static_cast<int>(val(st, ScRes, 2) + 0.5f), 0, 3);
  if (!frozen)
    so.update(ring, sr, std::min(fftSize, 4096), 512, val(st, ScRange, 96), val(st, ScGain), val(st, ScTilt, 3), 1.0,
              std::max(32, static_cast<int>((q1.x - q0.x) / 3)), std::max(24, static_cast<int>((q1.y - q0.y) / 3)));
  so.draw(dl, q0, q1);
  ImGui::PushFont(a.fontMono, 11 * sc);
  for (double f : {100.0, 1000.0, 10000.0}) {
    const double u = hzToAxis(f, 1.0, std::min(sr * 0.5, 20000.0));
    const float y = q1.y - static_cast<float>(u) * (q1.y - q0.y);
    char buf[12];
    std::snprintf(buf, sizeof buf, f >= 1000 ? "%gk" : "%g", f >= 1000 ? f / 1000 : f);
    dl->AddLine(ImVec2(q0.x - 4 * sc, y), ImVec2(q0.x, y), c.textFaint);
    dl->AddText(ImVec2(q0.x - 7 * sc - ImGui::CalcTextSize(buf).x, y - 7 * sc), c.textDim, buf);
  }
  ImGui::PopFont();
}

// One view in a rect; `slot` keeps its analysis state apart from other drawings of the same view.
void drawView(App& a, ImDrawList* dl, int view, ImVec2 p, ImVec2 e, const StereoRing* ring, double sr, const PluginState& st, uint64_t key, int slot,
              bool frozen, float sc) {
  ScopeRefUi& ui = viewUis[key * 64 + static_cast<uint64_t>(slot)];
  switch (view) {
    case SvOsc: vWave(a, dl, p, e, ring, sr, st, ui, frozen, sc); break;
    case SvSpectrum: vSpectrum(a, dl, p, e, ring, sr, st, ui, frozen, sc); break;
    case SvMeters: vMeter(a, dl, p, e, ring, sr, st, ui, frozen, sc); break;
    case SvVector: vVector(a, dl, p, e, ring, sr, st, ui, frozen, sc); break;
    case SvSonogram: vSono(a, dl, p, e, ring, sr, st, viewSonos[key * 64 + static_cast<uint64_t>(slot)], frozen, sc); break;
    default: {
      const float gp = 6 * sc;
      const float hw = (e.x - p.x - gp) * 0.5f, hh = (e.y - p.y - gp) * 0.5f;
      drawView(a, dl, SvOsc, p, ImVec2(p.x + hw, p.y + hh), ring, sr, st, key, slot + 1, frozen, sc);
      drawView(a, dl, SvSpectrum, ImVec2(p.x + hw + gp, p.y), ImVec2(e.x, p.y + hh), ring, sr, st, key, slot + 2, frozen, sc);
      drawView(a, dl, SvVector, ImVec2(p.x, p.y + hh + gp), ImVec2(p.x + hw, e.y), ring, sr, st, key, slot + 3, frozen, sc);
      drawView(a, dl, SvMeters, ImVec2(p.x + hw + gp, p.y + hh + gp), e, ring, sr, st, key, slot + 4, frozen, sc);
      break;
    }
  }
}

// The display with its overlays (title, frozen, waiting, the fade on silence).
void display(App& a, const PluginTarget& t, const Canvas& cv, float x, float y, float w, float h, const PluginState& st, const StereoRing* ring, int view,
             double sr) {
  const ImVec2 p = cv.p(x, y), e = cv.p(x + w, y + h);
  lg::geo("display", "display", x, y, w, h);
  ImGui::SetCursorScreenPos(p);
  ImGui::InvisibleButton("##grdisplay", ImVec2(e.x - p.x, e.y - p.y));
  audit::frame(p, e, "display");
  if (val(st, ScAutoView) >= 0.5f && h > 1) {  // tall → meter, square → vectorscope, wide → the chosen view
    const float aspect = w / h;
    if (aspect < 0.75f) view = SvMeters;
    else if (aspect < 1.3f) view = SvVector;
  }
  const bool frozen = val(st, ScFreeze) >= 0.5f;
  drawView(a, cv.dl, view, p, e, ring, sr, st, t.key(), 0, frozen, cv.s);
  ScopeRefUi& ui = scopeRefUis[t.key()];
  const double now = ImGui::GetTime();
  if (ring && !frozen) {
    const size_t n = 1024;
    ui.probeL.resize(n), ui.probeR.resize(n);
    ring->readLatest(ui.probeL.data(), ui.probeR.data(), n);
    float pkv = 0;
    for (size_t i = 0; i < n; ++i) pkv = std::max({pkv, std::fabs(ui.probeL[i]), std::fabs(ui.probeR[i])});
    if (pkv > 1e-4f || ui.lastLoud < -1e8) ui.lastLoud = now;
  }
  if (val(st, ScFade) >= 0.5f) {
    const double quiet = now - ui.lastLoud - val(st, ScFadeDelay, 5000) / 1000.0;
    // K-539: the silence fade dims the display to 80 %, never a solid cover: its scale stays readable
    // (at full strength it painted over the axis labels)
    if (quiet > 0) cv.dl->AddRectFilled(p, e, theme::withAlpha(theme::pal().surface950, static_cast<float>(std::min(0.8, 0.8 * quiet / 0.5))), 4);
  }
  const std::string title = scopeTitle(st.data);
  ImGui::PushFont(a.fontMonoBold, cv.font(11.5f));  // (K-660: both words on the display's ground; the title right of the L and R)
  if (!title.empty()) dusk::plotLabel(cv.dl, ImVec2(p.x + cv.d(40), p.y + cv.d(8)), cv.c.textDim, title.c_str());
  if (frozen) {
    const char* s = i18n::tr("FROZEN");
    dusk::plotLabel(cv.dl, ImVec2(e.x - ui::TextSizeExact(s).x - cv.d(10), e.y - cv.d(20)), cv.c.hot, s);
  }
  ImGui::PopFont();
  if (!ring) textCentred(cv.dl, a.fontRegular, cv.font(14), ImVec2((p.x + e.x) * 0.5f, (p.y + e.y) * 0.5f), cv.c.textDim, i18n::tr("Waiting for audio…"));
}

// ---- the settings of a view ----
struct SettingItem {
  enum Kind { Knob, Combo, Toggle } kind;
  int param;
  const char* label;
};
std::vector<SettingItem> settingsOf(int view) {
  using K = SettingItem::Kind;
  switch (view) {
    case SvOsc: return {{K::Knob, ScWaveRefresh, i18n::N_("Refresh")}, {K::Knob, ScWindow, i18n::N_("Span")}, {K::Knob, ScSplitGap, i18n::N_("Split gap")},
                        {K::Toggle, ScSplit, i18n::N_("Split L / R")}, {K::Toggle, ScTaper, i18n::N_("Taper edges")}, {K::Toggle, ScSmoothZoom, i18n::N_("Smooth zoom")}};
    case SvSpectrum: return {{K::Knob, ScSpecRefresh, i18n::N_("Refresh")}, {K::Knob, ScFreqCurve, i18n::N_("Log axis")}, {K::Knob, ScRange, i18n::N_("Range")},
                             {K::Combo, ScSpecBands, i18n::N_("Bands")}, {K::Toggle, ScPink, C_("short label", "Pink weighting")}, {K::Toggle, ScSharpen, C_("short label", "Sharpen peaks")}};
    case SvMeters: return {{K::Knob, ScMeterCurve, i18n::N_("Curve")}, {K::Knob, ScHold, i18n::N_("Hold")}, {K::Knob, ScFallTime, i18n::N_("Fall")},
                           {K::Combo, ScMeterType, i18n::N_("Type")}, {K::Toggle, ScHoldInf, i18n::N_("Infinite hold")}};
    case SvVector: return {{K::Knob, ScVecRefresh, i18n::N_("Refresh")}, {K::Knob, ScVecWidth, i18n::N_("Width")}, {K::Combo, ScVecStyle, i18n::N_("Style")},
                           {K::Toggle, ScVecAdd, i18n::N_("Additive")}};
    case SvSonogram: return {{K::Knob, ScTilt, i18n::N_("Slope")}, {K::Knob, ScRange, i18n::N_("Range")}, {K::Combo, ScRes, i18n::N_("FFT size")}};
    default: return {{K::Knob, ScTilt, i18n::N_("Slope")}, {K::Knob, ScRange, i18n::N_("Range")}, {K::Knob, ScWindow, i18n::N_("Span")}, {K::Combo, ScRes, i18n::N_("FFT size")}};
  }
}
const char* settingsTitle(int v) {  // K-545k: one phrase, not two words put together
  static const char* n[SvCount] = {i18n::N_("Wave settings"),   i18n::N_("Spectrum settings"), i18n::N_("Sonogram settings"),
                                   i18n::N_("Vector settings"), i18n::N_("Meter settings"),    i18n::N_("Grid settings")};
  return n[std::clamp(v, 0, SvCount - 1)];
}

// Inspector metrics (design px): the card title row, the knob cell, the gaps between rows.
constexpr float kInsTitle = 32, kKnobD = 44, kKnobCell = kKnobD + 34, kKnobGap = 8, kRowGap = 6;

// Rows of switches a view needs: a drop-down takes a full row, switches go two to a row.
int switchRows(int view) {
  int rows = 0, half = 0;
  for (const SettingItem& it : settingsOf(view)) {
    if (it.kind == SettingItem::Combo) ++rows;
    else if (it.kind == SettingItem::Toggle) ++half;
  }
  return rows + (half + 1) / 2;
}
float settingsHeight(int view) {
  const int rows = switchRows(view);
  return kInsTitle + kKnobCell + (rows > 0 ? kKnobGap + rows * lg::kCtl + (rows - 1) * kRowGap : 0.0f) + lg::kPad;
}

// The knob row (three equal cells), then the switches: drop-downs at full width, switches two to a row
// on the same two columns as the Input card's Fade | Reset row.
void settingsBody(App& a, const PluginTarget& t, const Canvas& cv, int view, float x, float y, float w) {
  const ImU32 tint = viewTint(view);
  const auto items = settingsOf(view);
  const float cell = w / 3, half = (w - 8) / 2;
  int ik = 0;
  for (const SettingItem& it : items)
    if (it.kind == SettingItem::Knob) lg::knob(a, t, cv, it.param, x + cell * (ik + 0.5f), y, kKnobD, it.label, cell, tint), ++ik;
  float ry = y + kKnobCell + kKnobGap;
  for (const SettingItem& it : items)
    if (it.kind == SettingItem::Combo) lg::combo(a, t, cv, it.param, x, ry, w, lg::kCtl, it.label), ry += lg::kCtl + kRowGap;
  int col = 0;
  dusk::OnOffBlock left(x, half), right(x + half + 8, half);  // K-545: one pair width in both columns
  for (const SettingItem& it : items)
    if (it.kind == SettingItem::Toggle) left.add(it.label), right.add(it.label);
  left.even(), right.even();
  for (const SettingItem& it : items) {
    if (it.kind != SettingItem::Toggle) continue;
    lg::toggle(a, t, cv, it.param, x + col * (half + 8), ry, half, lg::kCtl, it.label, tint);
    if (++col == 2) col = 0, ry += lg::kCtl + kRowGap;
  }
}

// Reset: clears the meter hold and the loudness memory (the live instance's and every drawing's).
void resetMeters(App& a, const PluginTarget& t) {
  UtilityFx* fx = liveFx(a, t);
  if (LevelState* lv = fx ? fx->levels() : nullptr) lv->resetRequest.store(true);
  for (auto& [k, u] : viewUis)
    if (k / 64 == t.key()) u.meter.reset();
  scopeRefUis[t.key()].meter.reset();
  scopeUis[t.key()].history.clear();
}
std::string fadeFmt(const PluginState& st, double v) {
  char buf[24];
  if (val(st, ScFade) >= 0.5f) std::snprintf(buf, sizeof buf, "%.0f ms", v);
  else std::snprintf(buf, sizeof buf, "%s", i18n::tr("no fade"));
  return buf;
}

constexpr float kEdW = 960;
std::map<uint64_t, float> scopeHeights;

// Title row (Auto view, Freeze), the display card (view tabs above the display), the inspector column
// (Input, "<View> settings", each sized to its content). Returns the editor's height.
float scopeLayout(App& a, const PluginTarget& t, const Canvas& cv, const PluginState& st, const StereoRing* ring, double sr) {
  const ViewTints k = viewTints();
  const float M = lg::kM, G = lg::kGap, P = lg::kPad, C = lg::kCtl;
  // B2: under the plugin header Auto view and Freeze are on its row (scopeHeader) and the band is left out.
  if (!pui::headerDrawn(t)) {
    packs::synths::duskx::titleBand(a, cv, "gl.scope", 6, 0, cv.w - 12, 260);
    const float bw = 118, y = 8;  // centred on the tagline
    lg::toggle(a, t, cv, ScFreeze, cv.w - M - bw, y, bw, C, "Freeze", k.input);
    lg::toggle(a, t, cv, ScAutoView, cv.w - M - 2 * bw - 8, y, bw, C, "Auto view", k.family);
    if (ImGui::IsItemHovered()) a.setHint(i18n::tr("Auto view: tall displays show the meter, square ones the vectorscope"));
  }
  const float y1 = 44;
  const float insW = 272, x2 = cv.w - M - insW;
  const int sel = std::clamp(static_cast<int>(val(st, ScMode) + 0.5f), 0, SvCount - 1);
  const float inH = kInsTitle + kKnobCell + kKnobGap + C + kRowGap + C + P;
  const float setH = settingsHeight(sel);
  const float bodyH = inH + G + setH;
  // DISPLAY: the view tabs, then the display well (one 10 px inset all round)
  {
    const float x = M, w = x2 - G - M, in = 10;
    lg::card(cv, "display", x, y1, w, bodyH);
    static const char* tabs[SvCount] = {"Wave", "Spectrum", "Sonogram", "Vector", "Meter", "Grid"};
    int idx = sel;
    if (packs::synths::duskx::pageTabs(a, cv, "##grtabs", tabs, SvCount, idx, x + in, y1 + in, w - 2 * in, viewTint(sel)))
      a.doc.setParam(t.pid(ScMode), idx, false);
    lg::geo("btn", "tabs", x + in, y1 + in, w - 2 * in, C);
    const float dy = y1 + in + C + 8;
    display(a, t, cv, x + in, dy, w - 2 * in, y1 + bodyH - in - dy, st, ring, sel, sr);
  }
  // INPUT
  {
    lg::card(cv, "input", x2, y1, insW, inH, "Input", k.input);
    const float cell = (insW - 2 * P) / 2, ky = y1 + kInsTitle;
    lg::knob(a, t, cv, ScGain, x2 + P + cell * 0.5f, ky, kKnobD, "Gain", cell, k.input);
    lg::knob(a, t, cv, ScFadeDelay, x2 + P + cell * 1.5f, ky, kKnobD, "Fade after", cell, k.input, [&](double v) { return fadeFmt(st, v); });
    // K-544 (batch 4): Reset starts where the track below splits (its Reference half), so the column's edges line up;
    // Fade keeps 8 px before it
    const float ry = ky + kKnobCell + kKnobGap, half = (insW - 2 * P) / 2;
    lg::toggle(a, t, cv, ScFade, x2 + P, ry, half - 8, C, "Fade", k.input);
    if (lg::button(cv, "Reset", x2 + P + half, ry, half, C, "Reset", false, "Clear the meter hold and the loudness memory")) resetMeters(a, t);
    static const char* eng[2] = {"Legacy", "Reference"};
    lg::seg(a, t, cv, ScEngine, x2 + P, ry + C + kRowGap, insW - 2 * P, C, eng, 2, false, k.input, false, "engine");
  }
  // "<View> settings"
  {
    const float y = y1 + inH + G;
    lg::card(cv, "settings", x2, y, insW, setH, settingsTitle(sel), viewTint(sel));
    settingsBody(a, t, cv, sel, x2 + P, y + kInsTitle, insW - 2 * P);
  }
  return y1 + bodyH + M;
}

}  // namespace

// c080 "Tabs and inspector" (the reference display engine): the display is the editor, with the view
// tabs above it; the inspector column holds the input and the chosen view's settings.
void editorScopeRef(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  UtilityFx* fx = liveFx(a, t);
  const StereoRing* ring = fx ? fx->ring() : nullptr;
  if (fx) (void)fx->levels();  // the instance publishes its levels while someone reads them
  float& h = scopeHeights[t.key()];
  if (h <= 0) h = 400;
  const bool hdr = pui::headerDrawn(t);
  Canvas cv = dusk::begin(width, kEdW, h, hdr ? 40.0f : 0.0f);
  lg::traceCanvas(cv);
  const float used = scopeLayout(a, t, cv, st, ring, a.engine.sampleRate());
  if (std::fabs(used - h) > 0.5f) h = used;  // the next frame sizes the canvas to the layout
  hb2::trace(t, "gl.scope", cv.p(0, hdr ? 40.0f : 0.0f).y, cv.p(0, h).y);
  dusk::end(cv);
}

namespace {
// B2: Auto view and Freeze (the reference display engine's band) on the plugin header row. The legacy display
// keeps its own hold switch.
pui::HeaderParts scopeHeader(App& a, const PluginTarget& t) {
  pui::HeaderParts p;
  const PluginState* sp = t.state(a.doc.song());
  if (!sp || val(*sp, ScEngine) < 0.5f) return p;
  p.switchesW = hb2::total({hb2::togW(i18n::N_("Auto view")), hb2::togW(i18n::N_("Freeze"))});
  p.switches = [](App& a2, const PluginTarget& t2) {
    hb2::Row r;
    hb2::tog(a2, t2, r, ScAutoView, i18n::N_("Auto view"), i18n::N_("Auto view: tall displays show the meter, square ones the vectorscope"));
    hb2::tog(a2, t2, r, ScFreeze, i18n::N_("Freeze"), i18n::N_("Freeze: hold the display"));
  };
  return p;
}
const pui::HeaderPartsReg kScopeHeader("gl.scope", scopeHeader);
}  // namespace

}  // namespace gl::packs::utility
