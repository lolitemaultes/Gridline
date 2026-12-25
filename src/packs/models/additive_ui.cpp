// Gridline — Facet (gl.additive) editor, 1020 x 648 design px (approved layout, option A), three pages:
//   Synth       every control: the partial spectrum with the filter and phaser responses (computed
//               with the engine's own level model for a middle C at rest), drawn partials, harmonic
//               mask, timbres A / B and morph; timbre and timbre EQ; harmonic filter, resonance and
//               filter envelope; unison, pitch, amplitude and pluck; phaser and harmonizer; LFO and
//               glide; effects
//   Partials    the drawn partials and mask at full size, the spectrum and the custom timbre table
//               (analyse a single cycle, clear)
//   Modulation  the LFO with its shape and every route, both envelopes, the velocity routings
// Every control is the parameter's own (drag, double-click reset, right-click menu, undo, sync).
#include <cstdlib>
#include <map>
#include "../../app/UrlImportUi.h"
#include "../../app/A11yTree.h"
#include "../../app/ContextMenus.h"
#include "../../app/icons/Wordmark.h"
#include "../../core/I18n.h"
#include "../../core/PluginInfo.h"
#include "../../engine/Dsp.h"
#include "../../engine/Sample.h"
#include "../synths/synths_dusk_ui.h"
#include "../spacefx/hb2_row.h"
#include "models_rt.h"
#include "models_widgets.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::models {

// The ANALYSE A CYCLE path (its file dialog and Import from URL): the start of the file read as one cycle, one undo step.
bool loadAdditiveAudio(App& a, const PluginTarget& t, const std::string& path) {
  const PluginState* s0 = t.state(a.doc.song());
  SamplePtr smp = sampleCache().get(path);
  if (!s0 || !smp || smp->left.size() < 8) return false;
  AdditiveData d = analyzeCycle(smp->left.data(), static_cast<int>(std::min<size_t>(smp->left.size(), 8192)), 256);
  PluginState ns = *s0;
  ns.data = serializeAdditiveData(d);
  ns.params[AdSpectrumA] = SpCustom;
  setPluginState(a, t, ns, "Analyse single cycle");
  return true;
}


