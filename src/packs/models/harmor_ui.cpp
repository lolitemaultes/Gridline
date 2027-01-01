// Gridline — Halftone (gl.harmor) editor, 1020 x 656 design px (approved layout, option A):
//   top bar   the plugin's pages (Curves, Image, Effects, Advanced: they switch the lower right
//             panel), the part being edited (A / B) and each part's on switch, polyphony, output
//   row 1     the edited part's partials before and after the filters with the two filter
//             responses and the phaser comb (computed with the engine's own level maths for a
//             middle C at rest), the two timbre tables and the blend; the image layer; X / Y / Z
//   row 2     timbre, sub and levels; blur, tremolo, prism and harmonizer; pitch and unison;
//             filters, pluck and phaser (all for the edited part)
//   row 3     global (legato, glide, strum, mono, output faders) and the page panel: the
//             articulator / shaping curve editor, the image layer, the effects, advanced
// Every control is the parameter's own (drag, double-click reset, right-click menu, undo, sync).
// Drawn data (curves, images) goes through setPluginState as one undo step (merged while dragging).
#include "../../app/LayoutAudit.h"
#include "app/GsfLive.h"
#include <array>
#include <cstdlib>
#include <filesystem>
#include <map>
#include "../../core/PluginBrand.h"
#include "../../app/UrlImportUi.h"
#include "../../app/ContextMenus.h"
#include "../../app/icons/Wordmark.h"
#include "../../core/KnobMagnet.h"
#include "../../engine/Dsp.h"
#include "../../engine/Sample.h"
#include "../synths/synths_dusk_ui.h"
#include "harmor.h"
#include "../spacefx/hb2_row.h"
#include "models_dusk.h"
#include "models.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::models {

