// Gridline — Alloy (gl.alloy) editor, 1020 x 648 design px (approved layout, option A):
//   top bar   quality, declick, alternate decay, master volume, the partial count and the seeds, output
//   row 1     the note's partials at the strike, after 0.4 s and after 1.4 s (the engine's own seeded
//             timbre maths for a middle C, mapping curves at rest); the X / Y pad, magic dust, coarse,
//             fine, harmonic comb, the 3-band mix EQ response and the patch notes
//   row 2     timbre (seeds, richness, pre-decay, decay, release, fullness, morph); unison and the
//             filter with the portamento and key options; the articulator and timbre EQ curve editor
//             with the articulator's envelope and LFO knobs
//   row 3     chorus, delay and reverb; the 3-band mix EQ bands and the velocity / EQ options
// Every control is the parameter's own (drag, double-click reset, right-click menu, undo, sync).
// Curves go through setPluginState as one undo step (merged while dragging).
#include "../../app/LayoutAudit.h"
#include <cstdint>
#include <map>
#include "../../core/PluginInfo.h"
#include "../../engine/Dsp.h"
#include "../synths/synths_dusk_ui.h"
#include "metal.h"
#include "models_dusk.h"
#include "../spacefx/hb2_row.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::models::metal {

namespace {

namespace dx = synths::duskx;
constexpr float kW = 1020, kH = 648;

struct AlUi {
  int target = AaVolume;  // 0..12 articulators, 13..16 timbre EQ curves
  int part = 0;           // 0 envelope, 1 LFO, 2..5 key / velocity / X / Y maps
  int sel = -1;
};
AlUi& uiOf(const PluginTarget& t) {
  static std::map<uint64_t, AlUi> m;
  return m[t.key()];
}

float pv(const PluginState& st, int k, float def) {
  return k >= 0 && static_cast<size_t>(k) < st.params.size() ? st.params[static_cast<size_t>(k)] : def;
}
int pi(const PluginState& st, int k, int def) { return static_cast<int>(std::lround(pv(st, k, static_cast<float>(def)))); }
std::string fmtF(double v, const char* f) { return duskFmt(v, f); }

void commit(App& a, const PluginTarget& t, const PluginState& st, const AlloyData& d, const char* label) {
  PluginState ns = st;
  ns.data = serializeAlloy(d);
  if (!(ns == st)) setPluginState(a, t, ns, label, (t.key() * 1099511628211ull) ^ 0x416C6C6Full);
}

// ------------------------------------------------------------------ formatters (stored units → shown values)
std::string fPct(double v, double full) { return fmtF(100.0 * v / full, "%.0f%%"); }
std::string fBip128(double v) { return fmtF(100.0 * v / 128.0, "%+.0f%%"); }
std::string fMix128(double v) { return fmtF(100.0 * (v + 128.0) / 256.0, "%.0f%%"); }  // -128..128 → 0..100 %
// Decay / release time law of the engine: 50 ms .. 20 s over the knob.
double decayMsOf(double d) { return (std::pow(21.0, std::clamp(d, 0.0, 1.0)) - 1.0) * 997.5 + 50.0; }
std::string fMs(double ms) { return ms >= 1000.0 ? fmtF(ms / 1000.0, "%.2f s") : fmtF(ms, "%.0f ms"); }
std::string fDecay(double v) { return v >= 10000.0 ? std::string("Hold") : fMs(decayMsOf(v / 10000.0)); }
std::string fRelease(double v) { return fMs(decayMsOf(v / 10000.0)); }
double eqHz(double v) { return 20.0 * std::pow(1000.0, std::clamp(v / 65536.0, 0.0, 1.0)); }
std::string fHz(double hz) { return hz >= 1000.0 ? fmtF(hz / 1000.0, "%.2f kHz") : fmtF(hz, "%.0f Hz"); }
std::string fEqHz(double v) { return fHz(eqHz(v)); }
std::string fEqW(double v) { return fmtF(0.1 + 4.0 * std::clamp(v / 65536.0, 0.0, 1.0), "%.2f oct"); }
std::string fEqDb(double v) { return fmtF(v / 100.0, "%+.1f dB"); }
std::string fScale(double v) { return fmtF(v / 128.0, "%.2fx"); }
// Filter cutoff in Hz for the chosen type (the engine's law; band types top out lower).
double cutoffHz(double v, int type) {
  const double c = std::clamp(v / 256.0, 0.0, 1.0), e = c > 0 ? std::pow(1501.0, c) - 1.0 : 0.0;
  const bool band = type == 1 || type == 2;
  const double fn = band ? std::min(e * 0.0003999333333333333, 1.0001) : type == 3 ? std::min(e * 0.0003999333333333333, 0.6001) : e * 0.0006646666666666667;
  return (fn + (band || type == 3 ? 0.0001 : 0.003)) * 22050.0;
}

// ------------------------------------------------------------------ spectrum preview
// The engine's seeded timbre (alloy_dsp.cpp buildTimbre) for a middle C with the mapping curves at
// rest: candidate levels from the two seeds and morph, the fullness tilt, the comb, the forced /
// impulse / decay timbre EQs, the strongest harmonics within the oscillator budget, then each one's
// pre-decay and decay over time.
uint32_t hashU(uint32_t a, uint32_t b) {
  uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u;
  h ^= h >> 15;
  h *= 0x2C1B3C6Du;
  h ^= h >> 12;
  h *= 0x297A2D39u;
  h ^= h >> 15;
  return h;
}
float hashF(uint32_t a, uint32_t b) { return static_cast<float>(hashU(a, b) >> 8) / 16777216.0f; }

struct Snap {
  std::vector<float> params;
  std::string data;
  std::vector<int> k;                  // harmonic numbers kept
  std::vector<float> l0, l1, l2;       // levels at 0, 0.4 s and 1.4 s
  int candidates = 0;
  bool randomSeed = false;
};
const Snap& snapOf(const PluginTarget& t, const PluginState& st, const AlloyData& d) {
  static std::map<uint64_t, Snap> cache;
  Snap& s = cache[t.key()];
  if (!s.k.empty() && s.params == st.params && s.data == st.data) return s;
  s.params = st.params, s.data = st.data;
  s.k.clear(), s.l0.clear(), s.l1.clear(), s.l2.clear();
  auto eqUsed = [&](int e) { return !d.eq[static_cast<size_t>(e)].pts.empty(); };
  auto eqAt = [&](int e, double x) {
    const hm::Curve& c = d.eq[static_cast<size_t>(e)];
    return static_cast<float>(hm::curveAt(c, std::max(1e-9, hm::curveLength(c)) * std::clamp(x, 0.0, 1.0)));
  };
  const int richness = std::clamp(pi(st, AlRichness, 9), 1, 11);
  const int harmonics = std::min(32768, 1 << (richness + 4));
  const double note = 60.0 + pv(st, AlCoarse, 0) + pv(st, AlFine, 0) / 100.0;
  const double f0 = dsp::noteToHz(note);
  const int nyqH = std::max(1, static_cast<int>(44100.0 * 0.45 / std::max(1.0, f0)));
  const int K = std::min({harmonics, nyqH, 4096});
  const int s1 = pi(st, AlSeed1, 1), s2 = pi(st, AlSeed2, 0);
  s.randomSeed = s1 <= 0 || s2 <= 0;
  uint32_t seed1 = s1 > 0 ? hashU(static_cast<uint32_t>(s1) + 19u, 499u) : hashU(1u, 77u);
  if (pi(st, AlKeySeed, 0)) seed1 = hashU(60u + static_cast<uint32_t>(std::max(0, s1)) + 20u, 173u);
  const uint32_t seed2 = s2 > 0 ? hashU(static_cast<uint32_t>(s2) + 19u, 499u) : hashU(21u, 307u);
  const float morph = std::clamp(pv(st, AlMorph, 300) / 1000.0f, 0.0f, 1.0f);
  const float full = std::clamp(pv(st, AlFullness, 0) / 1000.0f, -1.0f, 1.0f);
  const float tilt = -1.6f + 1.25f * full;
  const float preAmt = std::clamp(pv(st, AlPreDecay, 100) / 1000.0f, 0.0f, 1.0f);
  const double decayK = pv(st, AlDecay, 4000) >= 10000.0f ? -1.0 : pv(st, AlDecay, 4000) / 10000.0;
  const int comb = pi(st, AlComb, 0);
  const bool alt = pi(st, AlAltDecay, 0) != 0;
  std::vector<float> cand;
  std::vector<int> candK;
  cand.reserve(static_cast<size_t>(K));
  candK.reserve(static_cast<size_t>(K));
  for (int k = 1; k <= K; ++k) {
    if (comb >= 1 && comb <= 4 && k % (comb + 1) == 0) continue;
    if (comb >= 5 && comb <= 7 && k > 1 && k % (comb - 2) != 0) continue;
    const uint32_t hk = static_cast<uint32_t>(k);
    const float r1 = hashF(seed1, hk), r2 = hashF(seed2, hk);
    const float t1 = r1 * r1 * r1 * r1, t2 = r2 * r2 * r2 * r2;
    float lvl = (t1 * (1 - morph) + t2 * morph) * std::pow(static_cast<float>(k), tilt);
    if (k <= 2) lvl = std::max(lvl, 0.35f * std::pow(static_cast<float>(k), tilt));
    const double ex = std::clamp(std::log2(static_cast<double>(k)) / 15.0, 0.0, 1.0);
    if (eqUsed(AeForced)) lvl = std::max(lvl, eqAt(AeForced, ex) * std::pow(static_cast<float>(k), tilt));
    if (eqUsed(AeImpulse)) lvl *= std::pow(4.0f, (eqAt(AeImpulse, ex) - 0.5f) * 2.0f);
    cand.push_back(lvl);
    candK.push_back(k);
  }
  s.candidates = static_cast<int>(cand.size());
  const int uni = std::clamp(pi(st, AlUniOrder, 1), 1, 9);
  const int budget = std::max(8, 320 / uni);
  std::vector<int> order(cand.size());
  for (size_t i = 0; i < order.size(); ++i) order[i] = static_cast<int>(i);
  int n = static_cast<int>(cand.size());
  if (n > budget) {
    std::nth_element(order.begin(), order.begin() + budget, order.end(), [&](int x, int y) { return cand[static_cast<size_t>(x)] > cand[static_cast<size_t>(y)]; });
    n = budget;
  }
  float sum2 = 0;
  for (int i = 0; i < n; ++i) sum2 += cand[static_cast<size_t>(order[static_cast<size_t>(i)])] * cand[static_cast<size_t>(order[static_cast<size_t>(i)])];
  const float norm = sum2 > 1e-18f ? 1.0f / std::sqrt(sum2) : 0.0f;
  for (int i = 0; i < n; ++i) {
    const int c = order[static_cast<size_t>(i)];
    const int k = candK[static_cast<size_t>(c)];
    const double ex = std::clamp(std::log2(static_cast<double>(k)) / 15.0, 0.0, 1.0);
    double tauMs = decayK < 0 ? 1e9 : decayMsOf(decayK);
    if (eqUsed(AeDecay)) tauMs *= std::pow(4.0, (eqAt(AeDecay, ex) - 0.5) * 2.0);
    tauMs /= 1.0 + (alt ? 0.05 : 0.18) * std::log2(static_cast<double>(k));
    const double lvl = cand[static_cast<size_t>(c)] * norm;
    const double a1 = lvl * (1 - preAmt), a2 = lvl * preAmt * 3.0;
    auto at = [&](double sec) {
      const double e1 = tauMs > 1e8 ? 1.0 : std::exp(-sec * 6.9 / (tauMs * 0.001));
      const double e2 = std::exp(-sec * 6.9 / (std::max(5.0, tauMs * 0.04) * 0.001));
      return static_cast<float>(a1 * e1 + a2 * e2);
    };
    s.k.push_back(k);
    s.l0.push_back(at(0.0));
    s.l1.push_back(at(0.4));
    s.l2.push_back(at(1.4));
  }
  return s;
}

void drawSpectrum(const dusk::Canvas& cv, const PluginState& st, const Snap& s, ImVec2 p0, ImVec2 p1) {
  const auto& C = cv.c;
  const ImU32 c1 = C.mod, c2 = theme::litRole(theme::role::kLfo[0]);
  const float x0 = p0.x + cv.d(30.0f), x1 = p1.x - cv.d(10.0f), y0 = p0.y + cv.d(22.0f), y1 = p1.y - cv.d(16.0f);
  constexpr double kTop = 3.0, kBot = -60.0, kMaxH = 512.0;
  auto fx = [&](double k) { return x0 + static_cast<float>(std::log2(std::clamp(k, 1.0, kMaxH)) / std::log2(kMaxH)) * (x1 - x0); };
  auto dy = [&](double db) { return y0 + static_cast<float>((kTop - std::clamp(db, kBot, kTop)) / (kTop - kBot)) * (y1 - y0); };
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  for (double db : {0.0, -20.0, -40.0}) {
    const float y = dy(db);
    dusk::dashedLine(cv.dl, ImVec2(x0, y), ImVec2(x1, y), db == 0.0 ? C.gridLine : C.gridSub, cv.d(2.0f), cv.d(3.0f));
    const std::string lb = fmtF(db, "%.0f");
    const ImVec2 ts = ui::TextSizeExact(lb.c_str());
    cv.dl->AddText(ImVec2(x0 - cv.d(5.0f) - ts.x, y - ts.y * 0.5f), C.textDim, lb.c_str());
  }
  for (int k = 1; k <= 512; k *= 2) {
    const float x = fx(k);
    cv.dl->AddLine(ImVec2(x, y0), ImVec2(x, y1), C.gridSub, 1.0f);
    const std::string lb = fmtF(k, "%.0ff");
    const ImVec2 ts = ui::TextSizeExact(lb.c_str());
    cv.dl->AddText(ImVec2(gl::clampSafe(x - ts.x * 0.5f, x0, x1 - ts.x), y1 + cv.d(3.0f)), C.textDim, lb.c_str());
  }
  ImGui::PopFont();
  float ref = 1e-9f;
  for (float v : s.l0) ref = std::max(ref, v);
  auto bar = [&](size_t i, const std::vector<float>& l, ImU32 col, float thick, float dxp) {
    const double db = 20.0 * std::log10(std::max(1e-9f, l[i] / ref));
    if (db <= kBot) return;
    const float x = fx(s.k[i]) + cv.d(dxp);
    cv.dl->AddLine(ImVec2(x, y1), ImVec2(x, dy(db)), col, cv.d(thick));
  };
  for (size_t i = 0; i < s.k.size(); ++i) {
    if (s.k[i] > kMaxH) continue;
    bar(i, s.l0, C.hot, 1.6f, 0.0f);
    bar(i, s.l1, c1, 1.6f, 0.0f);
    bar(i, s.l2, c2, 1.6f, 0.0f);
  }
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  float lx = p0.x + cv.d(8.0f);
  const float ly = p0.y + cv.d(5.0f);
  lx = dusk::legendItem(cv, ImVec2(lx, ly), C.hot, false, "Strike", C.textDim);
  lx = dusk::legendItem(cv, ImVec2(lx, ly), c1, false, "0.4 s", C.textDim);
  lx = dusk::legendItem(cv, ImVec2(lx, ly), c2, false, "1.4 s", C.textDim);
  char note[80];
  std::snprintf(note, sizeof note, "Middle C · %d of %d partials%s", static_cast<int>(s.k.size()), s.candidates,
                s.randomSeed ? " · seed 0 varies per note" : "");
  const ImVec2 ts = ui::TextSizeExact(note);
  if (lx + ts.x < p1.x - cv.d(8.0f)) cv.dl->AddText(ImVec2(p1.x - cv.d(8.0f) - ts.x, ly), C.textDim, note);
  ImGui::PopFont();
  (void)st;
}

// Response of the 3-band mix EQ (the engine's biquads at 44.1 kHz; a band at 0 dB is bypassed).
void drawMixEq(const dusk::Canvas& cv, const PluginState& st, ImVec2 p0, ImVec2 p1, ImU32 col) {
  const auto& C = cv.c;
  dsp::Biquad bq[3];
  bool on[3];
  for (int k = 0; k < 3; ++k) {
    const double hz = eqHz(pv(st, AlEqFreq1 + k, 0)), db = pv(st, AlEqLevel1 + k, 0) / 100.0;
    const double bw = 0.1 + 4.0 * std::clamp(pv(st, AlEqWidth1 + k, 17500) / 65536.0, 0.0, 1.0);
    const double q = 1.0 / (2.0 * std::sinh(std::log(2.0) / 2.0 * bw));
    const int type = pi(st, AlEqType1 + k, k);
    on[k] = std::fabs(db) > 0.01;
    bq[k].set(type == 0 ? dsp::Biquad::LowShelf : type == 2 ? dsp::Biquad::HighShelf : dsp::Biquad::Peak, 44100.0, hz, q, db);
  }
  const float x0 = p0.x + cv.d(6.0f), x1 = p1.x - cv.d(6.0f), y0 = p0.y + cv.d(18.0f), y1 = p1.y - cv.d(6.0f);
  auto fx = [&](double hz) { return x0 + static_cast<float>(std::log(hz / 20.0) / std::log(1000.0)) * (x1 - x0); };
  auto dy = [&](double db) { return (y0 + y1) * 0.5f - static_cast<float>(std::clamp(db, -18.0, 18.0) / 18.0) * (y1 - y0) * 0.5f; };
  dusk::dashedLine(cv.dl, ImVec2(x0, dy(0)), ImVec2(x1, dy(0)), C.gridLine, cv.d(2.0f), cv.d(3.0f));
  constexpr int N = 96;
  ImVec2 pts[N + 1];
  for (int i = 0; i <= N; ++i) {
    const double hz = 20.0 * std::pow(1000.0, static_cast<double>(i) / N);
    double m = 1.0;
    for (int k = 0; k < 3; ++k)
      if (on[k]) m *= bq[k].magnitude(hz, 44100.0);
    pts[i] = ImVec2(fx(hz), dy(20.0 * std::log10(std::max(1e-6, m))));
  }
  dusk::glowPoly(cv.dl, pts, N + 1, col, cv.d(1.5f), C.dark);
  for (int k = 0; k < 3; ++k) {
    const double hz = eqHz(pv(st, AlEqFreq1 + k, 0));
    double m = 1.0;
    for (int j = 0; j < 3; ++j)
      if (on[j]) m *= bq[j].magnitude(hz, 44100.0);
    const ImVec2 c(fx(hz), dy(20.0 * std::log10(std::max(1e-6, m))));
    cv.dl->AddCircleFilled(c, cv.d(3.2f), C.wellBg, 12);
    cv.dl->AddCircle(c, cv.d(3.2f), on[k] ? col : C.textFaint, 12, cv.d(1.4f));
  }
  ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
  cv.dl->AddText(ImVec2(p0.x + cv.d(6.0f), p0.y + cv.d(3.0f)), C.textDim, "Mix EQ");
  ImGui::PopFont();
}

// ------------------------------------------------------------------ articulator / timbre EQ editor
void curveCard(App& a, const PluginTarget& t, const PluginState& st, AlloyData& d, const dusk::Canvas& cv, AlUi& u, float x, float y, float w,
               ImU32 col) {
  const auto& C = cv.c;
  ImGui::PushID("curves");
  constexpr int total = AaCount + AeCount;
  const bool isEq = u.target >= AaCount;
  const char* tname = isEq ? kAlloyEqNames[u.target - AaCount] : kAlloyArtNames[u.target];
  const int drawn = u.target;
  audit::nextJoined();  // K-544: < [target] > is one stepper control
  if (dusk::button(cv, "##tgtPrev", x, y, 22, 22, "<", false, "Previous articulator or timbre EQ curve")) u.target = (u.target + total - 1) % total, u.sel = -1;
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Previous curve"));  // K-475 A8c (it reads "<")
  {
    const ImVec2 p0 = cv.p(x + 26, y), p1 = cv.p(x + 196, y + 22);
    ImGui::SetCursorScreenPos(p0);
    audit::nextJoined();
    if (ImGui::InvisibleButton("##tgtPick", ImVec2(p1.x - p0.x, p1.y - p0.y))) ImGui::OpenPopup("##tgtMenu");
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::ComboBox, i18n::tr("Curve"), tname);  // K-475 A8c: the curve being edited as its value
    const bool hov = ImGui::IsItemHovered();
    cv.dl->AddRectFilled(p0, p1, hov ? theme::mix(C.fieldBg, C.raisedTop, 0.25f) : C.fieldBg, cv.d(3.5f));
    cv.dl->AddRect(p0, p1, hov ? C.onBorder : C.fieldBorder, cv.d(3.5f), 0, 1.0f);
    ImGui::PushFont(nullptr, cv.font(10.0f));
    const float ty = theme::textTop(ImGui::GetFont(), cv.font(10.0f), p0.y, p1.y - p0.y);
    theme::textEllipsis(cv.dl, ImGui::GetFont(), cv.font(10.0f), ImVec2(p0.x + cv.d(7.0f), ty), p1.x - p0.x - cv.d(24.0f), col, tname);
    ImGui::PopFont();
    dusk::chevronDown(cv.dl, ImVec2(p1.x - cv.d(9.0f), (p0.y + p1.y) * 0.5f), cv.d(2.8f), C.textDim);
    if (hov) a.setHint("Choose the articulator or timbre EQ curve to edit");
    if (ImGui::BeginPopup("##tgtMenu")) {
      ImGui::TextDisabled("%s", "Articulators");
      for (int i = 0; i < AaCount; ++i) {
        ImGui::PushID(i);
        if (ImGui::Selectable(kAlloyArtNames[i], u.target == i)) u.target = i, u.sel = -1;
        ImGui::PopID();
      }
      ImGui::Separator();
      ImGui::TextDisabled("%s", "Timbre EQ");
      for (int i = 0; i < AeCount; ++i) {
        ImGui::PushID(1000 + i);
        if (ImGui::Selectable(kAlloyEqNames[i], u.target == AaCount + i)) u.target = AaCount + i, u.sel = -1;
        ImGui::PopID();
      }
      ImGui::EndPopup();
    }
  }
  if (dusk::button(cv, "##tgtNext", x + 200, y, 22, 22, ">", false, "Next articulator or timbre EQ curve")) u.target = (u.target + 1) % total, u.sel = -1;
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Next curve"));  // K-475 A8c (it reads ">")
  const int picked = u.target;  // K-587: the frame is drawn for one target throughout: a curve picked above shows from the next frame (it changed lists half way)
  u.target = drawn;
  const bool hasEnv = !isEq && u.target < kAlloyEnvArts;
  if (!isEq && !hasEnv && u.part < 2) u.part = 2;
  hm::Curve* c;
  float neutral;
  bool timeAxis = false;
  if (isEq) {
    c = &d.eq[static_cast<size_t>(u.target - AaCount)];
    neutral = alloyEqNeutral(u.target - AaCount);
  } else {
    AlloyArtData& A = d.arts[static_cast<size_t>(u.target)];
    neutral = A.bipolar ? 0.5f : 1.0f;
    if (u.part == 0) c = &A.env, timeAxis = true;
    else if (u.part == 1) c = &A.lfo;
    else c = &A.maps[static_cast<size_t>(u.part - 2)];
  }
  const bool envOrLfo = !isEq && u.part <= 1;
  if (envOrLfo) {
    const bool on = c->enabled;
    if (dusk::button(cv, "##curveOn", x + 230, y, 50, 22, on ? "On" : "Off", on, "Switch this envelope or LFO on or off")) {
      c->enabled = !on;
      commit(a, t, st, d, on ? "Disable curve" : "Enable curve");
    }
    if (a11ytree::collecting()) {  // K-475 A8c: a toggle (it reads On / Off)
      a11ytree::node(a11y::Role::Toggle, i18n::tr("Curve on"));
      if (on) a11ytree::states(a11y::state::Pressed);
    }
  }
  if (dusk::button(cv, "##curveReset", x + w - 58, y, 58, 22, "Reset", false, "Put this curve back to its default")) {
    const AlloyData def;
    if (isEq) *c = def.eq[static_cast<size_t>(u.target - AaCount)];
    else if (u.part == 0) *c = def.arts[static_cast<size_t>(u.target)].env;
    else if (u.part == 1) *c = def.arts[static_cast<size_t>(u.target)].lfo;
    else *c = def.arts[static_cast<size_t>(u.target)].maps[static_cast<size_t>(u.part - 2)];
    u.sel = -1;
    commit(a, t, st, d, "Reset curve");
  }
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Reset curve"));  // K-475 A8c
  float gy = y + 28;
  if (!isEq) {
    static const char* kParts[6] = {"Env", "LFO", "Key", "Vel", "X", "Y"};
    static const char* kHints[6] = {"Envelope over time", "LFO cycle", "Mapping over the key", "Mapping over the velocity", "Mapping over mod X",
                                    "Mapping over mod Y"};
    const int first = hasEnv ? 0 : 2;
    int idx = u.part - first;
    if (dusk::pageTabs(cv, "##part", kParts + first, 6 - first, &idx, col, x, gy, true, 0.0f, kHints + first)) u.part = idx + first, u.sel = -1;
    gy += 28;
  }
  const float gh = y + (hasEnv ? 146 : 202) - gy;
  auto [g0, g1] = dusk::well(cv, x, gy, w, gh);
  {
    char cap[96];
    if (isEq) std::snprintf(cap, sizeof cap, "%s across the harmonics (left: the fundamental)", tname);
    else std::snprintf(cap, sizeof cap, "%s (%s)", u.part == 0 ? "Envelope" : u.part == 1 ? "LFO cycle" : "Mapping", d.arts[static_cast<size_t>(u.target)].bipolar ? "bipolar" : "unipolar");
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    cv.dl->AddText(ImVec2(g0.x + cv.d(8.0f), g0.y + cv.d(4.0f)), C.textDim, cap);
    ImGui::PopFont();
  }
  if (duskCurveEdit(a, cv, "##alcurve", g0, g1, *c, timeAxis, neutral, u.sel, col)) {
    if (envOrLfo) c->enabled = true;
    commit(a, t, st, d, "Edit curve");
  }
  // K-475 A8c: the curve and its points (pointer edits; named here: models_dusk.h is no extracted source)
  if (a11ytree::collecting())
    a11ytree::nodeFor(ImGui::GetID("##alcurve"), a11y::Role::Image, i18n::tr("Curve"), i18n::plural(static_cast<long>(c->pts.size()), "%d point", "%d points"));
  if (hasEnv) {
    static const char* kL[AkCount] = {"Attack", "Decay", "Sustain", "Release", "LFO rate", "Tension", "Skew", "Width"};
    const float cw = w / 8.0f;
    for (int k = 0; k < AkCount; ++k) {
      std::function<std::string(double)> f;
      if (k == AkSustain || k >= AkLfoTension) f = fBip128;
      else if (k == AkLfoSpeed) f = [](double v) { return fPct(v, 40000.0); };
      else f = fScale;
      dx::knobCompact(a, t, cv, alKnob(u.target, k), x + cw * (k + 0.5f), y + 152, 20, kL[k], cw, k < 4 ? col : C.mod, false, false, f, 9.0f, 9.0f);
    }
  }
  if (picked != drawn) u.target = picked, u.sel = -1;
  ImGui::PopID();
}

}  // namespace