namespace {

namespace dx = synths::duskx;
constexpr float kW = 1020, kH = 648;
constexpr double kRefNote = 60;  // spectrum preview note (middle C)

// The page shown (per person view state): the plugin header's page tabs and the top bar's share it.
int& pageOf(const PluginTarget& t) {
  static std::map<uint64_t, bool> seen;
  int& p = pui::editorPage(t);
  if (!seen[t.key()]) {
    seen[t.key()] = true;
    if (const char* e = std::getenv("GL_ADDITIVE_TAB")) p = std::clamp(std::atoi(e), 0, 2);  // dev: screenshots
  }
  return p;
}

float av(const PluginState& st, int k, float def) {
  return k >= 0 && static_cast<size_t>(k) < st.params.size() ? st.params[static_cast<size_t>(k)] : def;
}
int ai(const PluginState& st, int k, int def) { return static_cast<int>(std::lround(av(st, k, static_cast<float>(def)))); }
// The choice name a parameter shows (from its own description).
std::string choiceName(const PluginState& st, int k) {
  const PluginInfo* info = findPlugin("gl.additive");
  if (!info || k < 0 || static_cast<size_t>(k) >= info->params.size()) return {};
  const auto& ch = info->params[static_cast<size_t>(k)].choices;
  if (ch.empty()) return {};
  return ch[static_cast<size_t>(gl::clampSafe(ai(st, k, 0), 0, static_cast<int>(ch.size()) - 1))];
}
std::string fmtF(double v, const char* f) {
  char b[32];
  std::snprintf(b, sizeof b, f, v);
  return b;
}
std::string f1(double v) { return fmtF(v, "%.1f"); }
std::string f2(double v) { return fmtF(v, "%.2f"); }
std::string fInt(double v) { return fmtF(std::round(v), "%.0f"); }
std::string fSec(double v) { return dx::fmtCompactSec(v); }
std::string fGlide(double v) { return v < 0.0005 ? std::string("Off") : dx::fmtCompactSec(v); }
std::string fHz(double v) { return v >= 1000.0 ? fmtF(v / 1000.0, v >= 9995.0 ? "%.0fk" : "%.2fk") : fmtF(v, "%.0f Hz"); }
std::string fOct(double v) { return fmtF(v, "%.1f oct"); }
std::string fSOct(double v) { return fmtF(v, "%+.1f oct"); }
std::string fBip(double v) { return fmtF(v, "%+.2f"); }
std::string fTeq(double v) { return fmtF(std::round(v * 18.0), "%+.0f"); }  // -1..1 = -18..18 dB

// ------------------------------------------------------------------ spectrum at rest
// Partial levels of the first unison copy for a middle C at the note's start, LFO and envelopes at
// rest: the same steps as the runtime's voiceControl (additive_dsp.cpp) — timbre A / B morph, the
// harmonizer at its position, the filter (resonance at the key-tracked centre), the phaser, the pluck.
struct Snap {
  std::vector<float> params;
  std::string data;
  int n = 0;
  double f0 = 0, cut = 0;
  std::vector<float> pre, post;
  std::vector<double> ratio;
  AdditiveModel m;
  AdditiveData custom;
};
const Snap& snapOf(const PluginTarget& t, const PluginState& st) {
  static std::map<uint64_t, Snap> cache;
  Snap& s = cache[t.key()];
  if (!s.pre.empty() && s.params == st.params && s.data == st.data) return s;
  s.params = st.params, s.data = st.data;
  s.custom = AdditiveData{};
  parseAdditiveData(st.data, s.custom);
  s.m = AdditiveModel{};
  s.m.read(st);
  s.m.custom = &s.custom;
  AdditiveModel& m = s.m;
  const int uni = std::clamp(ai(st, AdUniOrder, 1), 1, 9);
  s.n = std::min(m.partials, kAdMaxOsc / uni);
  s.f0 = dsp::noteToHz(kRefNote + av(st, AdPitch, 0) + av(st, AdFine, 0) / 100.0);
  s.cut = m.cutoff;  // key tracking is 0 at middle C, the envelope starts at 0
  m.resWidth = ai(st, AdResAdaptive, 0) ? std::clamp(s.f0 / 92.5, 0.05, 20.0) : 1.0;
  m.f0ref = s.f0;
  const int n = s.n;
  s.pre.assign(static_cast<size_t>(n), 0.0f);
  s.post.assign(static_cast<size_t>(n), 0.0f);
  s.ratio.assign(static_cast<size_t>(n), 1.0);
  std::vector<float> lvl(static_cast<size_t>(n)), tmp(static_cast<size_t>(n));
  for (int k = 1; k <= n; ++k) {
    const float a = m.timbre(k, 0.0f), b = m.timbre(k, 1.0f);
    lvl[static_cast<size_t>(k - 1)] = a + (b - a) * m.morph;
    s.ratio[static_cast<size_t>(k - 1)] = m.ratio(k);
  }
  for (int k = 0; k < n; ++k) s.pre[static_cast<size_t>(k)] = lvl[static_cast<size_t>(k)];
  auto harmonize = [&] { m.harmonize(lvl.data(), n, m.hzWidth, tmp.data()); };
  if (m.hzPos == AhPreFilter) harmonize();
  for (int k = 1; k <= n; ++k) {
    const double hz = s.f0 * s.ratio[static_cast<size_t>(k - 1)];
    float& g = lvl[static_cast<size_t>(k - 1)];
    if (g == 0.0f) continue;
    // At rest the resonance centre (key-tracked cutoff) equals the cutoff, so the engine's split
    // "without resonance at the cutoff + resonance at its centre" is the plain filter.
    g *= std::max(0.0f, m.filter(hz, s.cut, -1, 1.0));
  }
  if (m.hzPos == AhPrePhaser) harmonize();
  for (int k = 1; k <= n; ++k)
    if (lvl[static_cast<size_t>(k - 1)] != 0.0f) lvl[static_cast<size_t>(k - 1)] *= m.phaser(s.f0 * s.ratio[static_cast<size_t>(k - 1)], m.phOffset, 1.0);
  if (m.hzPos == AhPrePluck) harmonize();
  for (int k = 1; k <= n; ++k) {
    if (lvl[static_cast<size_t>(k - 1)] == 0.0f) continue;
    const double hz = s.f0 * s.ratio[static_cast<size_t>(k - 1)];
    float p = m.pluckGain(hz, s.f0, 0.0, 1.0);
    if (m.pluckMasked) p = 1.0f + (p - 1.0f) * std::clamp(m.mask[(k - 1) % kAdMask], 0.0f, 1.0f);
    lvl[static_cast<size_t>(k - 1)] *= p;
  }
  if (m.hzPos == AhFinal) harmonize();
  for (int k = 0; k < n; ++k) s.post[static_cast<size_t>(k)] = lvl[static_cast<size_t>(k)];
  return s;
}

void drawSpectrum(App& a, const PluginTarget& t, const dusk::Canvas& cv, const PluginState& st, ImVec2 p0, ImVec2 p1) {
  const auto& C = cv.c;
  const Snap& s = snapOf(t, st);
  const ImU32 colF = C.led, colPh = theme::litRole(theme::role::kLfo[0]);
  const float padL = cv.d(30.0f), padR = cv.d(8.0f), padT = cv.d(22.0f), padB = cv.d(16.0f);
  const float x0 = p0.x + padL, x1 = p1.x - padR, y0 = p0.y + padT, y1 = p1.y - padB;
  constexpr double kTop = 6.0, kBot = -60.0;
  auto fx = [&](double hz) { return x0 + static_cast<float>(std::clamp(std::log(std::clamp(hz, 20.0, 20000.0) / 20.0) / std::log(1000.0), 0.0, 1.0)) * (x1 - x0); };
  auto dy = [&](double db) { return y0 + static_cast<float>((kTop - std::clamp(db, kBot, kTop)) / (kTop - kBot)) * (y1 - y0); };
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
  float ref = 1e-9f;
  for (int k = 0; k < s.n; ++k) ref = std::max({ref, s.pre[static_cast<size_t>(k)], s.post[static_cast<size_t>(k)]});
  for (int k = 0; k < s.n; ++k) {
    const double hz = s.f0 * s.ratio[static_cast<size_t>(k)];
    if (hz < 20.0 || hz > 20000.0) continue;
    const float x = fx(hz);
    const double dbPre = 20.0 * std::log10(std::max(1e-9f, s.pre[static_cast<size_t>(k)] / ref));
    const double dbPost = 20.0 * std::log10(std::max(1e-9f, s.post[static_cast<size_t>(k)] / ref));
    if (dbPre > kBot) cv.dl->AddLine(ImVec2(x, y1), ImVec2(x, dy(dbPre)), theme::withAlpha(C.textDim, C.dark ? 0.35f : 0.40f), cv.d(1.0f));
    if (dbPost > kBot) cv.dl->AddLine(ImVec2(x, y1), ImVec2(x, dy(dbPost)), k < kAdDrawn ? C.hot : C.mod, cv.d(1.6f));
  }
  constexpr int N = 160;
  ImVec2 pts[N + 1], phs[N + 1];
  for (int i = 0; i <= N; ++i) {
    const double hz = 20.0 * std::pow(1000.0, static_cast<double>(i) / N);
    pts[i] = ImVec2(fx(hz), dy(20.0 * std::log10(std::max(1e-6f, s.m.filter(hz, s.cut)))));
    phs[i] = ImVec2(fx(hz), dy(20.0 * std::log10(std::max(1e-6f, s.m.phaser(hz, s.m.phOffset)))));
  }
  const bool fltOn = s.m.fltType != AfOff, phOn = s.m.phMix > 0;
  if (phOn) cv.dl->AddPolyline(phs, N + 1, theme::withAlpha(colPh, 0.85f), 0, cv.d(1.2f));
  if (fltOn) {
    dusk::glowPoly(cv.dl, pts, N + 1, colF, cv.d(1.6f), C.dark);
    const ImVec2 node(fx(s.cut), dy(20.0 * std::log10(std::max(1e-6f, s.m.filter(s.cut, s.cut)))));
    cv.dl->AddCircleFilled(node, cv.d(3.6f), C.wellBg, 16);
    cv.dl->AddCircle(node, cv.d(3.6f), colF, 16, cv.d(1.7f));
  }
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  float lx = p0.x + cv.d(8.0f);
  const float ly = p0.y + cv.d(5.0f);
  lx = dusk::legendItem(cv, ImVec2(lx, ly), theme::withAlpha(C.textDim, 0.7f), false, "Before filter", C.textDim);
  lx = dusk::legendItem(cv, ImVec2(lx, ly), C.hot, false, "Drawn", C.textDim);
  lx = dusk::legendItem(cv, ImVec2(lx, ly), C.mod, false, "Higher", C.textDim);
  if (fltOn) lx = dusk::legendItem(cv, ImVec2(lx, ly), colF, false, "Filter", C.textDim);
  if (phOn) lx = dusk::legendItem(cv, ImVec2(lx, ly), colPh, false, "Phaser", C.textDim);
  char note[48];
  std::snprintf(note, sizeof note, "Middle C · %d partials", s.n);
  const ImVec2 ts = ui::TextSizeExact(note);
  if (lx + ts.x < p1.x - cv.d(8.0f)) cv.dl->AddText(ImVec2(p1.x - cv.d(8.0f) - ts.x, ly), C.textDim, note);
  ImGui::PopFont();
  dusk::graphDrag(a, t, "##specDrag", p0, p1, AdFltCutoff, AdFltReso, "Spectrum: drag sideways for the cutoff, up or down for the resonance");
}

// A bar editor (drawn partials or mask) inside a well; draws with the pointer, one undo step per stroke.
void bars(App& a, const PluginTarget& t, const dusk::Canvas& cv, const PluginState& st, const char* id, int base, int count, float x, float y, float w,
          float h, ImU32 col, const char* title, const char* right, const char* hint) {
  auto [p0, p1] = dusk::well(cv, x, y, w, h);
  ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
  cv.dl->AddText(ImVec2(p0.x + cv.d(6.0f), p0.y + cv.d(3.0f)), cv.c.textDim, title);
  if (right) {
    const ImVec2 ts = ui::TextSizeExact(right);
    cv.dl->AddText(ImVec2(p1.x - cv.d(6.0f) - ts.x, p0.y + cv.d(3.0f)), col, right);
  }
  ImGui::PopFont();
  const ImVec2 b0(p0.x + cv.d(5.0f), p0.y + cv.d(17.0f));
  ImGui::SetCursorScreenPos(b0);
  ui2::barEditor(a, t, st, base, count, ImVec2(p1.x - cv.d(5.0f) - b0.x, p1.y - cv.d(4.0f) - b0.y), id, col, 1.0f, hint, "facet", 1, cv.c.gridSub,
                 cv.c.textHi);
}

void customTable(const dusk::Canvas& cv, const PluginState& st, float x, float y, float w, float h) {
  auto [p0, p1] = dusk::well(cv, x, y, w, h);
  AdditiveData d;
  parseAdditiveData(st.data, d);
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  if (d.level.empty()) {
    const char* msg = "No custom table: analyse a single-cycle wave";
    const ImVec2 ts = ui::TextSizeExact(msg);
    cv.dl->AddText(ImVec2((p0.x + p1.x - ts.x) * 0.5f, (p0.y + p1.y - ts.y) * 0.5f), cv.c.textDim, msg);
    ImGui::PopFont();
    return;
  }
  char cap[48];
  std::snprintf(cap, sizeof cap, "%d harmonics (first 64 shown)", static_cast<int>(d.level.size()));
  cv.dl->AddText(ImVec2(p0.x + cv.d(6.0f), p0.y + cv.d(3.0f)), cv.c.textDim, cap);
  ImGui::PopFont();
  const int n = std::min<int>(static_cast<int>(d.level.size()), 64);
  const float top = p0.y + cv.d(17.0f), bot = p1.y - cv.d(4.0f);
  const float bw = (p1.x - p0.x - cv.d(10.0f)) / static_cast<float>(n);
  for (int k = 0; k < n; ++k) {
    const float v = std::clamp(std::fabs(d.level[static_cast<size_t>(k)]), 0.0f, 1.0f);
    const float bx = p0.x + cv.d(5.0f) + k * bw, by = bot - (bot - top) * std::sqrt(v);
    cv.dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + std::max(1.0f, bw - 1), bot), cv.c.mod);
  }
}