namespace {

using namespace hm;
namespace dx = synths::duskx;
constexpr float kW = 1020, kH = 656;

struct HmUi {
  int page = 0;  // 0 curves, 1 image, 2 effects, 3 advanced
  int part = 0;
  int filter = 0;      // filter shown in the filter card (view only)
  int target = ArVol;  // < kArts: articulator; else shape kArts + s
  int curve = 0;       // 0 envelope, 1 LFO, 2.. maps
  int sel = -1;
  int hdrSeen = -1;    // the page the plugin header's tabs showed last (B2): a header click differs from it
};
HmUi& ui(const PluginTarget& t) {
  static std::map<uint64_t, HmUi> m;
  auto it = m.find(t.key());
  if (it != m.end()) return it->second;
  HmUi u;
  if (const char* e = std::getenv("GL_HARMOR_TAB")) u.page = std::clamp(std::atoi(e), 0, 3);  // dev: screenshots
  if (const char* e = std::getenv("GL_HARMOR_PART")) u.part = std::clamp(std::atoi(e), 0, 1);
  return m[t.key()] = u;
}

uint64_t mkey(const PluginTarget& t, int what) { return (t.key() * 1099511628211ull) ^ (0x484D0000ull + static_cast<uint64_t>(what)); }
void commit(App& a, const PluginTarget& t, const PluginState& st, const PatchData& d, const char* label, int what) {
  PluginState ns = st;
  ns.data = serializePatch(d);
  if (!(ns == st)) setPluginState(a, t, ns, label, mkey(t, what));
}

float pv(const PluginState& st, int k, float def) {
  return k >= 0 && static_cast<size_t>(k) < st.params.size() ? st.params[static_cast<size_t>(k)] : def;
}
int pi(const PluginState& st, int k, int def) { return static_cast<int>(std::lround(pv(st, k, static_cast<float>(def)))); }

std::string fmtF(double v, const char* f) {
  char b[32];
  std::snprintf(b, sizeof b, f, v);
  return b;
}
std::string f1(double v) { return fmtF(v, "%.1f"); }
std::string f2(double v) { return fmtF(v, "%.2f"); }
std::string fInt(double v) { return fmtF(std::round(v), "%.0f"); }
std::string fCt(double v) { return fmtF(std::round(v), "%.0f ct"); }
std::string fSec(double v) { return dx::fmtCompactSec(v); }
std::string fHz(double v) { return v >= 1000.0 ? fmtF(v / 1000.0, v >= 9995.0 ? "%.0fk" : "%.1fk") : fmtF(v, "%.0f Hz"); }

// ------------------------------------------------------------------ spectrum at rest
// The edited part's partial levels for a middle C at the note's start, with every articulator at its
// resting value (no envelope, LFO or mapping applied) and no per-voice randomness: the same steps and
// formulas as HarmorGen::partControl (harmor_dsp.cpp), in the same order. Display only.
constexpr int kEqPts = 128;
struct Spectrum {
  std::vector<float> params;
  std::string data;
  int part = -1;
  double sr = 0;
  int K = 0;
  double f0 = 0;
  std::array<float, kHarm> pre{}, post{};
  std::array<double, kHarm> ratio{};
  std::array<std::array<float, kHarm>, kShapes> sh{};
  std::array<float, kEqPts> localEq{}, globalEq{};
  double cutHz[2] = {0, 0};
};

float sq(float x) { return x * x; }
float eqAt(const std::array<float, kEqPts>& t, double hz) {
  const double x = std::clamp(std::log(std::max(hz, 20.0) / 20.0) / std::log(1000.0), 0.0, 1.0) * (kEqPts - 1);
  const int i = std::min(kEqPts - 2, static_cast<int>(x));
  const float f = static_cast<float>(x - i);
  return t[static_cast<size_t>(i)] + (t[static_cast<size_t>(i + 1)] - t[static_cast<size_t>(i)]) * f;
}
int fltShapeOf(int t) { return t >= 17 ? AfOff : t + 1; }
int resShapeOf(int t) { return t == 8 ? ArBump : t == 9 ? ArNoise : std::clamp(t, 0, ArCount - 1); }

// One filter's gain at `hz` (engine formula, resting articulators; `k` 0-based partial for the masks).
double filterGainAt(const PluginState& st, const PatchData& d, const Spectrum& s, int p, int f, double hz, int k) {
  const int type = std::clamp(pi(st, flt(p, f, PfF1Type), f == 0 ? 4 : 17), 0, kFltShapes - 1);
  if (type == 17) return 1.0;
  const int rType = std::clamp(pi(st, flt(p, f, PfF1ResType), 0), 0, kResShapes - 1);
  const float width = pv(st, flt(p, f, PfF1Width), 0.5f), res = pv(st, flt(p, f, PfF1Res), 0);
  const float resWidth = pv(st, flt(p, f, PfF1ResWidth), 0.5f), resOfs = pv(st, flt(p, f, PfF1ResOfs), 0);
  const PartData& pd = d.part[static_cast<size_t>(p)];
  const size_t ki = static_cast<size_t>(std::clamp(k, 0, kHarm - 1));
  const double wOct = std::pow(2.0, 4.0 * width - 1.0);
  const double oct = std::log2(std::max(1.0, hz) / s.cutHz[f]);
  double g;
  if (type >= kFltCustom1) {
    const Curve& cv = pd.shapes[static_cast<size_t>(type == kFltCustom1 ? ShFilter1 : ShFilter2)];
    const double tt = std::clamp(0.5 + oct * 1024.0 / wOct / 2047.0, 0.0, 1.0);
    g = cv.pts.empty() ? 1.0 : curveAt(cv, tt * curveLength(cv));
  } else {
    g = filterShape(fltShapeOf(type), oct, wOct);
  }
  const double ra = 0.1 * (std::pow(11.0, std::clamp(static_cast<double>(res), 0.0, 1.0)) - 1.0) * 0.25;
  if (ra > 0) {
    const double rc = s.cutHz[f] * std::pow(2.0, resOfs / 1200.0);
    const double ro = std::log2(std::max(1.0, hz) / rc);
    const double rw = std::pow(2.0, 4.0 * resWidth - 2.0);
    double rv;
    if (rType >= kResCustom1) {
      const Curve& cv = pd.shapes[static_cast<size_t>(rType == kResCustom1 ? ShRes1 : ShRes2)];
      const double tt = 0.5 + ro * 1024.0 / rw / 1023.0;
      rv = tt < 0 || tt > 1 || cv.pts.empty() ? 0.0 : (curveAt(cv, tt * curveLength(cv)) - 0.5) * 14.0;
    } else {
      rv = resonanceShape(resShapeOf(rType), ro, rw, 0, k + 1);
    }
    g += ra * rv * s.sh[f == 0 ? ShMaskRes1 : ShMaskRes2][ki];
  }
  const float mask = s.sh[f == 0 ? ShMaskF1 : ShMaskF2][ki];
  return 1.0 + (std::max(0.0, g) - 1.0) * mask;
}
double filterPairAt(const PluginState& st, const PatchData& d, const Spectrum& s, int p, double hz, int k) {
  const float g0 = static_cast<float>(filterGainAt(st, d, s, p, 0, hz, k)), g1 = static_cast<float>(filterGainAt(st, d, s, p, 1, hz, k));
  const float fm = std::clamp(pv(st, pf(p, PfFMix), 1), -1.0f, 1.0f);
  const float ser = g0 * g1, par = 0.5f * (g0 + g1);
  return par + (ser - par) * (fm + 1) * 0.5f;
}
double phaserAt(const PluginState& st, const PatchData& d, const Spectrum& s, int p, double hz, double ratio, int k) {
  const float phMix = pv(st, pf(p, PfPhMix), 0);
  const int phType = pi(st, pf(p, PfPhType), 0);
  if (phMix <= 0 || phType == ApFreq) return 1.0;
  const int phScale = pi(st, pf(p, PfPhScale), 0);
  const double dens = 32.0 * std::pow(2.0, 8.0 * (pv(st, pf(p, PfPhWidth), 0.5f) - 1.0));
  const double off = pv(st, pf(p, PfPhOfs), 0.5f);
  double ph = phScale == 1 ? hz / 1000.0 * dens * 0.5 + off : phScale == 2 ? ratio * dens * 0.25 + off : std::log2(std::max(hz, 1.0) / 20.0) * dens + off;
  double val;
  const Curve& pc = d.part[static_cast<size_t>(p)].shapes[ShPhaser];
  if (phType == 10 && !pc.pts.empty()) {
    ph -= std::floor(ph);
    val = curveAt(pc, ph * curveLength(pc)) * 2.0;
  } else {
    val = phaserShape(std::min(phType, ApCount - 1), ph);
  }
  const float m = phMix * s.sh[ShMaskPhaser][static_cast<size_t>(std::clamp(k, 0, kHarm - 1))];
  return m * val + (1 - m);
}

const Spectrum& spectrumOf(const PluginTarget& t, const PluginState& st, const PatchData& d, int p, double sr) {
  static std::map<uint64_t, Spectrum> cache;
  Spectrum& s = cache[t.key()];
  if (s.part == p && s.sr == sr && s.params == st.params && s.data == st.data) return s;
  s.params = st.params, s.data = st.data, s.part = p, s.sr = sr;
  const PartData& pd = d.part[static_cast<size_t>(p)];
  for (int sh = 0; sh < kShapes; ++sh)
    for (int k = 1; k <= kHarm; ++k)
      s.sh[static_cast<size_t>(sh)][static_cast<size_t>(k - 1)] = static_cast<float>(shapeAtHarmonic(pd.shapes[static_cast<size_t>(sh)], k, kHarm, neutralShape(sh)));
  for (int i = 0; i < kEqPts; ++i) {
    const double hz = 20.0 * std::pow(1000.0, i / (kEqPts - 1.0));
    s.localEq[static_cast<size_t>(i)] = static_cast<float>(shapeAtHz(pd.shapes[ShLocalEq], hz, 0.25f));
    s.globalEq[static_cast<size_t>(i)] = static_cast<float>(shapeAtHz(pd.shapes[ShGlobalEq], hz, 0.25f));
  }
  auto P = [&](int f, float def) { return pv(st, pf(p, f), def); };
  auto I = [&](int f, int def) { return pi(st, pf(p, f), def); };
  const double freqRatio = P(PfFreqMul, 1) / std::max(1.0f, P(PfFreqDiv, 1));
  const double detRatio = P(PfDetMul, 1) / std::max(1.0f, P(PfDetDiv, 1));
  s.f0 = dsp::noteToHz(60.0 + pv(st, GmPitch, 0) / 100.0) * freqRatio;
  const double nyq = sr * 0.47;
  const int uni = std::clamp(I(PfUniOrder, 1), 1, 9);
  const int stride = kHarm / uni;
  const int K = std::min(stride, std::max(1, static_cast<int>(nyq / std::max(1.0, s.f0))));
  s.K = K;
  // Image layer at its start column.
  ImageData im = pd.image;
  const int rows = std::min(im.rows, kHarm);
  const bool img = !im.gain.empty() && im.cols > 0 && rows > 0;
  const double imgCol = img ? P(PfImgTime, 0) * std::max(0, im.cols - 1) : -1;
  const float imgMix = P(PfImgGainMix, 1), imgScale = P(PfImgGainScale, 0.5f);
  auto imgGain = [&](int c, int r) { return im.gain[static_cast<size_t>(c) * static_cast<size_t>(im.rows) + static_cast<size_t>(r)] / 255.0f; };
  const float timbreMix = std::clamp(P(PfTimbreMix, 0), 0.0f, 1.0f);
  const int blend = I(PfBlend, 0);
  const float prism = P(PfPrism, 0) * 0.5f;  // the prism articulator rests at 0.5 (bipolar)
  const bool prismMul = I(PfPrismMul, 0) != 0;
  float lvl[kHarm], tmp[kHarm];
  for (int k = 1; k <= K; ++k) {
    const size_t i = static_cast<size_t>(k - 1);
    const float saw = 1.0f / static_cast<float>(k);
    const float t1 = saw * sq(s.sh[ShTimbre1][i] / 0.25f), t2 = saw * sq(s.sh[ShTimbre2][i] / 0.25f);
    float g;
    switch (blend) {
      case 1: g = std::max(0.0f, t1 - t2 * timbreMix); break;
      case 2: g = t1 * (1 - timbreMix) + t1 * t2 * k * timbreMix; break;
      case 3: g = std::max(t1, t2 * timbreMix); break;
      case 4: g = t1 * (1 - timbreMix) + std::min(t1, t2) * timbreMix; break;
      case 5: g = t1; break;  // pluck blend: timbre 1 at the note's start
      default: g = t1 + (t2 - t1) * timbreMix; break;
    }
    if (imgCol >= 0 && static_cast<int>(i) < rows) {
      const int c0 = static_cast<int>(imgCol), c1 = std::min(im.cols - 1, c0 + 1);
      const float fr = static_cast<float>(imgCol - c0);
      const float ig = imgGain(c0, static_cast<int>(i)) * (1 - fr) + imgGain(c1, static_cast<int>(i)) * fr;
      g = g * (1 - imgMix) + ig * imgMix * (0.5f + imgScale);
    } else if (imgCol >= 0) {
      g *= 1 - imgMix;
    }
    double r = k * std::pow(detRatio, std::log2(static_cast<double>(k)));
    if (prism != 0) {
      const double sv = (s.sh[ShPrism][i] - 0.5) * 2.0;
      r = prismMul ? r * std::pow(2.0, prism * sv * 0.5) : r + prism * sv * 0.5 * k;
    }
    if (imgCol >= 0 && !im.freq.empty() && static_cast<int>(i) < rows)
      r *= std::pow(2.0, (im.freq[static_cast<size_t>(static_cast<int>(imgCol)) * static_cast<size_t>(im.rows) + i] / 64.0) * 0.5);
    s.ratio[i] = std::max(0.01, r);
    g *= sq(eqAt(s.localEq, s.f0 * s.ratio[i]) / 0.25f);
    lvl[i] = g;
  }
  const float hBlur = P(PfHBlur, 1), blurMix = P(PfBlurMix, 1);
  if (hBlur > 1.01f && blurMix > 0) {
    const int rad = std::min(32, static_cast<int>(hBlur));
    if (rad >= 1) {
      for (int k = 0; k < K; ++k) tmp[k] = lvl[k];
      for (int k = 0; k < K; ++k) {
        float sum = 0;
        int n = 0;
        for (int j = std::max(0, k - rad); j <= std::min(K - 1, k + rad); ++j) sum += tmp[j], ++n;
        lvl[k] = tmp[k] + (sum / n - tmp[k]) * s.sh[ShMaskBlur][static_cast<size_t>(k)] * blurMix;
      }
    }
  }
  for (int k = 0; k < K; ++k) s.pre[static_cast<size_t>(k)] = lvl[k];
  for (int f = 0; f < 2; ++f) s.cutHz[f] = std::clamp(16.35 * std::pow(2.0, 10.3 * pv(st, flt(p, f, PfF1Cut), 1)), 10.0, 40000.0);
  for (int k = 0; k < K; ++k) lvl[k] *= static_cast<float>(filterPairAt(st, d, s, p, s.f0 * s.ratio[static_cast<size_t>(k)], k));
  for (int k = 0; k < K; ++k) lvl[k] *= static_cast<float>(phaserAt(st, d, s, p, s.f0 * s.ratio[static_cast<size_t>(k)], s.ratio[static_cast<size_t>(k)], k));
  // Harmonizer.
  const float hzMix = P(PfHzMix, 0);
  if (hzMix > 0) {
    for (int k = 0; k < K; ++k) tmp[k] = lvl[k];
    const double strength = 1.331 * std::pow(2.0, 4.0 * P(PfHzStrength, 0));
    const double w = P(PfHzWidth, 0.5f);
    const long shift = std::lround(P(PfHzShift, -1));
    double sum = 0;
    for (int cpy = 1; cpy < 16; ++cpy) {
      const double r = 1.0 - cpy / (5.0 * w + 1.0);
      if (r <= 0) break;
      const double g = std::min(1.0, r * r * r * strength) * hzMix * hzMix;
      sum += g;
      const int step = 1 << cpy;
      for (int src = 1; src <= K; ++src) {
        const long tt = static_cast<long>(src) * step + shift + 1;
        if (tt < 1 || tt > K) break;
        lvl[tt - 1] += static_cast<float>(g * tmp[src - 1] * s.sh[ShMaskHarm][static_cast<size_t>(tt - 1)]);
      }
    }
    for (int k = 0; k < K; ++k) lvl[k] *= static_cast<float>(1.0 / (1.0 + sum));
  }
  // Clipping and protection.
  float peak = 1e-9f;
  for (int k = 0; k < K; ++k) peak = std::max(peak, lvl[k]);
  const float clip = P(PfClip, 1);
  const float thr = std::clamp(clip, 0.0f, 1.0f) * peak;
  const int clipMode = I(PfClipMode, 0);
  if (clip < 0.999f)
    for (int k = 0; k < K; ++k) {
      const float w = s.sh[ShClip][static_cast<size_t>(k)] * 2.0f;
      float g = lvl[k];
      switch (clipMode) {
        case 0: g = std::min(g, thr); break;
        case 1: g = g < thr ? g * g / std::max(1e-9f, thr) : g; break;
        case 2: g = g < thr ? g * 0.1f : g; break;
        case 3: g = g < thr ? 0.0f : g; break;
        default: g = std::max(0.0f, g - thr); break;
      }
      lvl[k] += (g - lvl[k]) * std::clamp(w, 0.0f, 1.0f);
    }
  const float protect = P(PfProtect, 0);
  if (protect > 0)
    for (int k = 0; k < std::min(K, 8); ++k) lvl[k] += (s.pre[static_cast<size_t>(k)] - lvl[k]) * protect * s.sh[ShProtect][static_cast<size_t>(k)];
  double e = 0;
  for (int k = 0; k < K; ++k) {
    lvl[k] *= sq(eqAt(s.globalEq, s.f0 * s.ratio[static_cast<size_t>(k)]) / 0.25f);
    e += static_cast<double>(lvl[k]) * lvl[k];
  }
  const float autoGain = P(PfAutoGain, 0);
  if (autoGain > 0 && e > 1e-12) {
    const float ag = static_cast<float>(std::pow(1.0 / std::sqrt(e) * 0.8, autoGain));
    for (int k = 0; k < K; ++k) lvl[k] *= ag;
  }
  for (int k = 0; k < K; ++k) s.post[static_cast<size_t>(k)] = lvl[k];
  return s;
}

void drawSpectrum(App& a, const dusk::Canvas& cv, const PluginState& st, const PatchData& d, const Spectrum& s, int p, ImVec2 p0, ImVec2 p1,
                  ImU32 partCol) {
  (void)a;
  const auto& C = cv.c;
  const ImU32 colF = C.led, colPh = theme::litRole(theme::role::kLfo[0]);
  const float padL = cv.d(30.0f), padR = cv.d(8.0f), padT = cv.d(22.0f), padB = cv.d(16.0f);
  const float x0 = p0.x + padL, x1 = p1.x - padR, y0 = p0.y + padT, y1 = p1.y - padB;
  constexpr double kTop = 6.0, kBot = -60.0;
  auto fx = [&](double hz) { return x0 + static_cast<float>(std::clamp(std::log(std::clamp(hz, 20.0, 20000.0) / 20.0) / std::log(1000.0), 0.0, 1.0)) * (x1 - x0); };
  auto dy = [&](double db) { return y0 + static_cast<float>((kTop - std::clamp(db, kBot, kTop)) / (kTop - kBot)) * (y1 - y0); };
  // Grid.
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  for (double db : {0.0, -24.0, -48.0}) {
    const float y = dy(db);
    dusk::dashedLine(cv.dl, ImVec2(x0, y), ImVec2(x1, y), db == 0.0 ? C.gridLine : C.gridSub, cv.d(2.0f), cv.d(3.0f));
    const std::string lb = fmtF(db, "%.0f");
    const ImVec2 ts = ui::TextSizeExact(lb.c_str());
    cv.dl->AddText(ImVec2(x0 - cv.d(5.0f) - ts.x, y - ts.y * 0.5f), C.textDim, lb.c_str());
  }
  static const double kHz[] = {50, 100, 250, 500, 1000, 2500, 5000, 10000};
  static const char* kHzL[] = {"50", "100", "250", "500", "1k", "2.5k", "5k", "10k"};
  for (int i = 0; i < 8; ++i) {
    const float x = fx(kHz[i]);
    cv.dl->AddLine(ImVec2(x, y0), ImVec2(x, y1), C.gridSub, 1.0f);
    const ImVec2 ts = ui::TextSizeExact(kHzL[i]);
    cv.dl->AddText(ImVec2(x - ts.x * 0.5f, y1 + cv.d(3.0f)), C.textDim, kHzL[i]);
  }
  ImGui::PopFont();
  // Partials: before the filters (outline) and the result (filled bars); 0 dB = the loudest one.
  float ref = 1e-9f;
  for (int k = 0; k < s.K; ++k) ref = std::max({ref, s.pre[static_cast<size_t>(k)], s.post[static_cast<size_t>(k)]});
  const bool on = pi(st, pf(p, PfEnabled), p == 0 ? 1 : 0) != 0;
  const ImU32 barCol = on ? partCol : C.textDim;
  for (int k = 0; k < s.K; ++k) {
    const double hz = s.f0 * s.ratio[static_cast<size_t>(k)];
    if (hz < 20.0 || hz > 20000.0) continue;
    const float x = fx(hz);
    const double dbPre = 20.0 * std::log10(std::max(1e-9f, s.pre[static_cast<size_t>(k)] / ref));
    const double dbPost = 20.0 * std::log10(std::max(1e-9f, s.post[static_cast<size_t>(k)] / ref));
    if (dbPre > kBot) cv.dl->AddLine(ImVec2(x, y1), ImVec2(x, dy(dbPre)), theme::withAlpha(C.textDim, C.dark ? 0.35f : 0.40f), cv.d(1.0f));
    if (dbPost > kBot) cv.dl->AddLine(ImVec2(x, y1), ImVec2(x, dy(dbPost)), barCol, cv.d(1.6f));
  }
  // The two filters together (gain at each frequency, 0 dB at the reference line) and the phaser comb.
  constexpr int N = 160;
  ImVec2 pts[N + 1], phs[N + 1];
  for (int i = 0; i <= N; ++i) {
    const double hz = 20.0 * std::pow(1000.0, static_cast<double>(i) / N);
    const int k = std::clamp(static_cast<int>(std::lround(hz / std::max(1.0, s.f0))), 1, kHarm) - 1;
    const double g = filterPairAt(st, d, s, p, hz, k);
    pts[i] = ImVec2(fx(hz), dy(20.0 * std::log10(std::max(1e-6, g))));
    const double ph = phaserAt(st, d, s, p, hz, hz / std::max(1.0, s.f0), k);
    phs[i] = ImVec2(fx(hz), dy(20.0 * std::log10(std::max(1e-6, ph))));
  }
  const bool phOn = pv(st, pf(p, PfPhMix), 0) > 0;
  if (phOn) cv.dl->AddPolyline(phs, N + 1, theme::withAlpha(colPh, 0.85f), 0, cv.d(1.2f));
  dusk::glowPoly(cv.dl, pts, N + 1, colF, cv.d(1.6f), C.dark);
  // Legend and the note it is computed for.
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  float lx = p0.x + cv.d(8.0f);
  const float ly = p0.y + cv.d(5.0f);
  lx = dusk::legendItem(cv, ImVec2(lx, ly), theme::withAlpha(C.textDim, 0.7f), false, "Before filters", C.textDim);
  lx = dusk::legendItem(cv, ImVec2(lx, ly), barCol, false, "Partials", C.textDim);
  lx = dusk::legendItem(cv, ImVec2(lx, ly), colF, false, "Filters", C.textDim);
  if (phOn) lx = dusk::legendItem(cv, ImVec2(lx, ly), colPh, false, "Phaser", C.textDim);
  const std::string note = "Middle C, at rest";
  const ImVec2 ts = ui::TextSizeExact(note.c_str());
  if (lx + ts.x < p1.x - cv.d(8.0f)) cv.dl->AddText(ImVec2(p1.x - cv.d(8.0f) - ts.x, ly), C.textDim, note.c_str());
  ImGui::PopFont();
}

// Timbre table thumbnail: the first 24 harmonic levels (as the engine builds them from the table),
// square-root scaled. Click: edit that table on the Curves page.
bool timbreThumb(App& a, const dusk::Canvas& cv, const char* id, const Curve& c, float x, float y, float w, float h, const char* label, ImU32 col) {
  auto [p0, p1] = dusk::well(cv, x, y, w, h);
  constexpr int n = 24;
  const float top = p0.y + cv.d(15.0f), bot = p1.y - cv.d(4.0f);
  const float bw = (p1.x - p0.x - cv.d(10.0f)) / n;
  for (int k = 1; k <= n; ++k) {
    const double v = std::min(1.0, (1.0 / k) * sq(static_cast<float>(shapeAtHarmonic(c, k, kHarm, 0.25f) / 0.25)));
    const float hh = static_cast<float>(std::sqrt(std::clamp(v, 0.0, 1.0))) * (bot - top);
    const float bx = p0.x + cv.d(5.0f) + (k - 1) * bw;
    if (hh > 0.5f) cv.dl->AddRectFilled(ImVec2(bx, bot - hh), ImVec2(bx + std::max(1.0f, bw - cv.d(1.0f)), bot), col);
  }
  ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
  cv.dl->AddText(ImVec2(p0.x + cv.d(5.0f), p0.y + cv.d(2.5f)), cv.c.textDim, label);
  ImGui::PopFont();
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton(id, ImVec2(p1.x - p0.x, p1.y - p0.y));
  if (ImGui::IsItemHovered()) {
    cv.dl->AddRect(p0, p1, col, cv.d(4.0f), 0, 1.0f);
    a.setHint(keycaps::fill(i18n::N_("%s table: the first 24 harmonics   (click to edit it on the Curves page)"), {std::string(label)}));
  }
  return clicked;
}

void drawImage(const dusk::Canvas& cv, const ImageData& im, ImVec2 p0, ImVec2 p1, ImU32 col, float startFrac, int maxCols, int maxRows) {
  if (im.gain.empty() || im.cols <= 0 || im.rows <= 0) return;
  const int vc = std::min(im.cols, maxCols), vr = std::min(im.rows, maxRows);
  const float cw = (p1.x - p0.x - 4) / vc, rh = (p1.y - p0.y - 4) / vr;
  for (int x = 0; x < vc; ++x)
    for (int y = 0; y < vr; ++y) {
      const int sc = x * im.cols / vc, sr = y * im.rows / vr;
      const float g = im.gain[static_cast<size_t>(sc) * static_cast<size_t>(im.rows) + static_cast<size_t>(sr)] / 255.0f;
      if (g < 0.02f) continue;
      cv.dl->AddRectFilled(ImVec2(p0.x + 2 + x * cw, p1.y - 2 - (y + 1) * rh), ImVec2(p0.x + 2 + (x + 1) * cw, p1.y - 2 - y * rh),
                           theme::withAlpha(col, std::sqrt(g)));
    }
  const float sx = p0.x + 2 + std::clamp(startFrac, 0.0f, 1.0f) * (p1.x - p0.x - 4);
  cv.dl->AddLine(ImVec2(sx, p0.y + 2), ImVec2(sx, p1.y - 2), cv.c.hot, cv.d(1.2f));
}

// ------------------------------------------------------------------ pages
void curvesPage(App& a, const PluginTarget& t, const PluginState& st, PatchData& d, const dusk::Canvas& cv, HmUi& u, float x, float y, float w,
                float h, ImU32 partCol) {
  const auto& C = cv.c;
  ImGui::PushID("curves");
  const int total = kArts + kShapes;
  audit::nextJoined();  // K-544: < [target] > is one stepper control
  if (dusk::button(cv, "##tgtPrev", x, y, 22, 22, "<", false, "Previous articulator or shaping curve")) u.target = (u.target + total - 1) % total, u.sel = -1;
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Previous curve"));  // K-475 A8c (it reads "<")
  const bool isShape = u.target >= kArts;
  const char* tname = isShape ? kShapeNames[u.target - kArts] : kArtNames[u.target];
  const int drawn = u.target;
  {  // Target picker: a field that opens the list of articulators and shaping curves.
    const ImVec2 p0 = cv.p(x + 26, y), p1 = cv.p(x + 246, y + 22);
    ImGui::SetCursorScreenPos(p0);
    audit::nextJoined();
    if (ImGui::InvisibleButton("##tgtPick", ImVec2(p1.x - p0.x, p1.y - p0.y))) ImGui::OpenPopup("##tgtMenu");
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::ComboBox, i18n::tr("Curve"), tname);  // K-475 A8c: the curve being edited as its value
    const bool hov = ImGui::IsItemHovered();
    cv.dl->AddRectFilled(p0, p1, hov ? theme::mix(C.fieldBg, C.raisedTop, 0.25f) : C.fieldBg, cv.d(3.5f));
    cv.dl->AddRect(p0, p1, hov ? C.onBorder : C.fieldBorder, cv.d(3.5f), 0, 1.0f);
    ImGui::PushFont(nullptr, cv.font(10.0f));
    const float ty = theme::textTop(ImGui::GetFont(), cv.font(10.0f), p0.y, p1.y - p0.y);
    cv.dl->AddText(ImVec2(p0.x + cv.d(7.0f), ty), C.textDim, isShape ? "Shape" : "Target");
    const ImVec2 ts = ui::TextSizeExact(tname);
    cv.dl->AddText(ImVec2(p1.x - cv.d(20.0f) - ts.x, ty), partCol, tname);
    ImGui::PopFont();
    dusk::chevronDown(cv.dl, ImVec2(p1.x - cv.d(9.0f), (p0.y + p1.y) * 0.5f), cv.d(2.8f), C.textDim);
    if (hov) a.setHint("Choose the articulator or shaping curve to edit");
    if (ImGui::BeginPopup("##tgtMenu")) {
      ImGui::TextDisabled("%s", "Articulators");
      for (int i = 0; i < kArts; ++i) {
        ImGui::PushID(i);
        if (ImGui::Selectable(kArtNames[i], u.target == i)) u.target = i, u.sel = -1;
        ImGui::PopID();
      }
      ImGui::Separator();
      ImGui::TextDisabled("%s", "Shaping curves");
      for (int i = 0; i < kShapes; ++i) {
        ImGui::PushID(1000 + i);
        if (ImGui::Selectable(kShapeNames[i], u.target == kArts + i)) u.target = kArts + i, u.sel = -1;
        ImGui::PopID();
      }
      ImGui::EndPopup();
    }
  }
  if (dusk::button(cv, "##tgtNext", x + 250, y, 22, 22, ">", false, "Next articulator or shaping curve")) u.target = (u.target + 1) % total, u.sel = -1;
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Next curve"));  // K-475 A8c (it reads ">")