void drawAlloy(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  AlloyData d;
  if (!parseAlloy(st.data, d)) d = AlloyData{};
  AlUi& u = uiOf(t);
  ImGui::PushID("gl.alloy");
  hb2::trace(t, "gl.alloy", false);  // B2 dev check: no band controls of its own
  const dusk::Canvas cv = dusk::begin(width, kW, kH);
  const auto& C = cv.c;
  const ImU32 violet = theme::litRole(theme::role::kLfo[0]), rose = theme::litRole(theme::role::kLfo[7]);
  const Snap& snap = snapOf(t, st, d);
  // ---- top bar
  dusk::card(cv, 8, 8, 1004, 36);
  // K-544: every item of the bar a group gap (8 px) apart
  dx::comboFieldCompact(a, t, cv, AlQuality, 16, 15, 158, 22, "Quality", C.mod, 9.8f);
  dx::toggleTone(a, t, cv, AlDeclick, 182, 15, 94, 22, "Declick", true, C.led, 9.8f);
  dx::toggleTone(a, t, cv, AlAltDecay, 284, 15, 94, 22, "Alt decay", true, C.led, 9.8f);
  dx::valueBarCompact(a, t, cv, AlVolume, 386, 15, 200, 22, "Master", C.hot, 9.8f, [](double v) { return fPct(v, 128.0); });
  dx::toggleTone(a, t, cv, AlAutoLoud, 594, 15, 108, 22, "Auto level", true, C.led, 9.8f);
  {
    char v[64];
    std::snprintf(v, sizeof v, "%d partials · seeds %d / %d", static_cast<int>(snap.k.size()), pi(st, AlSeed1, 1), pi(st, AlSeed2, 0));
    dusk::readout(cv, 710, 15, 272, 22, "Note", v, 0.0f, 0, false, C.text);
    dusk::meterBar(cv, 990, 13, 14, 26, dusk::tapPeakDb(t.tap(a)));
  }
  // ---- row 1: spectrum; modulation, dust, mix EQ, notes
  dusk::card(cv, 8, 52, 620, 186);
  dusk::cardStripe(cv, 8, 52, 620, C.hot);
  {
    char right[64];
    std::snprintf(right, sizeof right, "Decay %s · fullness %+.0f%%", fDecay(pv(st, AlDecay, 4000)).c_str(), pv(st, AlFullness, 0) / 10.0);
    dusk::caption(cv, 16, 59, 604, "PARTIALS OVER TIME", right, C.hot);
    auto [s0, s1] = dusk::well(cv, 16, 74, 604, 156);
    drawSpectrum(cv, st, snap, s0, s1);
  }
  dusk::card(cv, 636, 52, 376, 186);
  dusk::cardStripe(cv, 636, 52, 376, C.mod);
  {
    char right[32];
    std::snprintf(right, sizeof right, "Dust %.0f%%", pv(st, AlDust, 430) / 10.0);
    dusk::caption(cv, 644, 59, 360, "MODULATION · DUST · MIX EQ", right, C.mod);
    auto [x0, x1] = dusk::well(cv, 644, 74, 132, 126);
    {
      const float mx = std::clamp(pv(st, AlModX, 256) / 512.0f, 0.0f, 1.0f), my = std::clamp(pv(st, AlModY, 256) / 512.0f, 0.0f, 1.0f);
      const ImVec2 c(x0.x + mx * (x1.x - x0.x), x1.y - my * (x1.y - x0.y));
      dusk::dashedLine(cv.dl, ImVec2(x0.x, c.y), ImVec2(x1.x, c.y), C.gridLine, cv.d(2.0f), cv.d(3.0f));
      dusk::dashedLine(cv.dl, ImVec2(c.x, x0.y), ImVec2(c.x, x1.y), C.gridLine, cv.d(2.0f), cv.d(3.0f));
      dusk::glowDot(cv.dl, c, cv.d(5.0f), C.hot, C.dark);
      ImGui::PushFont(app().fontMono, cv.font(9.0f));
      cv.dl->AddText(ImVec2(x0.x + cv.d(5.0f), x0.y + cv.d(3.0f)), C.textDim, "X / Y");
      const std::string xy = fmtF(mx * 100.0, "%.0f%%") + " · " + fmtF(my * 100.0, "%.0f%%");
      const ImVec2 ts = ui::TextSizeExact(xy.c_str());
      cv.dl->AddText(ImVec2(x1.x - cv.d(5.0f) - ts.x, x1.y - cv.d(3.0f) - ts.y), C.textDim, xy.c_str());
      ImGui::PopFont();
      dusk::graphDrag(a, t, "##xyDrag", x0, x1, AlModX, AlModY, "X / Y: drag to move both modulation sources");
      if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Modulation X / Y"), xy);  // K-475 A8c: the pad (X and Y are knobs too)
    }
    dx::toggleTone(a, t, cv, AlModSmooth, 644, 206, 130, 22, "Mod smooth", true, C.mod, 9.6f);
    dx::knobCompact(a, t, cv, AlDust, 826, 76, 30, "Magic dust", 92, C.mod, false, false, [](double v) { return fPct(v, 1000.0); });
    dx::valueBarCompact(a, t, cv, AlCoarse, 782, 146, 88, 20, "Coarse", C.hot, 9.4f, [](double v) { return fmtF(v, "%+.0f st"); });
    dx::valueBarCompact(a, t, cv, AlFine, 782, 170, 88, 20, "Fine", C.hot, 9.4f, [](double v) { return fmtF(v, "%+.0f ct"); });
    dx::comboFieldCompact(a, t, cv, AlComb, 782, 206, 88, 22, "Comb", C.led, 9.4f);
    auto [e0, e1] = dusk::well(cv, 876, 74, 128, 76);
    drawMixEq(cv, st, e0, e1, C.led);
    auto [n0, n1] = dusk::well(cv, 876, 156, 128, 72);
    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    cv.dl->AddText(ImVec2(n0.x + cv.d(6.0f), n0.y + cv.d(3.0f)), C.textDim, "Patch notes");
    ImGui::PopFont();
    ImGui::PushFont(nullptr, cv.font(9.0f));
    cv.dl->PushClipRect(n0, n1, true);
    const std::string info = d.info.empty() ? std::string("No notes") : d.info;
    // Word-wrapped notes (the patch's own text).
    cv.dl->AddText(ImGui::GetFont(), cv.font(9.0f), ImVec2(n0.x + cv.d(6.0f), n0.y + cv.d(17.0f)), d.info.empty() ? C.textFaint : C.text, info.c_str(),
                   info.c_str() + info.size(), n1.x - n0.x - cv.d(12.0f));
    cv.dl->PopClipRect();
    ImGui::PopFont();
  }
  // ---- row 2: timbre; unison and filter; articulators
  dusk::card(cv, 8, 246, 300, 220);
  dusk::cardStripe(cv, 8, 246, 300, C.hot);
  {
    dusk::caption(cv, 16, 253, 284, "TIMBRE");
    dx::valueBarCompact(a, t, cv, AlSeed1, 16, 268, 140, 20, "Seed 1", C.hot, 9.4f, [](double v) { return v < 0.5 ? std::string("Random") : fmtF(v, "%.0f"); });
    dx::valueBarCompact(a, t, cv, AlSeed2, 160, 268, 140, 20, "Seed 2", C.mod, 9.4f, [](double v) { return v < 0.5 ? std::string("Random") : fmtF(v, "%.0f"); });
    const float cw = 284.0f / 3.0f, x0 = 16.0f + cw * 0.5f;
    dx::knobCompact(a, t, cv, AlRichness, x0, 296, 26, "Richness", cw, C.hot, false, false, [](double v) { return fmtF(v, "%.0f"); });
    dx::knobCompact(a, t, cv, AlPreDecay, x0 + cw, 296, 26, "Pre-decay", cw, C.hot, false, false, [](double v) { return fPct(v, 1000.0); });
    dx::knobCompact(a, t, cv, AlDecay, x0 + cw * 2, 296, 26, "Decay", cw, C.hot, true, false, fDecay);
    dx::knobCompact(a, t, cv, AlRelease, x0, 360, 26, "Release", cw, C.hot, false, false, fRelease);
    dx::knobCompact(a, t, cv, AlFullness, x0 + cw, 360, 26, "Fullness", cw, C.hot, false, false, [](double v) { return fmtF(v / 10.0, "%+.0f%%"); });
    dx::knobCompact(a, t, cv, AlMorph, x0 + cw * 2, 360, 26, "Morph", cw, C.mod, false, false, [](double v) { return fPct(v, 1000.0); });
    // K-542: three short independent switches: worded switch faces (the names were cut beside pairs), a group gap apart
    dx::toggleTone(a, t, cv, AlKeySeed, 16, 436, 89, 22, "Key > seed", false, C.hot, 9.4f);
    dx::toggleTone(a, t, cv, AlRelLink, 113, 436, 89, 22, "Release link", false, C.hot, 9.4f);
    dx::toggleTone(a, t, cv, AlOneVoicePerKey, 210, 436, 90, 22, "1 voice / key", false, C.hot, 9.4f);
  }
  dusk::card(cv, 314, 246, 330, 220);
  dusk::cardStripe(cv, 314, 246, 330, C.mod);
  {
    const int ft = std::clamp(pi(st, AlFltType, 0), 0, 3);
    char right[48];
    std::snprintf(right, sizeof right, "Unison %d · %s", std::clamp(pi(st, AlUniOrder, 1), 1, 9),
                  pi(st, AlFltMode, 1) == 0 ? "filter off" : fHz(cutoffHz(pv(st, AlCutoff, 128), ft)).c_str());
    dusk::caption(cv, 322, 253, 314, "UNISON · FILTER", right, C.mod);
    dx::valueBarCompact(a, t, cv, AlUniOrder, 322, 268, 84, 20, "Unison", C.mod, 9.4f, [](double v) { return fmtF(v, "%.0f"); });
    dx::comboFieldCompact(a, t, cv, AlFltType, 410, 268, 132, 20, nullptr, C.led, 9.6f);
    dx::comboFieldCompact(a, t, cv, AlFltMode, 546, 268, 90, 20, "Slope", C.led, 9.6f);
    const float cw = 52.0f, x0 = 322.0f + cw * 0.5f;
    dx::knobCompact(a, t, cv, AlUniPan, x0, 296, 24, "Pan", cw, C.mod, false, false, [](double v) { return fPct(v, 128.0); });
    dx::knobCompact(a, t, cv, AlUniVol, x0 + cw, 296, 24, "Volume", cw, C.mod, false, false, [](double v) { return fPct(v, 128.0); });
    dx::knobCompact(a, t, cv, AlUniPitch, x0 + cw * 2, 296, 24, "Pitch", cw, C.mod, false, false, [](double v) { return fPct(v, 256.0); });
    dx::knobCompact(a, t, cv, AlUniPhase, x0 + cw * 3, 296, 24, "Phase", cw, C.mod, false, false, [](double v) { return fPct(v, 128.0); });
    dx::knobCompact(a, t, cv, AlCutoff, 590, 296, 30, "Cutoff", 96, C.led, true, false, [ft](double v) { return fHz(cutoffHz(v, ft)); });
    dx::knobCompact(a, t, cv, AlReso, 590, 364, 24, "Resonance", 96, C.led, false, false, [](double v) { return fPct(v, 256.0); });
    // K-542: worded switch faces, a group gap apart, edges on the glide-limit box below
    dx::toggleTone(a, t, cv, AlPorta, 322, 362, 98, 22, "Portamento", false, C.hot, 9.4f);
    dx::toggleTone(a, t, cv, AlPortaVar, 428, 362, 98, 22, "Variable", false, C.hot, 9.4f);
    dx::comboFieldCompact(a, t, cv, AlPortaLimit, 322, 390, 204, 22, "Glide limit", C.hot, 9.4f);
    dx::toggleTone(a, t, cv, AlKeyPitch, 322, 436, 98, 22, "Key > pitch", false, C.mod, 9.4f);
    dx::toggleTone(a, t, cv, AlFltFlat, 428, 436, 98, 22, "Flat reso", false, C.led, 9.4f);
  }
  dusk::card(cv, 650, 246, 362, 220);
  dusk::cardStripe(cv, 650, 246, 362, violet);
  {
    char right[48];
    std::snprintf(right, sizeof right, "%d articulators · %d EQ curves", AaCount, AeCount);
    dusk::caption(cv, 658, 253, 346, "ARTICULATORS · TIMBRE EQ", right, violet);
    curveCard(a, t, st, d, cv, u, 658, 268, 346, violet);
  }
  // ---- row 3: effects; mix EQ and options
  dusk::card(cv, 8, 474, 640, 166);
  dusk::cardStripe(cv, 8, 474, 640, rose);
  {
    char right[64];
    std::snprintf(right, sizeof right, "Chorus %s · delay %s · reverb %s", pi(st, AlChOrder, 4) > 0 ? "on" : "off", pi(st, AlDlOn, 0) ? "on" : "off",
                  pi(st, AlRvOn, 0) ? "on" : "off");
    dusk::caption(cv, 16, 481, 624, "EFFECTS", right, rose);
    dusk::subCard(cv, 16, 496, 184, 138, C.mod);
    dx::valueBarCompact(a, t, cv, AlChOrder, 24, 506, 168, 20, "Chorus order", C.mod, 9.4f, [](double v) { return v < 0.5 ? std::string("Off") : fmtF(v, "%.0f"); });
    static const char* kCh[6] = {"Depth", "Speed", "Delay", "Spread", "Cross", "Mix"};
    for (int k = 0; k < 6; ++k) {
      std::function<std::string(double)> f;
      if (k == 0 || k == 1) f = [](double v) { return fPct(v, 1024.0); };
      else if (k == 2 || k == 3) f = [](double v) { return fPct(v, 128.0); };
      else if (k == 4) f = fBip128;
      else f = fMix128;
      dx::vFader(a, t, cv, AlChDepth + k, 24 + 28.0f * (k + 0.5f), 534, 58, kCh[k], 28, C.mod, true, f, 9.0f, 9.0f);
    }
    dusk::subCard(cv, 206, 496, 204, 138, C.hot);
    // K-542: the delay's on/off pair, then Tempo as a worded switch face (its name had no room beside a pair) and
    // the mode box, a group gap apart (K-544)
    dx::sectionPower(a, t, cv, AlDlOn, 214, 506, 20, "Delay", C.hot);  // K-542: the section's power switch
    dx::toggleTone(a, t, cv, AlDlTempo, 242, 506, 50, 20, "Tempo", false, C.hot, 9.4f);
    // from the card's margin, so that "Inverted ping-pong" fits in full
    dx::comboFieldCompact(a, t, cv, AlDlMode, 300, 506, 102, 20, nullptr, C.hot, 9.0f);
    static const char* kDl[4] = {"Feedback", "Time", "Offset", "Volume"};
    const bool tempo = pi(st, AlDlTempo, 1) != 0;
    for (int k = 0; k < 4; ++k) {
      std::function<std::string(double)> f;
      if (k == 0) f = [](double v) { return fPct(v, 127.0); };
      else if (k == 1) f = [tempo](double v) { return tempo ? fmtF(v / 192.0, "%.2f beat") : fMs(v / 384.0 * 1000.0); };
      else if (k == 2) f = [](double v) { return fmtF(100.0 * v / 512.0, "%+.0f%%"); };
      else f = fMix128;
      dx::vFader(a, t, cv, AlDlFeedback + k, 214 + 47.0f * (k + 0.5f), 534, 58, kDl[k], 47, C.hot, true, f, 9.0f, 9.0f);
    }
    dusk::subCard(cv, 416, 496, 224, 138, C.led);
    // K-464: Classic (lit for projects saved before) is the original reverb, which leaves out low
    // cut, high cut, predelay and its tempo switch, diffusion and damping: those faders dim.
    const bool classic = st.params.size() <= static_cast<size_t>(AlRvClassic) || pi(st, AlRvClassic, 0) != 0;
    // K-542: the reverb's on/off pair, Tempo and Classic as worded switch faces (no room for names beside pairs),
    // the colour field, a group gap apart (K-544)
    dx::sectionPower(a, t, cv, AlRvOn, 424, 506, 20, "Reverb", C.led);  // K-542: the section's power switch
    dx::toggleTone(a, t, cv, AlRvTempo, 452, 506, 50, 20, "Tempo", false, classic ? C.textFaint : C.led, 9.4f);
    dx::toggleTone(a, t, cv, AlRvClassic, 510, 506, 54, 20, "Classic", false, C.led, 9.4f);
    dx::valueBarCompact(a, t, cv, AlRvColor, 572, 506, 60, 20, "Col", C.led, 9.4f, [](double v) { return fmtF(v, "%.0f"); });
    const int rv[8] = {AlRvLowCut, AlRvHighCut, AlRvPredelay, AlRvRoom, AlRvDiffusion, AlRvDecay, AlRvDamp, AlRvWet};
    static const char* kRv[8] = {"Low", "High", "Pre", "Room", "Diff", "Decay", "Damp", "Wet"};
    const bool rvTempo = pi(st, AlRvTempo, 0) != 0;
    for (int k = 0; k < 8; ++k) {
      std::function<std::string(double)> f;
      switch (k) {
        case 0: f = [](double v) { return alloyRvLowCutOn(static_cast<float>(v)) ? fmtF(v, "%.0f") : std::string("Off"); }; break;
        case 1: f = [](double v) { return alloyRvHighCutOn(static_cast<float>(v)) ? fmtF(v / 10.0, "%.1fk") : std::string("Off"); }; break;
        case 6: f = [](double v) { return fmtF(v / 10.0, "%.1fk"); }; break;
        // K-539: five characters at most in a 26 px column ("0.80 beat" was cut): beats bare while Tempo is lit
        case 2:
          f = [rvTempo](double v) {
            const double ms = v / 384.0 * 1000.0;
            return rvTempo ? fmtF(v / 192.0, "%.2f") : ms >= 1000.0 ? fmtF(ms / 1000.0, "%.2fs") : fmtF(ms, "%.0fms");
          };
          break;
        case 3: case 4: f = [](double v) { return fmtF(v, "%.0f%%"); }; break;
        case 5: f = [](double v) { return fmtF(v / 10.0, "%.1f s"); }; break;
        default: f = fMix128; break;
      }
      const bool inert = classic && (k == 0 || k == 1 || k == 2 || k == 4 || k == 6);
      dx::vFader(a, t, cv, rv[k], 424 + 26.0f * (k + 0.5f), 534, 58, kRv[k], 26, inert ? C.textFaint : C.led, true, f, 9.0f, 9.0f);
    }
  }
  dusk::card(cv, 656, 474, 356, 166);
  dusk::cardStripe(cv, 656, 474, 356, C.led);
  {
    dusk::caption(cv, 664, 481, 340, "MIX EQ · VELOCITY · EQ SCALE");
    for (int k = 0; k < 3; ++k) {
      const float bx = 664 + k * 116.0f;  // K-544: three 108 px columns a group gap apart (the switch rows below share them)
      ImGui::PushID(k);
      dx::comboFieldCompact(a, t, cv, AlEqType1 + k, bx, 496, 108, 20, nullptr, C.led, 9.4f);
      dx::valueBarCompact(a, t, cv, AlEqLevel1 + k, bx, 520, 108, 20, "Level", C.led, 9.2f, fEqDb);
      dx::valueBarCompact(a, t, cv, AlEqFreq1 + k, bx, 544, 108, 20, "Freq", C.led, 9.2f, fEqHz);
      dx::valueBarCompact(a, t, cv, AlEqWidth1 + k, bx, 568, 108, 20, "Width", C.led, 9.2f, fEqW);
      ImGui::PopID();
    }
    // K-542 (coordinator review): independent switches as worded switch faces, as in the rest of the pack
    dx::toggleTone(a, t, cv, AlVelVol, 664, 594, 108, 20, "Vel > volume", false, rose, 9.2f);
    dx::toggleTone(a, t, cv, AlVelAttTime, 780, 594, 108, 20, "Vel > attack", false, rose, 9.2f);
    dx::toggleTone(a, t, cv, AlVelAttLen, 896, 594, 108, 20, "Vel > length", false, rose, 9.2f);
    dx::toggleTone(a, t, cv, AlNatScale, 664, 616, 166, 18, "Natural EQ scale", false, C.led, 9.2f);
    dx::toggleTone(a, t, cv, AlNatWeight, 838, 616, 166, 18, "Natural EQ weighting", false, C.led, 9.2f);
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::models::metal