// The two buttons that fill or clear the custom table.
void tableButtons(App& a, const PluginTarget& t, const PluginState& st, const dusk::Canvas& cv, float x, float y, float w) {
  const PluginTarget tc = t;
  if (dusk::button(cv, "##loadCycle", x, y, 110, 22, "Analyse a cycle", false, "Analyse a single-cycle wave file into the custom table (sets timbre A to Custom)"))
    menus::fileDialog(a, "Analyse single-cycle wave", false, {".wav", ".flac", ".ogg", ".wv"}, "",
                      [&a, tc](const std::string& path) { loadAdditiveAudio(a, tc, path); });
  if (dusk::button(cv, "##urlCycle", x + 118, y, 84, 22, "From URL", false, "Import from URL: a web link's audio, its first cycle analysed into the table"))
    urlimportui::openForPlugin(a, t, 0);
  if (dusk::button(cv, "##clearCycle", x + w - 92, y, 92, 22, "Clear table", false, "Remove the custom table", 10.0f, !st.data.empty())) {
    PluginState ns = st;
    ns.data.clear();
    setPluginState(a, t, ns, "Clear custom table");
  }
}

// LFO shape over two cycles with its fade (the periodic shapes), or what the source follows.
void lfoPreview(const dusk::Canvas& cv, const PluginState& st, ImVec2 p0, ImVec2 p1, ImU32 col) {
  const auto& C = cv.c;
  const int shape = std::clamp(ai(st, AdLfoShape, 0), 0, AlCount - 1);
  const float cy = (p0.y + p1.y) * 0.5f + cv.d(6.0f), amp = (p1.y - p0.y - cv.d(26.0f)) * 0.5f;
  dusk::dashedLine(cv.dl, ImVec2(p0.x + cv.d(6.0f), cy), ImVec2(p1.x - cv.d(6.0f), cy), C.gridLine, cv.d(2.0f), cv.d(3.0f));
  static const char* kSrc[] = {"Random steps, one value per cycle", "Follows the filter envelope", "Follows the key (around middle C)",
                               "A random value per voice", "Follows the velocity", "Follows the note's pitch"};
  const char* srcText = shape == AlRandom ? kSrc[0] : shape >= AlFiltEnv ? kSrc[shape - AlFiltEnv + 1] : nullptr;
  if (srcText) {
    ImGui::PushFont(app().fontMono, cv.font(9.5f));
    const ImVec2 ts = ui::TextSizeExact(srcText);
    cv.dl->AddText(ImVec2((p0.x + p1.x - ts.x) * 0.5f, cy - ts.y - cv.d(6.0f)), C.textDim, srcText);
    ImGui::PopFont();
    return;
  }
  const double rate = av(st, AdLfoRate, 5), fade = av(st, AdLfoAttack, 0.001f);
  const double span = 2.0 / std::max(0.05, rate);  // two cycles, seconds
  constexpr int N = 160;
  ImVec2 pts[N + 1];
  for (int i = 0; i <= N; ++i) {
    const double u = static_cast<double>(i) / N, tsec = u * span, ph = std::fmod(u * 2.0, 1.0);
    double v;
    switch (shape) {
      case AlSmoothSaw: v = std::tanh(3.0 * (2 * ph - 1)) / std::tanh(3.0); break;
      case AlSmoothPulse: v = std::tanh(4.0 * std::sin(dsp::kTwoPi * ph)) / std::tanh(4.0); break;
      case AlStairs: v = std::floor(ph * 5.0) / 2.0 - 1.0; break;
      case AlSickle: v = 1.0 - 2.0 * std::sqrt(ph); break;
      case AlMultiSine: v = 0.6 * std::sin(dsp::kTwoPi * ph) + 0.4 * std::sin(dsp::kTwoPi * 3 * ph); break;
      default: v = lfoShape(shape, ph, 0.0f); break;
    }
    const double f = fade <= 0.002 ? 1.0 : std::min(1.0, tsec / fade);
    pts[i] = ImVec2(p0.x + cv.d(6.0f) + static_cast<float>(u) * (p1.x - p0.x - cv.d(12.0f)), cy - static_cast<float>(v * f) * amp);
  }
  dusk::glowPoly(cv.dl, pts, N + 1, col, cv.d(1.6f), C.dark);
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  const std::string r = ai(st, AdLfoTempo, 0) ? fmtF(rate, "%.2f per beat · two cycles") : fmtF(rate, "%.2f Hz · two cycles");
  cv.dl->AddText(ImVec2(p0.x + cv.d(6.0f), p0.y + cv.d(3.0f)), C.textDim, r.c_str());
  ImGui::PopFont();
}

// The LFO's routes in one line of at most `room` px in `font`: as many as fit whole, then how many more there are (K-539: the
// line's start was cut). The LFO page shows them all.
std::string routesSummary(const PluginState& st, ImFont* font, float size, float room) {
  struct R {
    int k;
    const char* n;
    const char* f;
  };
  static const R kR[] = {{AdLfoPitch, "Pitch", "%+.1f st"}, {AdLfoCutoff, "Cutoff", "%+.1f"}, {AdLfoPhaser, "Phaser", "%+.2f"},
                         {AdLfoMorph, "Morph", "%+.2f"},     {AdMaskLfo, "Mask", "%+.2f"},     {AdPhWidthLfo, "Density", "%+.1f"},
                         {AdHzWidthLfo, "Harm", "%+.2f"},     {AdTremolo, "Tremolo", "%.2f"}};
  std::vector<std::string> parts;
  for (const R& r : kR)
    if (const float v = av(st, r.k, 0); std::fabs(v) >= 1e-4f) parts.push_back(std::string(r.n) + " " + fmtF(v, r.f));
  if (parts.empty()) return "none";
  for (size_t n = parts.size();; --n) {
    const std::string out = dusk::listLine(parts, " · ", n);
    if (n == 0 || font->CalcTextSizeA(size, FLT_MAX, 0, out.c_str()).x <= room) return out;
  }
}