  const int picked = u.target;  // K-587: the frame is drawn for one target throughout: a curve picked above shows from the next frame (it changed lists half way)
  u.target = drawn;
  PartData& P = d.part[static_cast<size_t>(u.part)];
  Curve* c = nullptr;
  float neutral = 0.5f;
  bool timeAxis = false;
  static const char* kKinds[11] = {"Env", "LFO", "Key", "Vel", "X", "Y", "Z", "Rand", "Uni", "Held", "X spd"};
  static const char* kKindHints[11] = {"Envelope over time", "LFO cycle", "Mapping over the key", "Mapping over the velocity",
                                       "Mapping over mod X", "Mapping over mod Y", "Mapping over mod Z", "Mapping over a random value per note",
                                       "Mapping over the unison copy", "Mapping over the number of held notes", "Mapping over the speed of mod X"};
  if (isShape) {
    c = &P.shapes[static_cast<size_t>(u.target - kArts)];
    neutral = neutralShape(u.target - kArts);
  } else {
    ArtData& A = P.arts[static_cast<size_t>(u.target)];
    neutral = A.bipolar ? 0.5f : 1.0f;
    if (u.curve == 0) c = &A.env, timeAxis = true;
    else if (u.curve == 1) c = &A.lfo;
    else c = &A.maps[static_cast<size_t>(u.curve - 2)];
  }
  const bool envOrLfo = !isShape && u.curve <= 1;
  float bx = x + 282;
  if (envOrLfo) {
    bool on = c->enabled;
    if (dusk::button(cv, "##curveOn", bx, y, 76, 22, on ? "Enabled" : "Disabled", on, "Switch this envelope or LFO on or off")) {
      c->enabled = !on;
      commit(a, t, st, d, "Toggle articulator", 0x7000 + u.target);
    }
    if (a11ytree::collecting()) {  // K-475 A8c: a toggle (it reads Enabled / Disabled)
      a11ytree::node(a11y::Role::Toggle, i18n::tr("Curve on"));
      if (on) a11ytree::states(a11y::state::Pressed);
    }
    bx += 84;  // K-544: a group gap between the two buttons
    const bool canSus = u.curve == 0 && u.sel >= 0 && u.sel < static_cast<int>(c->pts.size());
    if (dusk::button(cv, "##susPt", bx, y, 92, 22, canSus && c->sustain == u.sel ? "Sustain on" : "Set sustain", canSus && c->sustain == u.sel,
                     canSus ? "Make the selected point the sustain point" : "Select a point of the envelope first", 10.0f, canSus)) {
      c->sustain = c->sustain == u.sel ? -1 : u.sel;
      commit(a, t, st, d, "Sustain point", 0x7100 + u.target);
    }
    if (a11ytree::collecting()) {  // K-475 A8c: a toggle on the selected point (unavailable with no point selected)
      a11ytree::node(a11y::Role::Toggle, i18n::tr("Sustain point"));
      a11ytree::states(static_cast<uint16_t>((canSus && c->sustain == u.sel ? a11y::state::Pressed : 0) | (canSus ? 0 : a11y::state::Disabled)));
    }
  }
  if (dusk::button(cv, "##curveReset", x + w - 58, y, 58, 22, "Reset", false, "Put this curve back to its default")) {
    if (isShape || u.curve >= 2) *c = Curve{};
    else *c = u.curve == 0 ? PatchData().part[0].arts[static_cast<size_t>(u.target)].env : PatchData().part[0].arts[static_cast<size_t>(u.target)].lfo;
    u.sel = -1;
    commit(a, t, st, d, "Reset curve", 0x7200 + u.target);
  }
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Reset curve"));  // K-475 A8c
  // Graph.
  const float gy = y + 28, gh = h - 28 - (isShape ? 0 : 28);
  auto [g0, g1] = dusk::well(cv, x, gy, w, gh);
  {
    char cap[96];
    if (isShape) std::snprintf(cap, sizeof cap, "%s over the partials (left: the fundamental)", tname);
    else std::snprintf(cap, sizeof cap, "%s · %s (%s)", kKindHints[u.curve], tname, P.arts[static_cast<size_t>(u.target)].bipolar ? "bipolar" : "unipolar");
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    cv.dl->AddText(ImVec2(g0.x + cv.d(8.0f), g0.y + cv.d(4.0f)), C.textDim, cap);
    if (!isShape) {
      const ArtData& A = P.arts[static_cast<size_t>(u.target)];
      char info[96];
      std::snprintf(info, sizeof info, "Times A %.2fx  D %.2fx  R %.2fx · LFO %.2f /s", static_cast<double>(A.att), static_cast<double>(A.dec),
                    static_cast<double>(A.rel), static_cast<double>(A.lfoSpeed));
      const ImVec2 ts = ui::TextSizeExact(info);
      cv.dl->AddText(ImVec2(g1.x - cv.d(8.0f) - ts.x, g0.y + cv.d(4.0f)), C.textDim, info);
    }
    ImGui::PopFont();
  }
  if (duskCurveEdit(a, cv, "##hmcurve", g0, g1, *c, timeAxis, neutral, u.sel, partCol)) {
    if (envOrLfo) c->enabled = true;
    commit(a, t, st, d, "Edit curve", 1 + u.target * 16 + u.curve);
  }
  // K-475 A8c: the curve and its points (pointer edits; named here: models_dusk.h is no extracted source)
  if (a11ytree::collecting())
    a11ytree::nodeFor(ImGui::GetID("##hmcurve"), a11y::Role::Image, i18n::tr("Curve"), i18n::plural(static_cast<long>(c->pts.size()), "%d point", "%d points"));
  if (!isShape) {
    int kind = u.curve;
    if (dusk::pageTabs(cv, "##curveKind", kKinds, 11, &kind, partCol, x, y + h - 22, true, w, kKindHints)) u.curve = kind, u.sel = -1;
  }
  if (picked != drawn) u.target = picked, u.sel = -1;
  ImGui::PopID();
}

// An audio file resynthesized into part `p`'s image (LOAD AUDIO, Import from URL), one undo step.
bool resynthesize(App& a, const PluginTarget& t, const std::string& path, int p) {
  const PluginState* s0 = t.state(a.doc.song());
  if (!s0) return false;
  SamplePtr smp = sampleCache().get(path);
  if (!smp) return false;
  std::vector<float> mono(smp->left);
  for (size_t i = 0; i < mono.size() && i < smp->right.size(); ++i) mono[i] = 0.5f * (mono[i] + smp->right[i]);
  PatchData dd;
  parsePatch(s0->data, dd);
  ImageData out;
  if (!analyzeAudio(mono, smp->sampleRate, 255, 0.01, out)) return false;
  out.source = path;
  dd.part[static_cast<size_t>(p)].image = out;
  PluginState ns = *s0;
  ns.data = serializePatch(dd);
  ns.params[static_cast<size_t>(pf(p, PfImgGainMix))] = 1;
  setPluginState(a, t, ns, "Resynthesize audio");
  return true;
}

void imagePage(App& a, const PluginTarget& t, const PluginState& st, PatchData& d, const dusk::Canvas& cv, HmUi& u, float x, float y, float h,
               ImU32 partCol) {
  const auto& C = cv.c;
  ImGui::PushID("image");
  const int p = u.part;
  ImageData& im = d.part[static_cast<size_t>(p)].image;
  auto [w0, w1] = dusk::well(cv, x, y, 330, h);
  drawImage(cv, im, ImVec2(w0.x, w0.y + cv.d(16.0f)), w1, partCol, pv(st, pf(p, PfImgTime), 0), 210, 110);
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  if (im.gain.empty()) {
    const char* msg = im.source.empty() ? "No image: load an audio file or a picture" : "The image is analysed from its source file";
    const ImVec2 ts = ui::TextSizeExact(msg);
    cv.dl->AddText(ImVec2((w0.x + w1.x - ts.x) * 0.5f, (w0.y + w1.y - ts.y) * 0.5f), C.textDim, msg);
  }
  const std::string src = im.source.empty() ? std::string("Image layer") : std::filesystem::path(im.source).filename().string();
  theme::textEllipsis(cv.dl, ImGui::GetFont(), cv.font(9.0f), ImVec2(w0.x + cv.d(8.0f), w0.y + cv.d(4.0f)), w1.x - w0.x - cv.d(100.0f), C.textDim,
                      src.c_str());
  if (!im.gain.empty()) {
    const std::string dims = fmtF(im.rows, "%.0f partials");
    const ImVec2 ts = ui::TextSizeExact(dims.c_str());
    cv.dl->AddText(ImVec2(w1.x - cv.d(8.0f) - ts.x, w0.y + cv.d(4.0f)), C.textDim, dims.c_str());
  }
  ImGui::PopFont();
  const PluginTarget tc = t;
  const float bx = x + 338;
  if (dusk::button(cv, "##loadAudio", bx, y, 96, 22, "Load audio", false, "Resynthesize an audio file into this part's image layer"))
    menus::fileDialog(a, "Resynthesize audio", false, {".wav", ".flac", ".ogg", ".mp3", ".wv"}, "",
                      [&a, tc, p](const std::string& path) { resynthesize(a, tc, path, p); });
  if (dusk::button(cv, "##urlAudio", bx + 104, y, 80, 22, "From URL", false, "Import from URL: a web link's audio, resynthesized into this part's image")) {
    const std::string label = std::string(pluginDisplayName("gl.harmor")) + (p == 0 ? " (Part A)" : " (Part B)");
    urlimportui::openFor(a, urlimportui::Target{label, [tc, p](App& app, const std::string& path, const std::string&) { resynthesize(app, tc, path, p); }, false});
  }
  if (dusk::button(cv, "##loadPic", bx + 192, y, 96, 22, "Load picture", false, "Use a picture as this part's image layer"))
    menus::fileDialog(a, "Load picture", false, {".bmp", ".ppm", ".pgm", ".tga"}, "", [&a, tc, p](const std::string& path) {
      const PluginState* s0 = tc.state(a.doc.song());
      if (!s0) return;
      PatchData dd;
      parsePatch(s0->data, dd);
      ImageData out;
      if (!imageFromPicture(path, 128, out)) return;
      dd.part[static_cast<size_t>(p)].image = out;
      PluginState ns = *s0;
      ns.data = serializePatch(dd);
      setPluginState(a, tc, ns, "Load picture");
    });
  const bool hasImg = !im.gain.empty() || !im.source.empty();
  if (dusk::button(cv, "##clearImg", bx + 296, y, 46, 22, "Clear", false, "Remove this part's image layer", 10.0f, hasImg)) {
    im = ImageData{};
    commit(a, t, st, d, "Clear image", 0x7300);
  }
  auto P = [&](int f) { return pf(p, f); };
  const float cw = 57.0f, kx = bx + cw * 0.5f;
  const ImU32 cO = C.hot, cS = C.mod;
  dx::knobCompact(a, t, cv, P(PfImgTime), kx, y + 30, 24, "Start", cw, cO, false, false, dx::fmtPct01);
  dx::knobCompact(a, t, cv, P(PfImgTimeSmooth), kx + cw, y + 30, 24, "Smooth", cw, cO, false, false, fSec);
  dx::knobCompact(a, t, cv, P(PfImgSpeed), kx + cw * 2, y + 30, 24, "Speed", cw, cO, false, false, f2);
  dx::knobCompact(a, t, cv, P(PfImgSpeedOct), kx + cw * 3, y + 30, 24, "Octaves", cw, cO, false, false, [](double v) { return fmtF(v, "%+.1f"); });
  dx::knobCompact(a, t, cv, P(PfImgSharp), kx + cw * 4, y + 30, 24, "Sharpen", cw, cS, false, false, f2);
  dx::knobCompact(a, t, cv, P(PfImgGainScale), kx + cw * 5, y + 30, 24, "Gain", cw, cS, false, false, f2);
  dx::knobCompact(a, t, cv, P(PfImgFreqScale), kx, y + 82, 24, "Freq scale", cw, cS, false, false, f2);
  dx::knobCompact(a, t, cv, P(PfImgFormant), kx + cw, y + 82, 24, "Formant", cw, cS, false, false, [](double v) { return fmtF(v, "%+.1f st"); });
  dx::knobCompact(a, t, cv, P(PfImgFormantMix), kx + cw * 2, y + 82, 24, "Form mix", cw, cS, false, false, dx::fmtPct01);
  dx::knobCompact(a, t, cv, P(PfImgGainMix), kx + cw * 3, y + 82, 24, "Mix", cw, cO, false, false, dx::fmtPct01);
  dx::comboFieldCompact(a, t, cv, P(PfImgLoop), bx, y + h - 22, 167, 22, "Playback", cO, 9.6f);  // K-544: group gap
  dx::comboFieldCompact(a, t, cv, P(PfImgFreqMode), bx + 175, y + h - 22, 167, 22, "Freq mode", cS, 9.6f);
  ImGui::PopID();
}