// ------------------------------------------------------------------ pages
void synthPage(App& a, const PluginTarget& t, const PluginState& st, const dusk::Canvas& cv) {
  const auto& C = cv.c;
  const ImU32 violet = theme::litRole(theme::role::kLfo[0]), rose = theme::litRole(theme::role::kLfo[7]);
  ImGui::PushID("synth");
  // Row 1: spectrum; drawn partials, mask, timbres and morph.
  dusk::card(cv, 8, 52, 620, 170);
  dusk::cardStripe(cv, 8, 52, 620, C.mod);
  {
    char right[96];
    std::snprintf(right, sizeof right, "%s to %s %d%% · cutoff %s", choiceName(st, AdSpectrumA).c_str(), choiceName(st, AdSpectrumB).c_str(),
                  static_cast<int>(std::lround(av(st, AdMorph, 0) * 100)),
                  fHz(av(st, AdFltCutoff, 6000)).c_str());
    dusk::caption(cv, 16, 59, 604, "PARTIALS AND FILTER", right, C.mod);
    auto [s0, s1] = dusk::well(cv, 16, 74, 604, 140);
    drawSpectrum(a, t, cv, st, s0, s1);
  }
  dusk::card(cv, 636, 52, 376, 170);
  dusk::cardStripe(cv, 636, 52, 376, C.hot);
  {
    char right[32];
    std::snprintf(right, sizeof right, "Morph %d%%", static_cast<int>(std::lround(av(st, AdMorph, 0) * 100)));
    dusk::caption(cv, 644, 59, 360, "DRAWN PARTIALS · MASK", right, C.hot);
    char mr[24];
    std::snprintf(mr, sizeof mr, "%d%% mix", static_cast<int>(std::lround(av(st, AdMaskMix, 0) * 100)));
    bars(a, t, cv, st, "drawn", AdDrawnBase, kAdDrawn, 644, 74, 232, 62, C.mod, "Partials 1-32", "Timbre A", "Partial");
    gsf::live::item("drawnPartials");  // GSF: the drawn-partials bars, not "partials" (the header's page tab)
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Partials 1-32"));  // K-475 A8c: the drawn bars (pointer edits)
    bars(a, t, cv, st, "mask", AdMaskBase, kAdMask, 880, 74, 124, 62, C.hot, "Mask 1-12", mr, "Mask step (repeats every 12 partials)");
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Mask 1-12"), mr);  // K-475 A8c: the mask's steps (pointer edits), its mix as the value
    dx::comboFieldCompact(a, t, cv, AdSpectrumA, 644, 142, 118, 20, "A", C.mod, 9.6f);
    dx::comboFieldCompact(a, t, cv, AdSpectrumB, 766, 142, 118, 20, "B", C.hot, 9.6f);
    dx::valueBarCompact(a, t, cv, AdMorph, 888, 142, 116, 20, "Morph", C.hot, 9.4f, dx::fmtPct01);
    dx::valueBarCompact(a, t, cv, AdMorphEnv, 644, 166, 118, 20, "Morph env", C.hot, 9.4f, fBip);
    dx::valueBarCompact(a, t, cv, AdLfoMorph, 766, 166, 118, 20, "LFO morph", violet, 9.4f, fBip);
    dx::valueBarCompact(a, t, cv, AdMaskMix, 888, 166, 116, 20, "Mask mix", C.hot, 9.4f, dx::fmtPct01);
    dx::valueBarCompact(a, t, cv, AdMaskLfo, 644, 190, 118, 20, "LFO mask", violet, 9.4f, fBip);
  }
  // Row 2: timbre; filter; unison, pitch and amplitude.
  dusk::card(cv, 8, 230, 256, 216);
  dusk::cardStripe(cv, 8, 230, 256, C.hot);
  {
    dusk::caption(cv, 16, 237, 240, "TIMBRE · SUB · EQ");
    const int fad[10] = {AdProtect, AdSub, AdSub3, AdSub4, AdTeqBase, AdTeqBase + 1, AdTeqBase + 2, AdTeqBase + 3, AdTeqBase + 4, AdTeqBase + 5};
    static const char* kF[10] = {"Prot", "Sub", "H3", "H5", "E1", "E2", "E3", "E4", "E5", "E6"};
    const float fw = 24.0f;
    for (int i = 0; i < 10; ++i) {
      auto fmt = i == 0 ? std::function<std::string(double)>([](double v) { return fmtF(std::round(v * 100), "%.0f"); })
                 : i < 4 ? std::function<std::string(double)>(f1)
                         : std::function<std::string(double)>(fTeq);
      dx::vFader(a, t, cv, fad[i], 16 + fw * (i + 0.5f), 252, 74, kF[i], fw, i == 0 ? C.led : i < 4 ? C.mod : C.hot, true, fmt);
    }
    const float cw = 60.0f, x0 = 16.0f + cw * 0.5f;
    dx::knobCompact(a, t, cv, AdPartials, x0, 360, 24, "Partials", cw, C.hot, false, false, fInt);
    dx::knobCompact(a, t, cv, AdTilt, x0 + cw, 360, 24, "Tilt", cw, C.hot, false, false, [](double v) { return fmtF(v, "%+.1f dB"); });
    dx::knobCompact(a, t, cv, AdOddEven, x0 + cw * 2, 360, 24, "Odd / even", cw, C.hot, false, false, fBip);
    dx::knobCompact(a, t, cv, AdPhaseRand, x0 + cw * 3, 360, 24, "Phase", cw, C.hot, false, false, dx::fmtPct01);
    dx::valueBarCompact(a, t, cv, AdStretch, 16, 418, 76, 20, "Prism", C.mod, 9.4f, fBip);
    dx::valueBarCompact(a, t, cv, AdScatter, 96, 418, 80, 20, "Scatter", C.mod, 9.4f, dx::fmtPct01);
    dx::valueBarCompact(a, t, cv, AdBlur, 180, 418, 76, 20, "Blur", C.mod, 9.4f, dx::fmtPct01);
  }
  dusk::card(cv, 270, 230, 404, 216);
  dusk::cardStripe(cv, 270, 230, 404, C.led);
  {
    static const char* kSc[2] = {"Oct", "Hz"};
    dusk::caption(cv, 278, 237, 388, "HARMONIC FILTER · RESONANCE · ENVELOPE");
    // K-544: each type box and its unit switch, a group gap (8 px) between them and between the two groups
    dx::comboFieldCompact(a, t, cv, AdFltType, 278, 252, 124, 20, nullptr, C.led, 9.6f);
    ImGui::PushID("fsc");
    dx::segSwitchTone(a, t, cv, AdFltScale, 410, 252, 58, 20, kSc, 2, C.led, 9.4f);
    ImGui::PopID();
    dx::comboFieldCompact(a, t, cv, AdResType, 476, 252, 124, 20, nullptr, rose, 9.6f);
    ImGui::PushID("rsc");
    dx::segSwitchTone(a, t, cv, AdResScale, 608, 252, 58, 20, kSc, 2, rose, 9.4f);
    ImGui::PopID();
    const float cw = 388.0f / 7.0f, x0 = 278.0f + cw * 0.5f;
    dx::knobCompact(a, t, cv, AdFltCutoff, x0, 278, 24, "Cutoff", cw, C.led, true, false, fHz);
    dx::knobCompact(a, t, cv, AdFltWidth, x0 + cw, 278, 24, "Width", cw, C.led, false, false, fOct);
    dx::knobCompact(a, t, cv, AdFltKey, x0 + cw * 2, 278, 24, "Key", cw, C.led, false, false, f2);
    dx::knobCompact(a, t, cv, AdLfoCutoff, x0 + cw * 3, 278, 24, "LFO", cw, violet, false, false, fBip);
    dx::knobCompact(a, t, cv, AdFltReso, x0 + cw * 4, 278, 24, "Reso", cw, rose, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, AdResOffset, x0 + cw * 5, 278, 24, "R offset", cw, rose, false, false, [](double v) { return fmtF(v, "%+.1f st"); });
    dx::knobCompact(a, t, cv, AdResOsc, x0 + cw * 6, 278, 24, "Self-osc", cw, rose, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, AdFEnvAmt, x0, 334, 24, "Env", cw, C.led, false, false, fSOct);
    dx::knobCompact(a, t, cv, AdFEnvAtt, x0 + cw, 334, 24, "Attack", cw, C.led, false, false, fSec);
    dx::knobCompact(a, t, cv, AdFEnvDec, x0 + cw * 2, 334, 24, "Decay", cw, C.led, false, false, fSec);
    dx::knobCompact(a, t, cv, AdFEnvSus, x0 + cw * 3, 334, 24, "Sustain", cw, C.led, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, AdFEnvRel, x0 + cw * 4, 334, 24, "Release", cw, C.led, false, false, fSec);
    dx::knobCompact(a, t, cv, AdFEnvAttSlope, x0 + cw * 5, 334, 24, "A slope", cw, C.led, false, false, fBip);
    dx::knobCompact(a, t, cv, AdFEnvDecSlope, x0 + cw * 6, 334, 24, "D slope", cw, C.led, false, false, fBip);
    // K-542: four short independent switches: worded switch faces (tinted when on), a group gap apart (K-544)
    dx::toggleTone(a, t, cv, AdFEnvAdaptive, 278, 392, 91, 20, "Adaptive env", false, C.led, 9.2f);
    dx::toggleTone(a, t, cv, AdVelFEnv, 377, 392, 91, 20, "Vel > env", false, C.led, 9.2f);
    dx::toggleTone(a, t, cv, AdResAdaptive, 476, 392, 91, 20, "Adapt width", false, rose, 9.2f);
    dx::toggleTone(a, t, cv, AdResTrack, 575, 392, 91, 20, "Track motion", false, rose, 9.2f);
    dx::valueBarCompact(a, t, cv, AdSeed, 278, 416, 388, 20, "Random seed", C.hot, 9.4f, fInt);
  }
  dusk::card(cv, 680, 230, 332, 216);
  dusk::cardStripe(cv, 680, 230, 332, C.mod);
  {
    char right[48];
    std::snprintf(right, sizeof right, "Unison %d · %s", std::clamp(ai(st, AdUniOrder, 1), 1, 9), choiceName(st, AdUniType).c_str());
    dusk::caption(cv, 688, 237, 316, "UNISON · PITCH · AMP", right, C.mod);
    dx::valueBarCompact(a, t, cv, AdUniOrder, 688, 252, 70, 20, "Unison", C.mod, 9.4f, fInt);
    dx::comboFieldCompact(a, t, cv, AdUniType, 762, 252, 90, 20, nullptr, C.mod, 9.6f);
    // K-542 / K-544: "Vel uni" is a worded switch face, a group gap from the fields beside it
    dx::toggleTone(a, t, cv, AdVelUni, 860, 252, 62, 20, "Vel uni", false, C.mod, 9.2f);
    dx::valueBarCompact(a, t, cv, AdPitch, 930, 252, 74, 20, "Pitch", C.mod, 9.4f, [](double v) { return fmtF(v, "%+.0f"); });
    const float cw = 316.0f / 6.0f, x0 = 688.0f + cw * 0.5f;
    dx::knobCompact(a, t, cv, AdUniSpread, x0, 278, 24, "Pan", cw, C.mod, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, AdUniDetune, x0 + cw, 278, 24, "Detune", cw, C.mod, false, false, [](double v) { return fmtF(v, "%.0f ct"); });
    dx::knobCompact(a, t, cv, AdUniPhase, x0 + cw * 2, 278, 24, "Phase", cw, C.mod, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, AdUniVar, x0 + cw * 3, 278, 24, "Variation", cw, C.mod, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, AdGrit, x0 + cw * 4, 278, 24, "Grit", cw, C.hot, false, false, fBip);
    dx::knobCompact(a, t, cv, AdVibrato, x0 + cw * 5, 278, 24, "Vibrato", cw, C.hot, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, AdAttack, x0, 334, 24, "Attack", cw, C.hot, false, false, fSec);
    dx::knobCompact(a, t, cv, AdDecay, x0 + cw, 334, 24, "Decay", cw, C.hot, false, false, fSec);
    dx::knobCompact(a, t, cv, AdSustain, x0 + cw * 2, 334, 24, "Sustain", cw, C.hot, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, AdRelease, x0 + cw * 3, 334, 24, "Release", cw, C.hot, false, false, fSec);
    dx::knobCompact(a, t, cv, AdPluck, x0 + cw * 4, 334, 24, "Pluck", cw, rose, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, AdPluckTime, x0 + cw * 5, 334, 24, "Pluck time", cw, rose, false, false, fSec);
    const int tg[6] = {AdVelAtt, AdVelRel, AdVelVol, AdPluckMask, AdPluckAlt, AdPluckRel};
    static const char* kT[6] = {"Vel att", "Vel rel", "Vel vol", "Masked", "Alt", "On rel"};
    // K-542: six short independent switches as worded switch faces, a group gap apart (K-544)
    const float tw = (316.0f - 5 * 8.0f) / 6.0f;
    for (int i = 0; i < 6; ++i) dx::toggleTone(a, t, cv, tg[i], 688 + i * (tw + 8.0f), 392, tw, 20, kT[i], false, i < 3 ? C.hot : rose, 9.0f);
    dx::valueBarCompact(a, t, cv, AdFine, 688, 416, 156, 20, "Fine", C.mod, 9.4f, [](double v) { return fmtF(v, "%+.0f ct"); });
    dx::valueBarCompact(a, t, cv, AdDetune, 848, 416, 156, 20, "Partial detune", C.mod, 9.4f, [](double v) { return fmtF(v, "%+.0f ct"); });
  }
  // Row 3: phaser and harmonizer; LFO and glide; effects.
  dusk::card(cv, 8, 454, 332, 186);
  dusk::cardStripe(cv, 8, 454, 332, violet);
  {
    static const char* kSc[2] = {"Oct", "Hz"};
    char right[40];
    std::snprintf(right, sizeof right, "Phaser %d%% · Harm %d%%", static_cast<int>(std::lround(av(st, AdPhMix, 0) * 100)),
                  static_cast<int>(std::lround(av(st, AdHzMix, 0) * 100)));
    dusk::caption(cv, 16, 461, 316, "PHASER · HARMONIZER", right, violet);
    dx::comboFieldCompact(a, t, cv, AdPhType, 16, 476, 86, 20, nullptr, violet, 9.6f);
    ImGui::PushID("psc");
    dx::segSwitchTone(a, t, cv, AdPhScale, 110, 476, 57, 20, kSc, 2, violet, 9.4f);
    ImGui::PopID();
    dx::comboFieldCompact(a, t, cv, AdHzType, 175, 476, 70, 20, nullptr, C.led, 9.6f);
    dx::comboFieldCompact(a, t, cv, AdHzPos, 253, 476, 79, 20, nullptr, C.led, 9.6f);
    const float cw = 316.0f / 6.0f, x0 = 16.0f + cw * 0.5f;
    dx::knobCompact(a, t, cv, AdPhMix, x0, 502, 24, "Phaser", cw, violet, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, AdPhDensity, x0 + cw, 502, 24, "Density", cw, violet, false, false, f2);
    dx::knobCompact(a, t, cv, AdPhOffset, x0 + cw * 2, 502, 24, "Offset", cw, violet, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, AdPhSpeed, x0 + cw * 3, 502, 24, "Motion", cw, violet, false, false, f1);
    dx::knobCompact(a, t, cv, AdHzMix, x0 + cw * 4, 502, 24, "Harm", cw, C.led, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, AdHzWidth, x0 + cw * 5, 502, 24, "Width", cw, C.led, false, false, dx::fmtPct01);
    // K-544: one 4-column grid with group gaps, so the switch faces below line up with the fields above
    dx::valueBarCompact(a, t, cv, AdPhKey, 16, 560, 70, 20, "Key", violet, 9.4f, fBip);
    dx::valueBarCompact(a, t, cv, AdPhWidthLfo, 94, 560, 73, 20, "LFO dens", violet, 9.4f, f1);
    dx::valueBarCompact(a, t, cv, AdHzStrength, 175, 560, 70, 20, "Strength", C.led, 9.4f, dx::fmtPct01);
    dx::valueBarCompact(a, t, cv, AdHzWidthLfo, 253, 560, 79, 20, "LFO harm", C.led, 9.4f, fBip);
    dx::valueBarCompact(a, t, cv, AdLfoPhaser, 16, 584, 70, 20, "LFO ph", violet, 9.4f, fBip);
    dx::toggleTone(a, t, cv, AdVelHarm, 94, 584, 73, 20, "Vel harm", false, C.led, 9.2f);
    dx::toggleTone(a, t, cv, AdVelPluck, 175, 584, 70, 20, "Vel pluck", false, rose, 9.2f);
    dx::toggleTone(a, t, cv, AdVelPorta, 253, 584, 79, 20, "Vel glide", false, C.hot, 9.2f);
  }
  dusk::card(cv, 346, 454, 322, 186);
  dusk::cardStripe(cv, 346, 454, 322, C.hot);
  {
    char right[48];
    std::snprintf(right, sizeof right, "%s · %s", choiceName(st, AdLfoShape).c_str(), fmtF(av(st, AdLfoRate, 5), "%.2f Hz").c_str());
    dusk::caption(cv, 354, 461, 306, "LFO · GLIDE · VOICES", right, C.hot);
    // K-544: the shape box, then the two independent switches, a group gap apart
    dx::comboFieldCompact(a, t, cv, AdLfoShape, 354, 476, 122, 20, "Shape", C.hot, 9.6f);
    dx::toggleTone(a, t, cv, AdLfoGlobal, 484, 476, 84, 20, "Global", true, C.hot, 9.4f);
    dx::toggleTone(a, t, cv, AdLfoTempo, 576, 476, 84, 20, "Tempo", true, C.hot, 9.4f);
    const float cw = 306.0f / 5.0f, x0 = 354.0f + cw * 0.5f;
    dx::knobCompact(a, t, cv, AdLfoRate, x0, 502, 24, "Rate", cw, C.hot, false, false, [](double v) { return fmtF(v, "%.2f Hz"); });
    dx::knobCompact(a, t, cv, AdLfoAttack, x0 + cw, 502, 24, "Fade", cw, C.hot, false, false, fSec);
    dx::knobCompact(a, t, cv, AdLfoPitch, x0 + cw * 2, 502, 24, "LFO pitch", cw, violet, false, false, [](double v) { return fmtF(v, "%.1f st"); });
    dx::knobCompact(a, t, cv, AdTremolo, x0 + cw * 3, 502, 24, "Tremolo", cw, violet, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, AdGlide, x0 + cw * 4, 502, 24, "Glide", cw, C.mod, false, false, fGlide);
    dx::valueBarCompact(a, t, cv, AdVoices, 354, 560, 306, 20, "Voices", C.mod, 9.4f, fInt);
    // (the room beside the name, as dusk::readout lays the two out)
    const float size = cv.font(9.4f), nameW = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0, i18n::tr("LFO routes")).x;
    const std::string routes = routesSummary(st, app().fontMono, size, cv.d(306.0f - 7.0f - 15.0f) - nameW - 1.0f);
    dusk::readout(cv, 354, 584, 306, 20, "LFO routes", routes.c_str(), 0.0f, 0, false, violet);
  }
  dusk::card(cv, 674, 454, 338, 186);
  dusk::cardStripe(cv, 674, 454, 338, rose);
  {
    char right[48];
    std::snprintf(right, sizeof right, "Compressor %s", choiceName(st, AdCompType).c_str());
    dusk::caption(cv, 682, 461, 322, "EFFECTS", right, rose);
    dx::comboFieldCompact(a, t, cv, AdChType, 682, 476, 78, 20, nullptr, C.mod, 9.6f);
    dx::comboFieldCompact(a, t, cv, AdDelType, 764, 476, 78, 20, nullptr, C.hot, 9.6f);
    dx::comboFieldCompact(a, t, cv, AdRevType, 846, 476, 78, 20, nullptr, C.led, 9.6f);
    dx::comboFieldCompact(a, t, cv, AdCompType, 928, 476, 76, 20, nullptr, rose, 9.6f);
    const float cw = 322.0f / 4.0f, x0 = 682.0f + cw * 0.5f;
    dx::knobCompact(a, t, cv, AdFx + FxChorus, x0, 504, 26, "Chorus", cw, C.mod, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, AdFx + FxDelay, x0 + cw, 504, 26, "Delay", cw, C.hot, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, AdFx + FxReverb, x0 + cw * 2, 504, 26, "Reverb", cw, C.led, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, AdComp, x0 + cw * 3, 504, 26, "Comp", cw, rose, false, false, dx::fmtPct01);
    dx::valueBarCompact(a, t, cv, AdFx + FxDelayTime, 764, 562, 78, 20, "Time", C.hot, 9.4f, fSec);
    dx::valueBarCompact(a, t, cv, AdFx + FxDelayFeedback, 764, 586, 78, 20, "Fdbk", C.hot, 9.4f, dx::fmtPct01);
    dx::valueBarCompact(a, t, cv, AdFx + FxRoomSize, 846, 562, 78, 20, "Room", C.led, 9.4f, dx::fmtPct01);
  }
  ImGui::PopID();
}

void partialsPage(App& a, const PluginTarget& t, const PluginState& st, const dusk::Canvas& cv) {
  const auto& C = cv.c;
  const ImU32 violet = theme::litRole(theme::role::kLfo[0]);
  ImGui::PushID("partials");
  dusk::card(cv, 8, 52, 1004, 252);
  dusk::cardStripe(cv, 8, 52, 1004, C.hot);
  dusk::caption(cv, 16, 59, 988, "DRAWN PARTIALS · HARMONIC MASK", "Drag to draw · right-drag to reset", C.textDim);
  char mr[24];
  std::snprintf(mr, sizeof mr, "%d%% mix", static_cast<int>(std::lround(av(st, AdMaskMix, 0) * 100)));
  bars(a, t, cv, st, "drawnBig", AdDrawnBase, kAdDrawn, 16, 74, 640, 170, C.mod, "Partials 1-32 (timbre A)", nullptr, "Partial");
  gsf::live::item("drawnPartials");  // GSF: not "partials" (the page tab of that name)
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Partials 1-32"));  // K-475
  bars(a, t, cv, st, "maskBig", AdMaskBase, kAdMask, 664, 74, 340, 170, C.hot, "Mask 1-12 (repeats every 12 partials)", mr, "Mask step");
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Mask 1-12 (repeats every 12 partials)"));  // K-475
  dx::comboFieldCompact(a, t, cv, AdSpectrumA, 16, 252, 156, 20, "Timbre A", C.mod, 9.6f);
  dx::comboFieldCompact(a, t, cv, AdSpectrumB, 176, 252, 156, 20, "Timbre B", C.hot, 9.6f);
  dx::valueBarCompact(a, t, cv, AdMorph, 336, 252, 156, 20, "Morph", C.hot, 9.4f, dx::fmtPct01);
  dx::valueBarCompact(a, t, cv, AdMorphEnv, 496, 252, 160, 20, "Morph env", C.hot, 9.4f, fBip);
  dx::valueBarCompact(a, t, cv, AdMaskMix, 664, 252, 168, 20, "Mask mix", C.hot, 9.4f, dx::fmtPct01);
  dx::valueBarCompact(a, t, cv, AdMaskLfo, 836, 252, 168, 20, "LFO mask", violet, 9.4f, fBip);
  dx::valueBarCompact(a, t, cv, AdLfoMorph, 16, 276, 156, 20, "LFO morph", violet, 9.4f, fBip);
  dx::valueBarCompact(a, t, cv, AdPartials, 176, 276, 156, 20, "Partials", C.hot, 9.4f, fInt);
  dx::valueBarCompact(a, t, cv, AdTilt, 336, 276, 156, 20, "Tilt", C.hot, 9.4f, [](double v) { return fmtF(v, "%+.1f dB"); });
  dx::valueBarCompact(a, t, cv, AdOddEven, 496, 276, 160, 20, "Odd / even", C.hot, 9.4f, fBip);
  dx::valueBarCompact(a, t, cv, AdStretch, 664, 276, 108, 20, "Prism", C.mod, 9.4f, fBip);
  dx::valueBarCompact(a, t, cv, AdScatter, 776, 276, 112, 20, "Scatter", C.mod, 9.4f, dx::fmtPct01);
  dx::valueBarCompact(a, t, cv, AdSeed, 892, 276, 112, 20, "Seed", C.mod, 9.4f, fInt);
  dusk::card(cv, 8, 312, 640, 328);
  dusk::cardStripe(cv, 8, 312, 640, C.mod);
  dusk::caption(cv, 16, 319, 624, "PARTIALS AND FILTER");
  {
    auto [s0, s1] = dusk::well(cv, 16, 334, 624, 298);
    drawSpectrum(a, t, cv, st, s0, s1);
  }
  dusk::card(cv, 656, 312, 356, 328);
  dusk::cardStripe(cv, 656, 312, 356, C.mod);
  dusk::caption(cv, 664, 319, 340, "CUSTOM TIMBRE TABLE", ai(st, AdSpectrumA, 0) == SpCustom || ai(st, AdSpectrumB, 0) == SpCustom ? "In use" : "Not in use",
                C.mod);
  customTable(cv, st, 664, 334, 340, 264);
  tableButtons(a, t, st, cv, 664, 610, 340);
  ImGui::PopID();
}