void effectsPage(App& a, const PluginTarget& t, const PluginState& st, const dusk::Canvas& cv, float x, float y, float h) {
  const auto& C = cv.c;
  ImGui::PushID("effects");
  const ImU32 rose = theme::litRole(theme::role::kLfo[7]), violet = theme::litRole(theme::role::kLfo[0]);
  auto sub = [&](float sx, float sw, const char* title, ImU32 col) {
    dusk::subCard(cv, sx, y, sw, h, col);
    dusk::caption(cv, sx + 8, y + 7, sw - 16, title);
  };
  const float r0 = y + 24, step = 23, rh = 20;
  // Drive.
  float sx = x;
  sub(sx, 104, "DRIVE", rose);
  dx::comboFieldCompact(a, t, cv, FxDistType, sx + 6, r0, 92, rh, nullptr, rose, 9.6f);
  dx::valueBarCompact(a, t, cv, FxDistDrive, sx + 6, r0 + step, 92, rh, "Drive", rose, 9.4f, dx::fmtPct01);
  dx::valueBarCompact(a, t, cv, FxDistAsym, sx + 6, r0 + step * 2, 92, rh, "Asym", rose, 9.4f, f2);
  dx::valueBarCompact(a, t, cv, FxDistOut, sx + 6, r0 + step * 3, 92, rh, "Out", rose, 9.4f, f2);
  dx::valueBarCompact(a, t, cv, FxDistMix, sx + 6, r0 + step * 4, 92, rh, "Mix", rose, 9.4f, f2);
  dx::valueBarCompact(a, t, cv, FxDistTone, sx + 6, r0 + step * 5, 92, rh, "Tone", rose, 9.4f, fHz);
  // Chorus (two columns).
  sx += 108;
  sub(sx, 144, "CHORUS", C.mod);
  {
    const float cw = 64;
    dx::valueBarCompact(a, t, cv, FxChOrder, sx + 6, r0, cw, rh, "Voices", C.mod, 9.4f, fInt);
    dx::valueBarCompact(a, t, cv, FxChMix, sx + 74, r0, cw, rh, "Mix", C.mod, 9.4f, f2);
    dx::valueBarCompact(a, t, cv, FxChDepth, sx + 6, r0 + step, cw, rh, "Depth", C.mod, 9.4f, dx::fmtPct01);
    dx::valueBarCompact(a, t, cv, FxChSpeed, sx + 74, r0 + step, cw, rh, "Speed", C.mod, 9.4f, dx::fmtPct01);
    dx::valueBarCompact(a, t, cv, FxChDelay, sx + 6, r0 + step * 2, cw, rh, "Delay", C.mod, 9.4f, dx::fmtPct01);
    dx::valueBarCompact(a, t, cv, FxChSpread, sx + 74, r0 + step * 2, cw, rh, "Spread", C.mod, 9.4f, dx::fmtPct01);
    dx::valueBarCompact(a, t, cv, FxChCross, sx + 6, r0 + step * 3, cw, rh, "Cross", C.mod, 9.4f, f2);
  }
  // Delay.
  sx += 148;
  sub(sx, 160, "DELAY", C.hot);
  {
    const float cw = 70;  // K-544: two columns a group gap apart
    const bool on = pi(st, FxDlOn, 0) != 0;
    dx::toggleTone(a, t, cv, FxDlOn, sx + 6, r0, cw, rh, "On", true, C.hot, 9.6f);
    dx::comboFieldCompact(a, t, cv, FxDlMode, sx + 84, r0, cw, rh, nullptr, C.hot, 9.6f);
    dx::valueBarCompact(a, t, cv, FxDlFeedback, sx + 6, r0 + step, cw, rh, "Fdbk", C.hot, 9.4f, dx::fmtPct01, 0, !on);
    dx::valueBarCompact(a, t, cv, FxDlTime, sx + 84, r0 + step, cw, rh, "Time", C.hot, 9.4f, [](double v) { return fmtF(v, "%.2f bt"); }, 0, !on);
    dx::valueBarCompact(a, t, cv, FxDlOffset, sx + 6, r0 + step * 2, cw, rh, "Offset", C.hot, 9.4f, f2, 0, !on);
    dx::valueBarCompact(a, t, cv, FxDlVol, sx + 84, r0 + step * 2, cw, rh, "Level", C.hot, 9.4f, f2, 0, !on);
    dx::valueBarCompact(a, t, cv, FxDlPan, sx + 6, r0 + step * 3, cw, rh, "Pan", C.hot, 9.4f, dx::fmtPanShort, 0, !on);
    dx::toggleTone(a, t, cv, FxDlDamp, sx + 84, r0 + step * 3, cw, rh, "Damping", false, C.hot, 9.4f);
    dx::valueBarCompact(a, t, cv, FxDlLowCut, sx + 6, r0 + step * 4, cw, rh, "Low", C.hot, 9.4f, fHz, 0, !on);
    dx::valueBarCompact(a, t, cv, FxDlHighCut, sx + 84, r0 + step * 4, cw, rh, "High", C.hot, 9.4f, fHz, 0, !on);
  }
  // Reverb.
  sx += 164;
  sub(sx, 160, "REVERB", C.led);
  {
    const float cw = 70;  // K-544: two columns a group gap apart
    const bool on = pi(st, FxRvOn, 0) != 0;
    dx::toggleTone(a, t, cv, FxRvOn, sx + 6, r0, cw, rh, "On", true, C.led, 9.6f);
    dx::valueBarCompact(a, t, cv, FxRvColor, sx + 84, r0, cw, rh, "Colour", C.led, 9.4f, f1, 0, !on);
    dx::valueBarCompact(a, t, cv, FxRvLowCut, sx + 6, r0 + step, cw, rh, "Low", C.led, 9.4f, fHz, 0, !on);
    dx::valueBarCompact(a, t, cv, FxRvHighCut, sx + 84, r0 + step, cw, rh, "High", C.led, 9.4f, fHz, 0, !on);
    dx::valueBarCompact(a, t, cv, FxRvPredelay, sx + 6, r0 + step * 2, cw, rh, "Pre", C.led, 9.4f, fSec, 0, !on);
    dx::valueBarCompact(a, t, cv, FxRvRoom, sx + 84, r0 + step * 2, cw, rh, "Room", C.led, 9.4f, dx::fmtPct01, 0, !on);
    dx::valueBarCompact(a, t, cv, FxRvDiffusion, sx + 6, r0 + step * 3, cw, rh, "Diffuse", C.led, 9.4f, dx::fmtPct01, 0, !on);
    dx::valueBarCompact(a, t, cv, FxRvDecay, sx + 84, r0 + step * 3, cw, rh, "Decay", C.led, 9.4f, [](double v) { return fmtF(v, "%.1f s"); }, 0, !on);
    dx::valueBarCompact(a, t, cv, FxRvDamp, sx + 6, r0 + step * 4, cw, rh, "Damp", C.led, 9.4f, fHz, 0, !on);
    dx::valueBarCompact(a, t, cv, FxRvMix, sx + 84, r0 + step * 4, cw, rh, "Mix", C.led, 9.4f, f2, 0, !on);
  }
  // Compressor.
  sx += 164;
  sub(sx, 96, "COMPRESSOR", violet);
  dx::comboFieldCompact(a, t, cv, FxCompType, sx + 6, r0, 84, rh, nullptr, violet, 9.6f);
  dx::valueBarCompact(a, t, cv, FxCompAmount, sx + 6, r0 + step, 84, rh, "Amount", violet, 9.4f, dx::fmtPct01);
  dx::valueBarCompact(a, t, cv, FxCompLow, sx + 6, r0 + step * 2, 84, rh, "Low", violet, 9.4f, f2);
  dx::valueBarCompact(a, t, cv, FxCompMid, sx + 6, r0 + step * 3, 84, rh, "Mid", violet, 9.4f, f2);
  dx::valueBarCompact(a, t, cv, FxCompHigh, sx + 6, r0 + step * 4, 84, rh, "High", violet, 9.4f, f2);
  ImGui::PopID();
}

void advancedPage(App& a, const PluginTarget& t, const dusk::Canvas& cv, HmUi& u, float x, float y, float w, float h, ImU32 partCol) {
  const auto& C = cv.c;
  ImGui::PushID("advanced");
  const int p = u.part;
  dusk::subCard(cv, x, y, 250, h, partCol);
  dusk::caption(cv, x + 8, y + 7, 234, p == 0 ? "PART A · VOICE" : "PART B · VOICE");
  dx::knobCompact(a, t, cv, pf(p, PfPredelay), x + 62, y + 28, 30, "Predelay", 90, partCol, false, false, fSec);
  dx::knobCompact(a, t, cv, pf(p, PfRelMul), x + 188, y + 28, 30, "Poly release", 90, partCol, false, false, f2);
  dusk::caption(cv, x + 8, y + 98, 234, "ALL VOICES");
  dx::comboFieldCompact(a, t, cv, GmMono, x + 8, y + 116, 234, 22, "Mono", C.hot, 9.6f);
  dx::valueBarCompact(a, t, cv, GmVoices, x + 8, y + 142, 234, 22, "Voices", C.hot, 9.6f, fInt);
  dusk::subCard(cv, x + 258, y, w - 258, h);
  dusk::caption(cv, x + 266, y + 7, w - 274, "HOW HALFTONE WORKS");
  static const char* kLines[] = {
      "Each part plays up to 256 sine partials per voice; unison copies share them.",
      "The curves and images are saved in the project with the sound.",
      "Audio sources are analysed again when a project opens without its image.",
      "Envelope times are in seconds (tempo curves: beats at 120 BPM).",
      "Shaping curves run from the fundamental (left) to the highest partial."};
  ImGui::PushFont(nullptr, cv.font(10.0f));
  for (int i = 0; i < 5; ++i) cv.dl->AddText(cv.p(x + 266, y + 28 + i * 20.0f), C.textDim, kLines[i]);
  ImGui::PopFont();
  ImGui::PopID();
}

// The polyphony read-out's text.
std::string polyText(const PluginState& st, const HmUi& u) {
  const int uni = std::clamp(pi(st, pf(u.part, PfUniOrder), 1), 1, 9);
  char v[64];
  std::snprintf(v, sizeof v, "%d voices \xC2\xB7 %d x %d partials", std::clamp(pi(st, GmVoices, 12), 1, 16), uni, kHarm / uni);
  return v;
}
constexpr float kPartsW = 152 + 86 + 4 + 54;  // the two part buttons with their On switches
// The top bar's controls after its page tabs: the part buttons with their On switches, the polyphony read-out
// (rw wide; none when 0) and the meter, from design x0 (y 13, 26 tall). The bar places them from 404 with a 266 px
// read-out; the B2 header's row from 0 with a narrower one, or none in a narrow window.
void partControls(App& a, const PluginTarget& t, const dusk::Canvas& cv, const PluginState& st, HmUi& u, float x0, float rw) {
  const auto& C = cv.c;
  ImGui::PushID("parts");
  for (int k = 0; k < 2; ++k) {
    const float bx = x0 + k * 152.0f;
    ImGui::PushID(k);
    // K-544: the part button 82 px, a group gap (8 px) before its On | Off pair
    const bool partSelHit = dusk::button(cv, "##partSel", bx, 13, 82, 26, k == 0 ? "Edit part A" : "Edit part B", u.part == k,  k == 0 ? "Show part A's controls" : "Show part B's controls", 10.0f); gsf::live::item(("part[#option:" + std::to_string(k) + "]").c_str()); if (partSelHit)
      u.part = k, u.sel = -1;
    if (a11ytree::collecting()) {  // K-475 A8c: which part's controls show
      a11ytree::node(a11y::Role::Radio, i18n::tr(k == 0 ? "Edit part A" : "Edit part B"));
      if (u.part == k) a11ytree::states(a11y::state::Checked);
    }
    dx::toggleTone(a, t, cv, pf(k, PfEnabled), bx + 90, 13, 54, 26, "On", true, k == 0 ? C.hot : C.mod, 9.8f);
    ImGui::PopID();
  }
  ImGui::PopID();
  float mx = x0 + kPartsW + 8;
  if (rw > 0) {
    dusk::readout(cv, x0 + 312, 15, rw, 22, "Polyphony", polyText(st, u).c_str(), 0.0f, 0, false, C.text);
    mx = x0 + 312 + rw + 8;
  }
  dusk::meterBar(cv, mx, 13, 14, 26, dusk::tapPeakDb(t.tap(a)));
}
const char* const kPageNames[4] = {"Curves", "Image", "Effects", "Advanced"};
const char* const kPageHints[4] = {"Articulators (envelopes, LFOs, mappings) and shaping curves", "The image layer: resynthesized audio or a picture",
                                   "Drive, chorus, delay, reverb and compressor", "Predelay, poly release, mono and voices"};
constexpr float kHdrReadoutW = 230;
// B2: the top bar's controls on the plugin header row, its pages in the header's strip. In a window too narrow for
// them beside the page tabs the read-out is left out (its text is then in the header's menu).
pui::HeaderParts harmorHeader(App&, const PluginTarget&) {
  pui::HeaderParts p;
  p.pages.assign(kPageNames, kPageNames + 4);
  p.pageHints.assign(kPageHints, kPageHints + 4);
  const float s = hb2::rowScale(26.0f);
  const float rw = (312 + kHdrReadoutW + 8 + 14) * s <= hb2::stripRoom(p.pages) ? kHdrReadoutW : 0.0f;
  hb2::Row()
      .slot(0, rw > 0 ? 312 + rw + 8 + 14 : kPartsW + 8 + 14, 13, 26,
            [rw](App& a, const PluginTarget& t, const dusk::Canvas& cv) {
              const PluginState* sp = t.state(a.doc.song());
              if (sp) partControls(a, t, cv, *sp, ui(t), 0, rw);
            })
      .into(p);
  if (rw <= 0)
    p.menuItems = [](App& a, const PluginTarget& t) {
      const PluginState* sp = t.state(a.doc.song());
      if (!sp) return;
      ImGui::Separator();
      ImGui::TextDisabled("%s: %s", i18n::tr("Polyphony"), polyText(*sp, ui(t)).c_str());
    };
  return p;
}
const pui::HeaderPartsReg kHarmorHeader("gl.harmor", harmorHeader);

}  // namespace