void modulationPage(App& a, const PluginTarget& t, const PluginState& st, const dusk::Canvas& cv) {
  const auto& C = cv.c;
  const ImU32 violet = theme::litRole(theme::role::kLfo[0]), rose = theme::litRole(theme::role::kLfo[7]);
  ImGui::PushID("modulation");
  dusk::card(cv, 8, 52, 1004, 214);
  dusk::cardStripe(cv, 8, 52, 1004, violet);
  dusk::caption(cv, 16, 59, 988, "LFO AND ITS ROUTES");
  {
    auto [l0, l1] = dusk::well(cv, 16, 74, 300, 184);
    lfoPreview(cv, st, l0, l1, violet);
  }
  dx::comboFieldCompact(a, t, cv, AdLfoShape, 324, 74, 192, 22, "Shape", violet, 9.6f);  // K-544: group gaps
  dx::toggleTone(a, t, cv, AdLfoGlobal, 524, 74, 96, 22, "Global", true, violet, 9.4f);
  dx::toggleTone(a, t, cv, AdLfoTempo, 628, 74, 96, 22, "Tempo", true, violet, 9.4f);
  dx::knobCompact(a, t, cv, AdLfoRate, 370, 106, 32, "Rate", 92, violet, true, false, [](double v) { return fmtF(v, "%.2f Hz"); });
  dx::knobCompact(a, t, cv, AdLfoAttack, 470, 106, 32, "Fade", 92, violet, false, false, fSec);
  const int routes[8] = {AdLfoPitch, AdLfoCutoff, AdLfoPhaser, AdLfoMorph, AdMaskLfo, AdPhWidthLfo, AdHzWidthLfo, AdTremolo};
  static const char* kR[8] = {"Pitch", "Cutoff", "Phaser", "Morph", "Mask", "Density", "Harm", "Tremolo"};
  const float cw = 680.0f / 8.0f, x0 = 324.0f + cw * 0.5f;
  dusk::caption(cv, 324, 176, 680, "ROUTES");
  for (int i = 0; i < 8; ++i)
    dx::knobCompact(a, t, cv, routes[i], x0 + cw * i, 192, 28, kR[i], cw, i == 7 ? C.hot : violet, false, false,
                    i == 0 ? std::function<std::string(double)>([](double v) { return fmtF(v, "%.1f st"); })
                    : i == 7 ? std::function<std::string(double)>(dx::fmtPct01)
                             : std::function<std::string(double)>(fBip));
  // Envelopes.
  dusk::card(cv, 8, 274, 498, 230);
  dusk::cardStripe(cv, 8, 274, 498, C.hot);
  dusk::caption(cv, 16, 281, 482, "AMPLITUDE ENVELOPE");
  {
    auto [e0, e1] = dusk::well(cv, 16, 296, 482, 120);
    auto n = [](double v, double lo, double hi) { return static_cast<float>(std::log(gl::clampSafe(v, lo, hi) / lo) / std::log(hi / lo)); };
    dx::drawAdsrCurve(cv, e0, e1, n(av(st, AdAttack, 0.005f), 0.001, 10), n(av(st, AdDecay, 0.6f), 0.01, 20), av(st, AdSustain, 0.7f),
                      n(av(st, AdRelease, 0.4f), 0.005, 10), C.hot);
    const float kw = 482.0f / 4.0f, kx = 16.0f + kw * 0.5f;
    dx::knobCompact(a, t, cv, AdAttack, kx, 426, 28, "Attack", kw, C.hot, false, false, fSec);
    dx::knobCompact(a, t, cv, AdDecay, kx + kw, 426, 28, "Decay", kw, C.hot, false, false, fSec);
    dx::knobCompact(a, t, cv, AdSustain, kx + kw * 2, 426, 28, "Sustain", kw, C.hot, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, AdRelease, kx + kw * 3, 426, 28, "Release", kw, C.hot, false, false, fSec);
  }
  dusk::card(cv, 514, 274, 498, 230);
  dusk::cardStripe(cv, 514, 274, 498, C.led);
  dusk::caption(cv, 522, 281, 482, "FILTER ENVELOPE", fSOct(av(st, AdFEnvAmt, 0)).c_str(), C.led);
  {
    auto [e0, e1] = dusk::well(cv, 522, 296, 482, 120);
    auto n = [](double v, double lo, double hi) { return static_cast<float>(std::log(gl::clampSafe(v, lo, hi) / lo) / std::log(hi / lo)); };
    dx::drawAdsrCurve(cv, e0, e1, n(av(st, AdFEnvAtt, 0.005f), 0.001, 10), n(av(st, AdFEnvDec, 0.5f), 0.01, 10), av(st, AdFEnvSus, 0.3f),
                      n(av(st, AdFEnvRel, 0.5f), 0.01, 10), C.led);
    const float kw = 482.0f / 7.0f, kx = 522.0f + kw * 0.5f;
    dx::knobCompact(a, t, cv, AdFEnvAmt, kx, 426, 28, "Amount", kw, C.led, false, false, fSOct);
    dx::knobCompact(a, t, cv, AdFEnvAtt, kx + kw, 426, 28, "Attack", kw, C.led, false, false, fSec);
    dx::knobCompact(a, t, cv, AdFEnvDec, kx + kw * 2, 426, 28, "Decay", kw, C.led, false, false, fSec);
    dx::knobCompact(a, t, cv, AdFEnvSus, kx + kw * 3, 426, 28, "Sustain", kw, C.led, false, false, dx::fmtPct01);
    dx::knobCompact(a, t, cv, AdFEnvRel, kx + kw * 4, 426, 28, "Release", kw, C.led, false, false, fSec);
    dx::knobCompact(a, t, cv, AdFEnvAttSlope, kx + kw * 5, 426, 28, "A slope", kw, C.led, false, false, fBip);
    dx::knobCompact(a, t, cv, AdFEnvDecSlope, kx + kw * 6, 426, 28, "D slope", kw, C.led, false, false, fBip);
  }
  // Velocity routings and voice.
  dusk::card(cv, 8, 512, 1004, 128);
  dusk::cardStripe(cv, 8, 512, 1004, rose);
  dusk::caption(cv, 16, 519, 988, "VELOCITY · VOICE");
  const int vel[8] = {AdVelAtt, AdVelRel, AdVelVol, AdVelFEnv, AdVelPluck, AdVelHarm, AdVelPorta, AdVelUni};
  static const char* kV[8] = {"Attack", "Release", "Volume", "Filter env", "Pluck", "Harmonizer", "Glide", "Unison"};
  const float tw = (988.0f - 7 * 8.0f) / 8.0f;  // K-544: eight independent switches, a group gap apart
  for (int i = 0; i < 8; ++i) dx::toggleTone(a, t, cv, vel[i], 16 + i * (tw + 8.0f), 536, tw, 22, kV[i], true, rose, 9.6f);
  dx::valueBarCompact(a, t, cv, AdGlide, 16, 568, 490, 22, "Glide", C.hot, 9.6f, fGlide);
  dx::valueBarCompact(a, t, cv, AdVoices, 514, 568, 490, 22, "Voices", C.hot, 9.6f, fInt);
  ImGui::PushFont(nullptr, cv.font(10.0f));
  cv.dl->AddText(cv.p(16, 604), C.textDim, "Each switch lets the note's velocity scale that part of the sound.");
  ImGui::PopFont();
  ImGui::PopID();
}