void drawHarmor(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  ImGui::PushID("gl.harmor");
  // B2: under the plugin header the top bar is the header's (its pages in the strip, its controls on the row:
  // harmorHeader) and is left out; drawn alone (a device chain card) the editor keeps its bar.
  const bool hdr = pui::headerDrawn(t);
  hb2::trace(t, "gl.harmor", !hdr);
  const dusk::Canvas cv = dusk::begin(width, kW, kH, hdr ? 44.0f : 0.0f);
  const auto& C = cv.c;
  HmUi& u = ui(t);
  int& hdrPage = pui::editorPage(t);  // the header's page tabs (per person view state)
  if (hdr && hdrPage != u.hdrSeen && u.hdrSeen >= 0) u.page = std::clamp(hdrPage, 0, 3);
  PatchData d;
  parsePatch(st.data, d);
  const int p = u.part;
  const ImU32 partCol = p == 0 ? C.hot : C.mod;
  const ImU32 violet = theme::litRole(theme::role::kLfo[0]), rose = theme::litRole(theme::role::kLfo[7]);
  const double sr = a.engine.sampleRate() > 0 ? a.engine.sampleRate() : 48000.0;
  auto P = [&](int f) { return pf(p, f); };
  const ImU32 mark = icons::wordmark::markColour("gl.harmor");
  const ImU32 family = mark ? theme::lit(mark) : C.hot;

  // ===== Top bar: pages, part, polyphony, output (the header's under the plugin header).
  if (!hdr) {
    dusk::card(cv, 8, 8, 1004, 36);
    dusk::pageTabs(cv, "##pages", kPageNames, 4, &u.page, family, 13, 13, false, 0.0f, kPageHints);
    partControls(a, t, cv, st, u, 404, 266);
  }

  // ===== Row 1: partials and filters, image layer, X / Y / Z.
  dusk::card(cv, 8, 52, 552, 154, true);
  dusk::cardStripe(cv, 8, 52, 552, partCol);
  {
    char right[96];
    static const char* kFlt[] = {"Low pass", "Band pass", "Band stop", "High pass", "Soft LP", "Soft BP", "Soft BS", "Soft HP", "Hill LP", "Slope LP",
                                 "Blend LP", "Ripple LP", "Edge LP", "Leak LP", "Comb", "Band comb", "Flat BP", "Off", "Curve 1", "Curve 2"};
    std::snprintf(right, sizeof right, "F1 %s · Phaser %d%% · Unison %d", kFlt[std::clamp(pi(st, flt(p, 0, PfF1Type), 4), 0, 19)],
                  static_cast<int>(std::lround(pv(st, P(PfPhMix), 0) * 100)), std::clamp(pi(st, P(PfUniOrder), 1), 1, 9));
    dusk::caption(cv, 16, 59, 536, p == 0 ? "PART A · PARTIALS AND FILTERS" : "PART B · PARTIALS AND FILTERS", right, partCol);
  }
  {
    auto [s0, s1] = dusk::well(cv, 16, 74, 428, 124);
    const Spectrum& spec = spectrumOf(t, st, d, p, sr);
    drawSpectrum(a, cv, st, d, spec, p, s0, s1, partCol);
    dusk::graphDrag(a, t, "##specDrag", s0, s1, flt(p, 0, PfF1Cut), flt(p, 0, PfF1Res),
                    "Partials: drag sideways for filter 1's frequency, up or down for its resonance");
  }
  if (timbreThumb(a, cv, "##t1", d.part[static_cast<size_t>(p)].shapes[ShTimbre1], 452, 74, 100, 44, "Timbre 1", partCol))
    u.page = 0, u.target = kArts + ShTimbre1, u.sel = -1;
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Timbre 1"));  // K-475 A8c: opens it on the Curves page
  if (timbreThumb(a, cv, "##t2", d.part[static_cast<size_t>(p)].shapes[ShTimbre2], 452, 124, 100, 44, "Timbre 2", C.mod))
    u.page = 0, u.target = kArts + ShTimbre2, u.sel = -1;
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Timbre 2"));  // K-475 A8c
  dx::comboFieldCompact(a, t, cv, P(PfBlend), 452, 176, 100, 22, "Blend", partCol, 9.6f);

  dusk::card(cv, 568, 52, 262, 154);
  dusk::cardStripe(cv, 568, 52, 262, C.mod);
  {
    static const char* kLoop[] = {"One-shot", "Loop", "Ping-pong"};
    char right[48];
    std::snprintf(right, sizeof right, "%s · %.2fx", kLoop[std::clamp(pi(st, P(PfImgLoop), 1), 0, 2)],
                  static_cast<double>(pv(st, P(PfImgSpeed), 1) * std::pow(2.0f, pv(st, P(PfImgSpeedOct), 0))));
    dusk::caption(cv, 576, 59, 246, "IMAGE LAYER", right, C.mod);
    auto [i0, i1] = dusk::well(cv, 576, 74, 246, 96);
    const ImageData& im = d.part[static_cast<size_t>(p)].image;
    drawImage(cv, im, i0, i1, C.mod, pv(st, P(PfImgTime), 0), 120, 64);
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    if (im.gain.empty()) {
      const char* msg = im.source.empty() ? "No image loaded" : "Analysed from its source";
      const ImVec2 ts = ui::TextSizeExact(msg);
      cv.dl->AddText(ImVec2((i0.x + i1.x - ts.x) * 0.5f, (i0.y + i1.y - ts.y) * 0.5f), C.textDim, msg);
    } else {
      theme::textEllipsis(cv.dl, ImGui::GetFont(), cv.font(9.0f), ImVec2(i0.x + cv.d(6.0f), i0.y + cv.d(3.0f)), i1.x - i0.x - cv.d(12.0f), C.textDim,
                          std::filesystem::path(im.source).filename().string().c_str());
    }
    ImGui::PopFont();
    ImGui::SetCursorScreenPos(i0);
    if (ImGui::InvisibleButton("##imgOpen", ImVec2(i1.x - i0.x, i1.y - i0.y))) u.page = 1;
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Image layer"));  // K-475 A8c: opens the Image page
    if (ImGui::IsItemHovered()) a.setHint("Image layer   (click to open the Image page: load audio or a picture)");
    ImGui::PushID("imgTop");
    dx::valueBarCompact(a, t, cv, P(PfImgGainMix), 576, 176, 246, 22, "Image mix", C.mod, 9.6f, dx::fmtPct01);
    ImGui::PopID();
  }

  dusk::card(cv, 838, 52, 174, 154);
  dusk::cardStripe(cv, 838, 52, 174, violet);
  {
    char right[32];
    std::snprintf(right, sizeof right, "%d%% · %d%%", static_cast<int>(std::lround(pv(st, GmModX, 0.5f) * 100)),
                  static_cast<int>(std::lround(pv(st, GmModY, 0.5f) * 100)));
    dusk::caption(cv, 846, 59, 158, "MOD X / Y / Z", right, violet);
    auto [x0, x1] = dusk::well(cv, 846, 74, 122, 92);
    const float mx = pv(st, GmModX, 0.5f), my = pv(st, GmModY, 0.5f);
    const ImVec2 c(x0.x + cv.d(6.0f) + mx * (x1.x - x0.x - cv.d(12.0f)), x1.y - cv.d(6.0f) - my * (x1.y - x0.y - cv.d(12.0f)));
    for (int i = 1; i < 4; ++i) {
      const float gx = x0.x + (x1.x - x0.x) * i / 4.0f, gy = x0.y + (x1.y - x0.y) * i / 4.0f;
      cv.dl->AddLine(ImVec2(gx, x0.y + 2), ImVec2(gx, x1.y - 2), C.gridSub, 1.0f);
      cv.dl->AddLine(ImVec2(x0.x + 2, gy), ImVec2(x1.x - 2, gy), C.gridSub, 1.0f);
    }
    dusk::dashedLine(cv.dl, ImVec2(c.x, x0.y + 3), ImVec2(c.x, x1.y - 3), theme::withAlpha(violet, 0.6f), cv.d(3.0f), cv.d(3.0f));
    dusk::dashedLine(cv.dl, ImVec2(x0.x + 3, c.y), ImVec2(x1.x - 3, c.y), theme::withAlpha(violet, 0.6f), cv.d(3.0f), cv.d(3.0f));
    dusk::glowDot(cv.dl, c, cv.d(4.0f), violet, C.dark);
    {  // K-538: the drag travels the dot's own span (inset 6 px), so the dot keeps pace with the pointer
      const ImVec2 i0(x0.x + cv.d(6.0f), x0.y + cv.d(6.0f)), i1(x1.x - cv.d(6.0f), x1.y - cv.d(6.0f));
      dusk::graphDrag(a, t, "##xyDrag", i0, i1, GmModX, GmModY, "Mod X / Y: drag to move both");
      if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Modulation X / Y"), right);  // K-475 A8c: the pad (X and Y are knobs too)
      pui::DevPoints dp;
      dp.x0 = i0.x, dp.y0 = i0.y, dp.x1 = i1.x, dp.y1 = i1.y, dp.pts.assign(1, {mx, my, 0.0}), dp.at.assign(1, c), dp.drag = ImGui::IsItemActive() ? 0 : -1;
      pui::devPointsSet("harmor.xy", dp);
    }
    dx::vFader(a, t, cv, GmModZ, 988, 76, 62, "Z", 30, violet, true, dx::fmtPct01);
    dx::valueBarCompact(a, t, cv, GmPartMix, 846, 176, 158, 22, "Part A / B", violet, 9.6f, [](double v) {
      return fmtF(std::round((1 - v) * 100), "%.0f") + " / " + fmtF(std::round(v * 100), "%.0f");
    });
  }

  // ===== Row 2: the edited part.
  ImGui::PushID(p);
  // Timbre, sub and levels.
  dusk::card(cv, 8, 214, 244, 244);
  dusk::cardStripe(cv, 8, 214, 244, partCol);
  dusk::caption(cv, 16, 221, 228, "TIMBRE · SUB · LEVELS");
  {
    const float cw = 57.0f, x0 = 16.0f + cw * 0.5f;
    dx::knobCompact(a, t, cv, P(PfPhase), x0, 238, 28, "Phase", cw, partCol, false, false, f2);
    dx::knobCompact(a, t, cv, P(PfPhaseRand), x0 + cw, 238, 28, "Random", cw, partCol, false, false, f2);
    dx::knobCompact(a, t, cv, P(PfTimbreMix), x0 + cw * 2, 238, 28, "Mix", cw, partCol, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, P(PfAutoGain), x0 + cw * 3, 238, 28, "Auto gain", cw, partCol, false, false, dx::fmtPct01);
    const int fad[8] = {P(PfSub1), P(PfSub3), P(PfSub4), P(PfProtect), P(PfClip), P(PfFxMix), P(PfVolume), P(PfEnvVolume)};
    static const char* kFad[8] = {"S1", "S3", "S4", "Prot", "Clip", "FX", "Vol", "Env"};
    const ImU32 fc[8] = {C.mod, C.mod, C.mod, C.led, C.led, violet, partCol, partCol};
    const float fw = 228.0f / 8.0f;
    for (int i = 0; i < 8; ++i) dx::vFader(a, t, cv, fad[i], 16 + fw * (i + 0.5f), 300, 66, kFad[i], fw, fc[i], true, f1);
    dx::comboFieldCompact(a, t, cv, P(PfSubMode), 16, 400, 110, 20, "Sub", C.mod, 9.6f);
    dx::comboFieldCompact(a, t, cv, P(PfClipMode), 132, 400, 112, 20, "Clip", C.led, 9.6f);
    // K-542: three short independent switches as worded switch faces (their names were cut beside pairs), a group gap apart
    dx::toggleTone(a, t, cv, P(PfVelAttTime), 16, 428, 70, 20, "Vel attack", false, partCol, 9.2f);
    dx::toggleTone(a, t, cv, P(PfVelAttLen), 94, 428, 70, 20, "Vel scale", false, partCol, 9.2f);
    dx::toggleTone(a, t, cv, P(PfVelRelLen), 172, 428, 72, 20, "Vel release", false, partCol, 9.2f);
  }
  // Blur, tremolo, prism and harmonizer.
  dusk::card(cv, 258, 214, 228, 244);
  dusk::cardStripe(cv, 258, 214, 228, violet);
  {
    char right[24];
    std::snprintf(right, sizeof right, "Blur %.1f", static_cast<double>(pv(st, P(PfHBlur), 1)));
    dusk::caption(cv, 266, 221, 212, "BLUR · TREMOLO · PRISM", right, violet);
    const float cw = 42.4f, x0 = 266.0f + cw * 0.5f;
    dx::knobCompact(a, t, cv, P(PfBlurMix), x0, 238, 24, "Blur", cw, violet, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, P(PfTBlurAtt), x0 + cw, 238, 24, "T att", cw, violet, false, false, fSec);
    dx::knobCompact(a, t, cv, P(PfTBlurDec), x0 + cw * 2, 238, 24, "T dec", cw, violet, false, false, fSec);
    dx::knobCompact(a, t, cv, P(PfHBlur), x0 + cw * 3, 238, 24, "H blur", cw, violet, false, false, f1);
    dx::knobCompact(a, t, cv, P(PfPrism), x0 + cw * 4, 238, 24, "Prism", cw, C.hot, false, false, f2);
    dx::knobCompact(a, t, cv, P(PfHBlurLo), x0, 294, 24, "Low", cw, violet, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, P(PfHBlurHi), x0 + cw, 294, 24, "High", cw, violet, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, P(PfTremolo), x0 + cw * 2, 294, 24, "Trem", cw, C.hot, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, P(PfTremHz), x0 + cw * 3, 294, 24, "Speed", cw, C.hot, false, false,
                    [](double v) { return v >= 10.0 ? fmtF(v, "%.0fHz") : fmtF(v, "%.1fHz"); });
    dx::knobCompact(a, t, cv, P(PfTremGap), x0 + cw * 4, 294, 24, "Gap", cw, C.hot, false, false, dx::fmtPct01);
    dusk::caption(cv, 266, 350, 212, "HARMONIZER");
    dx::knobCompact(a, t, cv, P(PfHzMix), x0, 364, 24, "Mix", cw, C.led, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, P(PfHzWidth), x0 + cw, 364, 24, "Width", cw, C.led, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, P(PfHzStrength), x0 + cw * 2, 364, 24, "Str", cw, C.led, false, false, dx::fmtPct01);
    dx::toggleTone(a, t, cv, P(PfPrismMul), 396, 368, 82, 20, "Prism mult", false, C.hot, 9.2f);  // K-542: a worded switch face (cut beside a pair)
    dx::valueBarCompact(a, t, cv, P(PfHzShift), 266, 414, 104, 18, "Shift", C.led, 9.2f, fInt);
    dx::valueBarCompact(a, t, cv, P(PfHzShiftStep), 374, 414, 104, 18, "Shift step", C.led, 9.2f, fInt);
    dx::valueBarCompact(a, t, cv, P(PfHzGap), 266, 436, 104, 18, "Gap", C.led, 9.2f, fInt);
    dx::valueBarCompact(a, t, cv, P(PfHzGapStep), 374, 436, 104, 18, "Gap step", C.led, 9.2f, fInt);
  }
  // Pitch and unison.
  dusk::card(cv, 492, 214, 204, 244);
  dusk::cardStripe(cv, 492, 214, 204, C.mod);
  {
    static const char* kUni[] = {"Spread", "Smeared", "Even", "Random", "Hz"};
    char right[32];
    std::snprintf(right, sizeof right, "Unison %d · %s", std::clamp(pi(st, P(PfUniOrder), 1), 1, 9), kUni[std::clamp(pi(st, P(PfUniType), 0), 0, 4)]);
    dusk::caption(cv, 500, 221, 188, "PITCH · UNISON", right, C.mod);
    dx::valueBarCompact(a, t, cv, P(PfFreqMul), 500, 236, 92, 20, "Freq x", C.mod, 9.4f, fInt);
    dx::valueBarCompact(a, t, cv, P(PfFreqDiv), 596, 236, 92, 20, "Freq /", C.mod, 9.4f, fInt);
    dx::valueBarCompact(a, t, cv, P(PfDetMul), 500, 260, 92, 20, "Detune x", C.mod, 9.4f, fInt);
    dx::valueBarCompact(a, t, cv, P(PfDetDiv), 596, 260, 92, 20, "Detune /", C.mod, 9.4f, fInt);
    const float cw = 47.0f, x0 = 500.0f + cw * 0.5f;
    dx::knobCompact(a, t, cv, P(PfPitchArt), x0, 288, 24, "Env rng", cw, C.mod, false, false, fCt);
    dx::knobCompact(a, t, cv, P(PfVibrato), x0 + cw, 288, 24, "Vibrato", cw, C.mod, false, false, fCt);
    dx::knobCompact(a, t, cv, P(PfVibHz), x0 + cw * 2, 288, 24, "Vib spd", cw, C.mod, false, false,
                    [](double v) { return fmtF(v, "%.1fHz"); });
    dx::knobCompact(a, t, cv, P(PfPortaTime), x0 + cw * 3, 288, 24, "Glide", cw, C.hot, false, false, fSec);
    // K-544: the limit field, then the two independent switch faces, a group gap apart
    dx::valueBarCompact(a, t, cv, P(PfPortaLimit), 500, 344, 84, 20, "Limit", C.hot, 9.2f, fCt);
    dx::toggleTone(a, t, cv, P(PfPortaLog), 592, 344, 44, 20, "Curved", false, C.hot, 9.2f);
    dx::toggleTone(a, t, cv, P(PfPortaVar), 644, 344, 44, 20, "Variable", false, C.hot, 9.2f);
    dusk::caption(cv, 500, 372, 188, "UNISON");
    dx::valueBarCompact(a, t, cv, P(PfUniOrder), 500, 388, 96, 20, "Unison", C.mod, 9.4f, fInt);
    dx::comboFieldCompact(a, t, cv, P(PfUniType), 500, 412, 96, 20, nullptr, C.mod, 9.6f);
    dx::toggleTone(a, t, cv, P(PfUniAlt), 500, 436, 96, 18, "Alternate", true, C.mod, 9.2f);
    dx::vFader(a, t, cv, P(PfUniPan), 618, 386, 38, "Pan", 30, C.mod, true, f1);
    dx::vFader(a, t, cv, P(PfUniPitch), 648, 386, 38, "Pitch", 30, C.mod, true, fInt);
    dx::vFader(a, t, cv, P(PfUniPhase), 678, 386, 38, "Phase", 30, C.mod, true, f1);
  }
  // Filters, pluck and phaser.
  dusk::card(cv, 702, 214, 310, 244);
  dusk::cardStripe(cv, 702, 214, 310, C.led);
  {
    char right[32];
    std::snprintf(right, sizeof right, "F1 / F2 mix %+d%%", static_cast<int>(std::lround(pv(st, P(PfFMix), 1) * 100)));
    dusk::caption(cv, 710, 221, 294, "FILTERS · PLUCK · PHASER", right, C.led);
    static const char* kF[2] = {"F1", "F2"};
    dusk::pageTabs(cv, "##fltView", kF, 2, &u.filter, C.led, 710, 236, true, 64.0f);
    const int f = u.filter;
    auto F = [&](int field) { return flt(p, f, field); };
    ImGui::PushID(100 + f);
    dx::comboFieldCompact(a, t, cv, F(PfF1Type), 782, 236, 110, 22, nullptr, C.led, 9.6f);  // K-544: a group gap after the F1 | F2 tabs
    dx::comboFieldCompact(a, t, cv, F(PfF1ResType), 896, 236, 108, 22, nullptr, rose, 9.6f);
    const float cw = 58.8f, x0 = 710.0f + cw * 0.5f;
    dx::knobCompact(a, t, cv, F(PfF1Cut), x0, 264, 26, "Freq", cw, C.led, true, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, F(PfF1Width), x0 + cw, 264, 26, "Width", cw, C.led, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, F(PfF1Env), x0 + cw * 2, 264, 26, "Env", cw, C.led, false, false, dx::fmtBipPct);
    dx::knobCompact(a, t, cv, F(PfF1Res), x0 + cw * 3, 264, 26, "Reso", cw, rose, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, F(PfF1ResWidth), x0 + cw * 4, 264, 26, "R width", cw, rose, false, false, dx::fmtPct01);
    dx::valueBarCompact(a, t, cv, F(PfF1Key), 710, 322, 96, 20, "Key", C.led, 9.4f, f2);
    dx::valueBarCompact(a, t, cv, F(PfF1ResOfs), 810, 322, 96, 20, "R offset", rose, 9.4f, fCt);
    dx::valueBarCompact(a, t, cv, F(PfF1Osc), 910, 322, 94, 20, "Self-osc", rose, 9.4f, dx::fmtPct01);
    dx::toggleTone(a, t, cv, F(PfF1Adapt), 710, 346, 94, 20, "Adapt env", false, C.led, 9.2f);  // K-544: a group gap apart; K-542: both worded ("Adapt reso" has no room for a pair)
    dx::toggleTone(a, t, cv, F(PfF1ResAdapt), 812, 346, 94, 20, "Adapt reso", true, rose, 9.2f);
    ImGui::PopID();
    dx::valueBarCompact(a, t, cv, P(PfFMix), 910, 346, 94, 20, "F1 / F2", C.led, 9.4f, dx::fmtBipPct);
    static const char* kSc[3] = {"Oct", "Hz", "Wide"};
    // K-544: box | 8 | switch | 8 | field
    dx::comboFieldCompact(a, t, cv, P(PfPhType), 710, 374, 104, 20, nullptr, violet, 9.6f);
    dx::segSwitchTone(a, t, cv, P(PfPhScale), 822, 374, 104, 20, kSc, 3, violet, 9.4f);
    dx::valueBarCompact(a, t, cv, FxEqMix, 934, 374, 70, 20, "EQ", C.hot, 9.4f, dx::fmtPct01);
    const float pw = 49.0f, px0 = 710.0f + pw * 0.5f;
    dx::knobCompact(a, t, cv, P(PfPluck), px0, 400, 22, "Pluck", pw, C.hot, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, P(PfPhMix), px0 + pw, 400, 22, "Phaser", pw, violet, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, P(PfPhWidth), px0 + pw * 2, 400, 22, "Width", pw, violet, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, P(PfPhOfs), px0 + pw * 3, 400, 22, "Offset", pw, violet, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, P(PfPhMotion), px0 + pw * 4, 400, 22, "Motion", pw, violet, false, false, [](double v) { return fmtF(v, "%+.1f"); });
    dx::knobCompact(a, t, cv, P(PfPhKey), px0 + pw * 5, 400, 22, "Key", pw, violet, false, false, f2);
  }
  ImGui::PopID();

  // ===== Row 3: global and the page panel.
  dusk::card(cv, 8, 466, 300, 182);
  dusk::cardStripe(cv, 8, 466, 300, C.hot);
  {
    static const char* kMono[] = {"Poly", "Mono, cut same", "Mono, cut all", "Mono, release all"};
    char right[40];
    std::snprintf(right, sizeof right, "%s", kMono[std::clamp(pi(st, GmMono, 0), 0, 3)]);
    dusk::caption(cv, 16, 473, 284, "GLOBAL · STRUM · OUTPUT", right, C.hot);
    ImGui::PushID("global");
    // K-542: three short independent switches as worded switch faces (cut beside pairs), a group gap apart
    dx::toggleTone(a, t, cv, GmLegato, 16, 490, 60, 20, "Legato", false, C.hot, 9.2f);
    dx::toggleTone(a, t, cv, GmPorta, 84, 490, 60, 20, "Glide", false, C.hot, 9.2f);
    dx::toggleTone(a, t, cv, GmVelPorta, 152, 490, 60, 20, "Vel glide", false, C.hot, 9.2f);
    const float cw = 65.3f, x0 = 16.0f + cw * 0.5f;
    dx::knobCompact(a, t, cv, GmLegatoLimit, x0, 516, 24, "Limit", cw, C.hot, false, false, fCt);
    dx::knobCompact(a, t, cv, GmStrumTime, x0 + cw, 516, 24, "Strum", cw, C.mod, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, GmStrumTension, x0 + cw * 2, 516, 24, "Tension", cw, C.mod, false, false, f2);
    // K-544: two columns a group gap apart (a switch beside a field needs it)
    dx::comboFieldCompact(a, t, cv, GmStrumMode, 16, 572, 94, 20, "Strum", C.mod, 9.4f);
    dx::comboFieldCompact(a, t, cv, GmMono, 118, 572, 94, 20, "Mono", C.hot, 9.4f);
    dx::toggleTone(a, t, cv, GmVelVol, 16, 596, 94, 20, "Vel volume", false, C.led, 9.2f);  // K-542: a worded switch face
    dx::valueBarCompact(a, t, cv, GmLfoAmt, 118, 596, 94, 20, "LFO", violet, 9.4f, dx::fmtBipPct);
    dx::valueBarCompact(a, t, cv, GmVoices, 16, 620, 196, 20, "Voices", C.hot, 9.4f, fInt);
    dx::vFader(a, t, cv, GmVolume, 232, 490, 112, "Main", 28, C.hot, true, f2);
    dx::vFader(a, t, cv, GmPostVolume, 260, 490, 112, "Post", 28, C.led, true, f2);
    dx::vFader(a, t, cv, GmPitch, 288, 490, 112, "Pitch", 28, C.mod, true, [](double v) { return fmtF(v / 100.0, "%+.0fst"); });
    ImGui::PopID();
  }
  dusk::card(cv, 316, 466, 696, 182);
  dusk::cardStripe(cv, 316, 466, 696, family);
  switch (u.page) {
    case 0: curvesPage(a, t, st, d, cv, u, 324, 474, 680, 166, partCol); break;
    case 1: imagePage(a, t, st, d, cv, u, 324, 474, 166, partCol); break;
    case 2: effectsPage(a, t, st, cv, 324, 474, 166); break;
    default: advancedPage(a, t, cv, u, 324, 474, 680, 166, partCol); break;
  }
  hdrPage = u.hdrSeen = u.page;  // the page shown, for the header's tabs on the next frame
  dusk::end(cv);
  ImGui::PopID();
}

bool loadHarmorAudio(App& a, const PluginTarget& t, const std::string& path) {
  return resynthesize(a, t, path, ui(t).part);  // the part shown in the editor, as its LOAD AUDIO
}

}  // namespace gl::packs::models