// The per voice read-out's text.
std::string perVoiceText(const PluginState& st) {
  char v[48];
  const int uni = std::clamp(ai(st, AdUniOrder, 1), 1, 9);
  std::snprintf(v, sizeof v, "%d partials \xC2\xB7 %d voices", std::min(ai(st, AdPartials, 128), kAdMaxOsc / uni), std::clamp(ai(st, AdVoices, 8), 1, 16));
  return v;
}
// The top bar's controls after its page tabs: Voice mode and Volume (cw wide each), the per voice read-out (rw wide;
// none when 0) and the meter, from design x0 at y 15 (22 tall). The bar places them from 330 (168 wide, a 302 px
// read-out); the B2 header's row from 0, narrower in a narrow window.
void topControls(App& a, const PluginTarget& t, const dusk::Canvas& cv, const PluginState& st, float x0, float cw, float rw) {
  ImGui::PushID("top");
  dx::comboFieldCompact(a, t, cv, AdPlayMode, x0, 15, cw, 22, "Voice mode", cv.c.hot, 9.6f);
  dx::valueBarCompact(a, t, cv, AdVolume, x0 + cw + 6, 15, cw, 22, "Volume", cv.c.led, 9.6f, dx::fmtPct01);
  ImGui::PopID();
  float mx = x0 + 2 * cw + 14;
  if (rw > 0) {
    dusk::readout(cv, mx, 15, rw, 22, "Per voice", perVoiceText(st).c_str(), 0.0f, 0, false, cv.c.text);
    mx += rw + 8;
  }
  dusk::meterBar(cv, mx, 13, 14, 26, dusk::tapPeakDb(t.tap(a)));
}
const char* const kPageNames[3] = {"Synth", "Partials", "Modulation"};
const char* const kPageHints[3] = {"Every control of the synth", "Drawn partials and mask at full size, the custom timbre table",
                                   "The LFO and its routes, both envelopes, velocity routings"};
// B2: the top bar's controls on the plugin header row, its pages in the header's strip. In a window too narrow for
// them beside the page tabs the fields narrow and the read-out is left out (its text is then in the header's menu).
pui::HeaderParts additiveHeader(App&, const PluginTarget&) {
  pui::HeaderParts p;
  p.pages.assign(kPageNames, kPageNames + 3);
  p.pageHints.assign(kPageHints, kPageHints + 3);
  const bool full = 168 * 2 + 14 + 220 + 8 + 14 <= hb2::stripRoom(p.pages);
  const float cw = full ? 168.0f : 130.0f, rw = full ? 220.0f : 0.0f;
  hb2::Row()
      .slot(0, 2 * cw + 14 + (rw > 0 ? rw + 8 : 0) + 14, 15, 22,
            [cw, rw](App& a, const PluginTarget& t, const dusk::Canvas& cv) {
              const PluginState* sp = t.state(a.doc.song());
              if (sp) topControls(a, t, cv, *sp, 0, cw, rw);
            })
      .into(p);
  if (!full)
    p.menuItems = [](App& a, const PluginTarget& t) {
      const PluginState* sp = t.state(a.doc.song());
      if (!sp) return;
      ImGui::Separator();
      ImGui::TextDisabled("%s: %s", i18n::tr("Per voice"), perVoiceText(*sp).c_str());
    };
  return p;
}
const pui::HeaderPartsReg kAdditiveHeader("gl.additive", additiveHeader);

}  // namespace

void drawAdditive(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  ImGui::PushID("gl.additive");
  // B2: under the plugin header the top bar is the header's (its pages in the strip, its controls on the row:
  // additiveHeader) and is left out; drawn alone (a device chain card) the editor keeps its bar.
  const bool hdr = pui::headerDrawn(t);
  hb2::trace(t, "gl.additive", !hdr);
  const dusk::Canvas cv = dusk::begin(width, kW, kH, hdr ? 44.0f : 0.0f);
  const auto& C = cv.c;
  int& page = pageOf(t);
  page = std::clamp(page, 0, 2);
  const ImU32 mark = icons::wordmark::markColour("gl.additive");
  const ImU32 family = mark ? theme::lit(mark) : C.mod;
  if (!hdr) {
    dusk::card(cv, 8, 8, 1004, 36);
    dusk::pageTabs(cv, "##pages", kPageNames, 3, &page, family, 13, 13, false, 0.0f, kPageHints);
    topControls(a, t, cv, st, 330, 168, 302);
  }
  if (page == 0) synthPage(a, t, st, cv);
  else if (page == 1) partialsPage(a, t, st, cv);
  else modulationPage(a, t, st, cv);
  dusk::end(cv);
  ImGui::PopID();
}


}  // namespace gl::packs::models
