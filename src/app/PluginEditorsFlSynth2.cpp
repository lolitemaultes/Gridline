// Gridline — J-19 reference-family instrument editors, part 2:
//   FM Synth  → 4-operator FM panel (operator columns with coarse / fine /
//               velocity wheels, envelope display, envelope wheels; misc
//               column; keyboard strip), extended to four operators + algorithm.
//   Sampler   → channel sampler pages (sample · envelope · misc) in the
//               reference family look (no plugin form exists for it).
//   Granular  → granulizer panel (392 wide: grains · effects · transients ·
//               time · voice · wave scope).
//   MIDI Out  → output fields, the 3 × 3 controller page and the bend / velocity row
//               on one three-column grid (Dusk Grid); Hardware Insert on the same grid.
#include "app/GsfLive.h"
#include "../core/Motion.h"  // K-475 A1
#include <array>
#include <cfloat>
#include <filesystem>
#include <map>
#include "UrlImportUi.h"
#include "../engine/EffectsHw.h"
#include "../core/I18n.h"
#include "../engine/Dsp.h"
#include "../engine/ClipSource.h"
#include "../engine/TimeStretch.h"
#include "DuskGridUi.h"
#include "DuskRowsUi.h"
#include "HeaderPartsTable.h"
#include "PluginEditorsB2.h"
#include "PluginEditorsFlSynth.h"
#include "SamplerDuskUi.h"
#include "WarpWave.h"
#include "../core/SampleWarp.h"
#include "../core/ClampSafe.h"
#include "../core/KeyCaps.h"

namespace gl {

using namespace pp;

namespace {

using namespace ed;
using namespace flsyn;

// ======================================================================= FM Synth
// K-401 Batch 2 Option A: algorithm matrix and harmonics (940 x 660 Dusk Grid).
// Preserves all 74 real parameters (10 Global/LFO/Algorithm + 4 Operators x 16 params).
struct FmUiState {
  float savedLvl[kFmOps] = {1.0f, 0.55f, 0.30f, 0.20f};
  int focusOp = 0;
};
std::map<uint64_t, FmUiState> fmUi;

constexpr uint8_t kFmAlgoMods[8][4] = {
    {2, 4, 8, 0},   // 0: 4->3->2->1
    {2, 12, 0, 0},  // 1: (3+4)->2->1
    {10, 4, 0, 0},  // 2: 3->2->1 + 4->1
    {6, 0, 8, 0},   // 3: 4->3->1 + 2->1
    {2, 0, 8, 0},   // 4: 4->3 + 2->1
    {8, 8, 8, 0},   // 5: 4->(1,2,3)
    {0, 0, 8, 0},   // 6: 4->3 + 2 + 1
    {0, 0, 0, 0},   // 7: 1+2+3+4
};
constexpr uint8_t kFmAlgoCarriers[8] = {0b0001, 0b0001, 0b0001, 0b0001, 0b0101, 0b0111, 0b0111, 0b1111};
const char* const kFmAlgoShort[8] = {"4\xE2\x86\x92""3\xE2\x86\x92""2\xE2\x86\x92""1", "(3+4)\xE2\x86\x92""2\xE2\x86\x92""1",
                                     "3\xE2\x86\x92""2\xE2\x86\x92""1 + 4\xE2\x86\x92""1", "4\xE2\x86\x92""3\xE2\x86\x92""1 + 2\xE2\x86\x92""1",
                                     "4\xE2\x86\x92""3 + 2\xE2\x86\x92""1", "4\xE2\x86\x92""(1,2,3)",
                                     "4\xE2\x86\x92""3 + 2 + 1", "1+2+3+4"};

double fmOpWaveSample(double ph, double w) {
  ph -= std::floor(ph);
  if (w <= 0.001) return std::sin(dsp::kTwoPi * ph);
  const double knee = 0.5 - 0.45 * w;
  const double p = ph < knee ? (ph / knee) * 0.5 : 0.5 + ((ph - knee) / (1.0 - knee)) * 0.5;
  return std::sin(dsp::kTwoPi * p);
}

std::string fmFmtTime(double sec) {
  char b[24];
  if (sec < 0.995) std::snprintf(b, sizeof b, "%.0f ms", sec * 1000.0);
  else if (sec < 9.95) std::snprintf(b, sizeof b, "%.1f s", sec);
  else std::snprintf(b, sizeof b, "%.0f s", sec);
  return b;
}

std::string fmFmtPct(double v) {
  char b[16];
  std::snprintf(b, sizeof b, "%d%%", static_cast<int>(std::lround(v * 100.0)));
  return b;
}

std::string fmFmtSignedPct(double v) {
  const int p = static_cast<int>(std::lround(v * 100.0));
  char b[16];
  if (p == 0) std::snprintf(b, sizeof b, "0%%");
  else std::snprintf(b, sizeof b, "%+d%%", p);
  return b;
}

std::string fmFmtPan(double v) {
  const int p = static_cast<int>(std::lround(v * 100.0));
  char b[16];
  if (std::abs(p) < 2) return "C";
  std::snprintf(b, sizeof b, "%d%c", std::abs(p), p < 0 ? 'L' : 'R');
  return b;
}

std::string fmFmtCents(double v) {
  const int c = static_cast<int>(std::lround(v));
  char b[16];
  if (c == 0) std::snprintf(b, sizeof b, "0 ct");
  else std::snprintf(b, sizeof b, "%+d ct", c);
  return b;
}

std::string fmFmtOffset(double v) {
  char b[20];
  if (std::fabs(v) < 0.05) return "0 Hz";
  if (std::fabs(v) >= 9.95) std::snprintf(b, sizeof b, "%+.0f Hz", v);
  else std::snprintf(b, sizeof b, "%+.1f Hz", v);
  return b;
}

void fmBadge(const dusk::Canvas& cv, float x, float y, float w, float h, const char* text, ImU32 col) {
  dusk::plainReadout(cv, x, y, w, h, nullptr, text, col, 9.0f, false, 2.0f);  // K-536: read-only, so no lit edge
}

void fmRule(const dusk::Canvas& cv, float x, float y, float w) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y);
  cv.dl->AddLine(p0, p1, cv.c.cardBorder, 1.0f);
  cv.dl->AddLine(ImVec2(p0.x, p0.y + 1.0f), ImVec2(p1.x, p1.y + 1.0f), cv.c.cardSheen, 1.0f);
}

// Disabled Dusk Grid knob for Op 1 Thru (J-92: carrier in every algorithm, still bound for audit).
void fmDisabledKnob(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float cx, float y, float diam, const char* label,
                    const char* valueText, float cellW, const char* hintText) {
  const ParamId pid = t.pid(param);
  ImGui::PushID(param);
  const float r = cv.d(diam * 0.5f);
  const ImVec2 center = cv.p(cx, y + diam * 0.5f);
  const ImVec2 p0(center.x - r, center.y - r);
  ImGui::SetCursorScreenPos(p0);
  ImGui::BeginDisabled();
  ImGui::InvisibleButton("##dk_dis", ImVec2(r * 2.0f, r * 2.0f));
  pui::devItemHere(pid);
  ImGui::EndDisabled();
  if (ImGui::IsMouseHoveringRect(p0, ImVec2(center.x + r, center.y + r + cv.d(28.0f)))) a.setHint(hintText);
  constexpr float kPi = 3.14159265f;
  const float a0 = kPi * 0.75f, a1 = kPi * 2.25f;
  const float th = cv.d(2.2f), rr = r - th * 0.5f, cr = r * 0.71f;
  cv.dl->PathArcTo(center, rr, a0, a1, 28);
  cv.dl->PathStroke(cv.c.knobRail, 0, th);
  cv.dl->AddCircleFilled(center, cr, theme::mix(cv.c.knobCapBot, cv.c.wellBg, 0.35f), 24);
  cv.dl->AddCircle(center, cr, cv.c.fieldBorder, 24, 1.0f);
  cv.dl->AddLine(ImVec2(center.x + std::cos(a0) * cr * 0.24f, center.y + std::sin(a0) * cr * 0.24f),
                 ImVec2(center.x + std::cos(a0) * cr * 0.80f, center.y + std::sin(a0) * cr * 0.80f), cv.c.textFaint, cv.d(1.6f));
  const float cw = cv.d(cellW), lx0 = center.x - cw * 0.5f;
  const ImVec2 lp = cv.p(cx - cellW * 0.5f, y + diam + 3.0f);
  cv.dl->PushClipRect(ImVec2(lx0 - 1.0f, lp.y - 1.0f), ImVec2(lx0 + cw + 1.0f, lp.y + cv.d(29.0f)), true);
  ImGui::PushFont(nullptr, cv.font(10.0f));
  const ImVec2 lsz = ui::TextSizeExact(label);
  cv.dl->AddText(ImVec2(lx0 + std::max(0.0f, (cw - lsz.x) * 0.5f), lp.y), cv.c.textFaint, label);
  ImGui::PopFont();
  ImGui::PushFont(app().fontMono, cv.font(9.8f));
  const ImVec2 vsz = ui::TextSizeExact(valueText);
  cv.dl->AddText(ImVec2(lx0 + std::max(0.0f, (cw - vsz.x) * 0.5f), lp.y + cv.d(13.0f)), cv.c.textFaint, valueText);
  ImGui::PopFont();
  cv.dl->PopClipRect();
  ImGui::PopID();
}

std::string fmOpRoleText(int algo, int o) {
  algo = std::clamp(algo, 0, 7);
  const bool carrier = (kFmAlgoCarriers[algo] & (1 << o)) != 0;
  if (carrier) return o == 3 ? "CARR\xC2\xB7""FB" : "CARRIER";
  if (o == 3) {
    // Check targets for OP 4
    int nt = 0;
    for (int dst = 0; dst < 4; ++dst)
      if (kFmAlgoMods[algo][dst] & (1 << 3)) ++nt;
    if (nt == 3) return "MOD\xC2\xB7""1-3";
    return "MOD\xC2\xB7""FB";
  }
  int dst = -1;
  for (int d = 0; d < 4; ++d)
    if (kFmAlgoMods[algo][d] & (1 << o)) dst = d + 1;
  if (dst > 0) return "MOD \xE2\x86\x92 " + std::to_string(dst);
  return "MOD";
}

void drawFmAlgoMatrix(App& a, const dusk::Canvas& cv, ImVec2 p0, ImVec2 p1, int algo, const float* ratios, const float* levels, const float* thrus,
                      const bool* fixed, float fb, const ImU32* opCol, int& focusOp) {
  const auto& C = cv.c;
  algo = std::clamp(algo, 0, 7);
  const float ww = p1.x - p0.x, hh = p1.y - p0.y;
  int depth[4] = {0, 0, 0, 0};
  for (int it = 0; it < 4; ++it)
    for (int o = 0; o < 4; ++o)
      for (int m = 0; m < 4; ++m)
        if (kFmAlgoMods[algo][o] & (1 << m)) depth[m] = std::max(depth[m], depth[o] + 1);
  int perDepth[4] = {0, 0, 0, 0}, slot[4] = {0, 0, 0, 0};
  for (int o = 0; o < 4; ++o) slot[o] = perDepth[depth[o]]++;
  int maxD = 0;
  for (int d : depth) maxD = std::max(maxD, d);

  // three boxes on the bus stand closer together: "OUT BUS" needs its place at their right
  const float padX = cv.d(perDepth[depth[3]] >= 4 ? 18.0f : perDepth[0] == 3 ? 38.0f : 26.0f);
  const float padTop = cv.d(maxD >= 3 ? 16.0f : 22.0f);
  const float padBot = cv.d(22.0f);
  const float spanY = std::max(cv.d(20.0f), hh - padTop - padBot);
  const float busY = p1.y - cv.d(8.0f);

  ImVec2 pos[4];
  for (int o = 0; o < 4; ++o) {
    const float x = p0.x + padX + (ww - padX * 2.0f) * (static_cast<float>(slot[o]) + 0.5f) / static_cast<float>(std::max(1, perDepth[depth[o]]));
    const float y = maxD == 0 ? (p0.y + padTop + spanY * 0.48f) : (p1.y - padBot - (static_cast<float>(depth[o]) / static_cast<float>(maxD)) * spanY);
    pos[o] = ImVec2(x, y);
  }
  // Keep OP 4 shifted slightly left if it sits on the far right with 4 wide so FB arc stays comfortably inside well
  if (perDepth[depth[3]] >= 4) {
    for (int o = 0; o < 4; ++o) pos[o].x -= cv.d(7.0f);
  }
  const float nw = cv.d(perDepth[depth[3]] >= 4 ? 40.0f : 44.0f);
  const float nh = cv.d(maxD >= 3 ? 21.0f : 24.0f);

  // Output bus bar
  cv.dl->AddLine(ImVec2(p0.x + cv.d(14.0f), busY), ImVec2(p1.x - cv.d(14.0f), busY), C.gridLine, cv.d(1.4f));
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  const ImVec2 obs = ui::TextSizeExact("OUT BUS");
  cv.dl->AddText(ImVec2(p1.x - cv.d(14.0f) - obs.x, busY - obs.y - cv.d(2.0f)), C.textFaint, "OUT BUS");
  ImGui::PopFont();

  // Modulation edges
  for (int o = 0; o < 4; ++o) {
    for (int m = 0; m < 4; ++m) {
      if (kFmAlgoMods[algo][o] & (1 << m)) {
        const ImVec2 a0 = pos[m], a1 = pos[o];
        const float wLine = cv.d(1.3f + std::clamp(levels[m], 0.0f, 1.0f) * 1.9f);
        const ImU32 ec = theme::withAlpha(opCol[m], levels[m] > 0.001f ? 0.85f : 0.30f);
        cv.dl->AddLine(a0, a1, ec, wLine);
        cv.dl->AddCircleFilled(ImVec2((a0.x + a1.x) * 0.5f, (a0.y + a1.y) * 0.5f), cv.d(2.5f), ec, 12);
      }
    }
  }

  // Op 4 self-feedback loop arc
  {
    const ImVec2 f = pos[3];
    const float fr = cv.d(10.0f);
    const ImVec2 c0(f.x + nw * 0.5f, f.y - cv.d(3.0f));
    const ImVec2 c1(f.x + nw * 0.5f + fr * 1.9f, f.y - fr * 1.7f);
    const ImVec2 c2(f.x + nw * 0.5f + fr * 1.9f, f.y + fr * 1.4f);
    const ImVec2 c3(f.x + nw * 0.5f, f.y + cv.d(4.0f));
    const ImU32 fbc = theme::withAlpha(opCol[3], 0.65f + 0.35f * std::clamp(fb, 0.0f, 1.0f));
    cv.dl->AddBezierCubic(c0, c1, c2, c3, fbc, cv.d(1.4f + fb * 1.1f), 16);
    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    cv.dl->AddText(ImVec2(f.x + nw * 0.5f + fr * 1.55f, f.y - cv.d(4.5f)), fbc, "FB");
    ImGui::PopFont();
  }

  // Carrier stems, thru stems, and clickable operator nodes
  for (int o = 0; o < 4; ++o) {
    const ImVec2 c = pos[o];
    const bool carrier = (kFmAlgoCarriers[algo] & (1 << o)) != 0;
    const bool active = levels[o] > 0.001f;
    if (carrier) {
      cv.dl->AddLine(ImVec2(c.x, c.y + nh * 0.5f), ImVec2(c.x, busY), theme::withAlpha(opCol[o], active ? 0.90f : 0.30f), cv.d(2.0f));
    } else if (thrus[o] > 0.015f) {
      dusk::dashedLine(cv.dl, ImVec2(c.x - nw * 0.35f, c.y + nh * 0.5f), ImVec2(c.x - nw * 0.35f, busY), theme::withAlpha(opCol[o], 0.55f),
                       cv.d(2.5f), cv.d(2.5f), cv.d(1.1f));
    }
    const ImVec2 r0(c.x - nw * 0.5f, c.y - nh * 0.5f), r1(c.x + nw * 0.5f, c.y + nh * 0.5f);
    ImGui::PushID(3100 + o);
    ImGui::SetCursorScreenPos(r0);
    const bool opnodeHit = ImGui::InvisibleButton("##opnode", ImVec2(nw, nh)); gsf::live::item(("operators/operator[#operator:" + std::to_string(o + 1) + "]/node").c_str()); if (opnodeHit) focusOp = o;
    const bool hov = ImGui::IsItemHovered();
    if (hov) a.setHint(keycaps::fill(carrier ? i18n::N_("Operator %s (Carrier) · click to highlight card") : i18n::N_("Operator %s (Modulator) · click to highlight card"), {std::to_string(o + 1)}));
    ImGui::PopID();

    const ImU32 fill = carrier ? theme::mix(C.wellBg, opCol[o], C.dark ? 0.18f : 0.14f) : theme::mix(C.wellBg, C.cardTop, 0.70f);
    const ImU32 stroke = theme::withAlpha(opCol[o], (active || hov || focusOp == o) ? 0.95f : 0.45f);
    cv.dl->AddRectFilled(r0, r1, fill, cv.d(4.0f));
    cv.dl->AddRect(r0, r1, stroke, cv.d(4.0f), 0, cv.d(carrier || focusOp == o ? 1.7f : 1.2f));

    char topTxt[10], botTxt[14];
    std::snprintf(topTxt, sizeof topTxt, "OP %d", o + 1);
    if (fixed[o]) std::snprintf(botTxt, sizeof botTxt, "%.0fHz", ratios[o] * 100.0f);
    else std::snprintf(botTxt, sizeof botTxt, "%.1f\xC3\x97", ratios[o]);
    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.0f), r0, ImVec2(r1.x, c.y + cv.d(1.0f)), carrier ? C.textHi : opCol[o], topTxt);
    ImGui::PopFont();
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.0f), ImVec2(r0.x, c.y - cv.d(1.0f)), r1, C.textDim, botTxt);
    ImGui::PopFont();
    if (a11ytree::collecting()) {  // K-475 A8c: the operator's node (by id, named once its texts are known)
      ImGui::PushID(3100 + o);
      const ImGuiID nodeItem = ImGui::GetID("##opnode");
      ImGui::PopID();
      a11ytree::nodeFor(nodeItem, a11y::Role::Button, std::string(i18n::tr("Operator")) + " " + std::to_string(o + 1),
                        std::string(i18n::tr(carrier ? "Carrier" : "Modulator")) + ", " + botTxt);
    }
  }
}

void drawFmOpWavePreview(const dusk::Canvas& cv, ImVec2 p0, ImVec2 p1, float wave, float phase, ImU32 col) {
  const float w = p1.x - p0.x, h = p1.y - p0.y;
  const float padX = cv.d(4.0f), midY = (p0.y + p1.y) * 0.5f, amp = h * 0.36f;
  dusk::dashedLine(cv.dl, ImVec2(p0.x + padX, midY), ImVec2(p1.x - padX, midY), cv.c.gridLine, cv.d(2.0f), cv.d(3.0f));
  constexpr int N = 56;
  ImVec2 pts[N + 1];
  for (int i = 0; i <= N; ++i) {
    const double u = static_cast<double>(i) / static_cast<double>(N);
    const double v = fmOpWaveSample(u + static_cast<double>(phase), static_cast<double>(wave));
    pts[i] = ImVec2(p0.x + padX + static_cast<float>(u) * (w - padX * 2.0f), midY - static_cast<float>(v) * amp);
  }
  dusk::fillUnder(cv.dl, pts, N + 1, midY, col, 0.24f, 0.0f, p0.y + cv.d(3.0f));
  dusk::glowPoly(cv.dl, pts, N + 1, col, cv.d(1.5f), cv.c.dark);
  if (phase > 0.01f) {
    const float px = p0.x + padX + std::clamp(phase, 0.0f, 1.0f) * (w - padX * 2.0f);
    dusk::dashedLine(cv.dl, ImVec2(px, p0.y + cv.d(3.0f)), ImVec2(px, p1.y - cv.d(3.0f)), theme::withAlpha(cv.c.hot, 0.75f), cv.d(2.0f), cv.d(2.0f));
  }
}

void drawFmOpAdsrPreview(const dusk::Canvas& cv, ImVec2 p0, ImVec2 p1, float att, float dec, float sus, float rel, float initLvl, ImU32 col) {
  const float pad = cv.d(5.0f), x0 = p0.x + pad, x1 = p1.x - pad;
  const float bot = p1.y - pad, top = p0.y + cv.d(6.0f), uw = std::max(1.0f, x1 - x0);
  dusk::dashedLine(cv.dl, ImVec2(x0, bot), ImVec2(x1, bot), cv.c.gridLine, cv.d(2.0f), cv.d(3.0f));
  dusk::dashedLine(cv.dl, ImVec2(x0, (top + bot) * 0.5f), ImVec2(x1, (top + bot) * 0.5f), cv.c.gridSub, cv.d(2.0f), cv.d(3.0f));
  auto tNorm = [](double sec) { return static_cast<float>(std::log10(1.0 + sec * 35.0) / std::log10(351.0)); };
  const float an = std::max(0.03f, tNorm(att) * 0.28f);
  const float dn = std::max(0.06f, tNorm(dec) * 0.30f);
  const float rn = std::max(0.06f, tNorm(rel) * 0.28f);
  const float span = std::max(1.0f, an + dn + 0.22f + rn);
  const float xa = x0 + uw * (an / span);
  const float xd = xa + uw * (dn / span);
  const float xs = xd + uw * (0.22f / span);
  const float xr = std::min(x1, xs + uw * (rn / span));
  const float yInit = bot - (bot - top) * std::clamp(initLvl, 0.0f, 1.0f);
  const float ys = bot - (bot - top) * std::clamp(sus, 0.0f, 1.0f);
  ImVec2 pts[5] = {ImVec2(x0, yInit), ImVec2(xa, top), ImVec2(xd, ys), ImVec2(xs, ys), ImVec2(xr, bot)};
  if (initLvl > 0.01f) dusk::dashedLine(cv.dl, ImVec2(x0, bot), ImVec2(x0, yInit), col, cv.d(2.0f), cv.d(2.0f), cv.d(1.4f));
  dusk::fillUnder(cv.dl, pts, 5, bot, col, 0.24f, 0.0f, top);
  dusk::glowPoly(cv.dl, pts, 5, col, cv.d(1.55f), cv.c.dark);
  for (int i = 1; i <= 3; ++i) {
    cv.dl->AddCircleFilled(pts[i], cv.d(2.3f), cv.c.wellBg, 12);
    cv.dl->AddCircle(pts[i], cv.d(2.3f), col, 12, cv.d(1.4f));
  }
}

void editorFmFl(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  FmUiState& ui = fmUi[t.key()];
  constexpr float kFmW = 940.0f, kFmH = 660.0f;
  const dusk::Canvas cv = dusk::begin(width, kFmW, kFmH);
  const auto& C = cv.c;
  const ImU32 opViolet = theme::litRole(theme::role::kLfo[0]);
  const ImU32 opCol[kFmOps] = {C.hot, C.mod, C.led, opViolet};

  // Snapshot operator parameters for visualisers
  const int algo = std::clamp(ival(st, FmAlgorithm), 0, 7);
  const float fb = val(st, FmFeedback, 0.1f);
  const int voices = std::clamp(static_cast<int>(std::lround(val(st, FmVoices, 8.0f))), 1, 16);
  const float oct = std::round(val(st, FmOctave, 0.0f));
  const float lfoRate = val(st, FmLfoRate, 5.0f);
  const float vibrato = val(st, FmVibrato, 0.0f);
  const float lfoIdx = val(st, FmLfoIndex, 0.0f);

  float ratios[kFmOps], fines[kFmOps], lvls[kFmOps], waves[kFmOps], phases[kFmOps], thrus[kFmOps], pans[kFmOps], keyScls[kFmOps], inits[kFmOps];
  bool fixeds[kFmOps];
  const float defRatios[kFmOps] = {1.0f, 1.0f, 2.0f, 3.5f};
  const float defLvls[kFmOps] = {1.0f, 0.55f, 0.30f, 0.20f};
  for (int o = 0; o < kFmOps; ++o) {
    ratios[o] = val(st, fmParam(o, FmRatio), defRatios[o]);
    fines[o] = val(st, fmParam(o, FmFine), 0.0f);
    lvls[o] = val(st, fmParam(o, FmLevel), defLvls[o]);
    waves[o] = val(st, fmExt(o, FmWave), 0.0f);
    fixeds[o] = bval(st, fmExt(o, FmFixed));
    phases[o] = val(st, fmExt(o, FmPhase), 0.0f);
    thrus[o] = val(st, fmExt(o, FmThru), 0.0f);
    pans[o] = val(st, fmExt(o, FmPan), 0.0f);
    keyScls[o] = val(st, fmExt(o, FmKeyScale), 0.0f);
    inits[o] = val(st, fmExt(o, FmInit), 0.0f);
  }

  // ---- Row 1: Hero Visualiser Deck (y = 10..208, h = 198)
  // Card 1: Algorithm Matrix (x=12, w=308)
  dusk::card(cv, 12, 10, 308, 198, true);
  {
    char algBuf[48];
    std::snprintf(algBuf, sizeof algBuf, "ALG %d \xC2\xB7 %s", algo + 1, kFmAlgoShort[algo]);
    dusk::caption(cv, 22, 18, 288, "ALGORITHM MATRIX", algBuf, C.hot);
  }
  static const char* const kAlgNums[8] = {"1", "2", "3", "4", "5", "6", "7", "8"};
  dusk::segSwitch(a, t, cv, FmAlgorithm, 22, 34, 288, 20, kAlgNums, 8, 9.8f);
  {
    auto [ap0, ap1] = dusk::well(cv, 22, 60, 288, 138);
    drawFmAlgoMatrix(a, cv, ap0, ap1, algo, ratios, lvls, thrus, fixeds, fb, opCol, ui.focusOp);
  }

  // Card 2: FM Output & Harmonic Spectrum (x=328, w=336)
  dusk::card(cv, 328, 10, 336, 198);
  dusk::caption(cv, 338, 18, 316, "OUTPUT & HARMONICS");
  {
    // Compute real parameter-driven 2-cycle FM composite waveform + 28-partial DFT on UI thread
    constexpr int kN = 192;
    float samples[kN];
    double last4 = 0.0;
    const double modScale = 1.0 - static_cast<double>(lfoIdx) * 0.35;
    float peak = 0.25f;
    for (int i = 0; i < kN; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(kN);
      double out[kFmOps] = {0, 0, 0, 0};
      for (int o = kFmOps - 1; o >= 0; --o) {
        double pm = 0.0;
        if (o == 3) pm += last4 * static_cast<double>(fb) * 0.45;
        for (int m = 0; m < kFmOps; ++m)
          if (kFmAlgoMods[algo][o] & (1 << m)) pm += out[m] * 0.52 * modScale;
        const double effR = fixeds[o] ? std::clamp(ratios[o] * 100.0 / 261.6256, 0.25, 10.0)
                                      : std::min(10.0, ratios[o] * std::pow(2.0, fines[o] / 1200.0));
        const double ph = u * 2.0 * effR + static_cast<double>(phases[o]) + pm;
        out[o] = fmOpWaveSample(ph, waves[o]) * static_cast<double>(lvls[o]);
        if (o == 3) last4 = out[3];
      }
      double mix = 0.0;
      int nc = 0;
      for (int o = 0; o < kFmOps; ++o) {
        if (kFmAlgoCarriers[algo] & (1 << o)) {
          mix += out[o];
          ++nc;
        } else if (thrus[o] > 0.001f) {
          mix += out[o] * static_cast<double>(thrus[o]) * 0.65;
        }
      }
      samples[i] = static_cast<float>(mix / std::max(1, nc));
      peak = std::max(peak, std::fabs(samples[i]));
    }
    const float invPeak = 1.0f / std::max(0.25f, peak);
    for (int i = 0; i < kN; ++i) samples[i] = std::clamp(samples[i] * invPeak, -1.0f, 1.0f);

    // Waveform well (338, 34, 316, 80)
    auto [wp0, wp1] = dusk::well(cv, 338, 34, 316, 80);
    const float ww = wp1.x - wp0.x, wh = wp1.y - wp0.y;
    const float padX = cv.d(5.0f), padT = cv.d(15.0f);
    const float cy = wp0.y + padT + (wh - padT - cv.d(4.0f)) * 0.5f;
    const float amp = (wh - padT - cv.d(4.0f)) * 0.42f;
    dusk::dashedLine(cv.dl, ImVec2(wp0.x + padX, cy), ImVec2(wp1.x - padX, cy), C.gridLine, cv.d(2.0f), cv.d(3.5f));
    for (float u : {0.25f, 0.50f, 0.75f})
      cv.dl->AddLine(ImVec2(wp0.x + ww * u, wp0.y + padT), ImVec2(wp0.x + ww * u, wp1.y - cv.d(4.0f)), C.gridSub, 1.0f);
    ImVec2 wPts[kN];
    for (int i = 0; i < kN; ++i) {
      const float x = wp0.x + padX + (static_cast<float>(i) / static_cast<float>(kN - 1)) * (ww - padX * 2.0f);
      wPts[i] = ImVec2(x, cy - samples[i] * amp);
    }
    dusk::fillUnder(cv.dl, wPts, kN, cy, C.hot, 0.26f, 0.0f, wp0.y + padT);
    dusk::glowPoly(cv.dl, wPts, kN, C.hot, cv.d(1.65f), C.dark);
    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    cv.dl->AddText(ImVec2(wp0.x + cv.d(7.0f), wp0.y + cv.d(3.0f)), C.textFaint, "FM COMPOSITE \xC2\xB7 2 CYCLES");
    ImGui::PopFont();
    {
      const double refHz = 261.6256 * std::pow(2.0, static_cast<double>(oct));
      char hzBuf[32];
      std::snprintf(hzBuf, sizeof hzBuf, "C%d \xC2\xB7 %.1f Hz", 4 + static_cast<int>(oct), refHz);
      ImGui::PushFont(app().fontMono, cv.font(9.0f));
      const ImVec2 hs = ui::TextSizeExact(hzBuf);
      cv.dl->AddText(ImVec2(wp1.x - cv.d(7.0f) - hs.x, wp0.y + cv.d(3.0f)), C.textDim, hzBuf);
      ImGui::PopFont();
    }

    // 28-Partial Harmonic Spectrum well (338, 120, 316, 78)
    auto [sp0, sp1] = dusk::well(cv, 338, 120, 316, 78);
    const float sw = sp1.x - sp0.x, sh = sp1.y - sp0.y;
    const float sPadL = cv.d(6.0f), sPadR = cv.d(6.0f), sPadT = cv.d(16.0f), sPadB = cv.d(13.0f);
    const float maxBarH = std::max(cv.d(4.0f), sh - sPadT - sPadB);
    const float baseY = sp1.y - sPadB;
    dusk::dashedLine(cv.dl, ImVec2(sp0.x + sPadL, baseY), ImVec2(sp1.x - sPadR, baseY), C.gridLine, cv.d(2.0f), cv.d(3.5f));
    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    cv.dl->AddText(ImVec2(sp0.x + cv.d(7.0f), sp0.y + cv.d(3.0f)), C.textFaint, "BESSEL SIDEBAND HARMONICS");
    ImGui::PopFont();
    {
      char infoBuf[32];
      std::snprintf(infoBuf, sizeof infoBuf, "FB %d%% \xC2\xB7 IDX +%d%%", static_cast<int>(std::lround(fb * 100.0f)),
                    static_cast<int>(std::lround(lfoIdx * 100.0f)));
      ImGui::PushFont(app().fontMono, cv.font(9.0f));
      const ImVec2 is = ui::TextSizeExact(infoBuf);
      cv.dl->AddText(ImVec2(sp1.x - cv.d(7.0f) - is.x, sp0.y + cv.d(3.0f)), C.mod, infoBuf);
      ImGui::PopFont();
    }
    constexpr int kBins = 28;
    float mags[kBins];
    float maxM = 1e-4f;
    for (int h = 0; h < kBins; ++h) {
      double re = 0.0, im = 0.0;
      const double binFreq = static_cast<double>(h + 1);
      for (int i = 0; i < kN; ++i) {
        const double ang = dsp::kTwoPi * binFreq * (static_cast<double>(i) / static_cast<double>(kN));
        re += samples[i] * std::cos(ang);
        im -= samples[i] * std::sin(ang);
      }
      mags[h] = static_cast<float>(std::hypot(re, im)) / (static_cast<float>(kN) * 0.45f);
      maxM = std::max(maxM, mags[h]);
    }
    const float step = (sw - sPadL - sPadR) / static_cast<float>(kBins);
    const float barW = std::max(cv.d(2.0f), step - cv.d(2.2f));
    const ImU32 warmBar = theme::mix(C.hot, C.danger, 0.22f);
    for (int h = 0; h < kBins; ++h) {
      const float norm = std::clamp(std::pow(mags[h] / std::max(0.35f, maxM), 0.58f), 0.0f, 1.0f);
      const float bh = std::max(cv.d(2.0f), norm * maxBarH);
      const float bx = sp0.x + sPadL + static_cast<float>(h) * step + cv.d(1.0f);
      const ImU32 bc = h == 0 ? C.hot : h < 6 ? warmBar : h < 15 ? C.mod : opViolet;
      cv.dl->AddRectFilled(ImVec2(bx, baseY - bh), ImVec2(bx + barW, baseY), theme::withAlpha(bc, 0.88f), cv.d(1.0f));
      if ((h + 1) % 4 == 0 || h == 0) {
        char tk[8];
        std::snprintf(tk, sizeof tk, "%df", h + 1);
        ImGui::PushFont(app().fontMono, cv.font(9.0f));
        const ImVec2 ts = ui::TextSizeExact(tk);
        cv.dl->AddText(ImVec2(bx + (barW - ts.x) * 0.5f, baseY + cv.d(2.0f)), C.textFaint, tk);
        ImGui::PopFont();
      }
    }
  }

  // Card 3: Global · Pitch · LFO (x=672, w=256)
  dusk::card(cv, 672, 10, 256, 198);
  {
    char vBuf[20];
    std::snprintf(vBuf, sizeof vBuf, "%d VOICES", voices);
    dusk::caption(cv, 682, 18, 236, "GLOBAL \xC2\xB7 PITCH \xC2\xB7 LFO", vBuf);
  }
  {
    auto [lp0, lp1] = dusk::well(cv, 682, 34, 236, 36);
    const float lw = lp1.x - lp0.x, lh = lp1.y - lp0.y;
    const float padX = cv.d(4.0f), padT = cv.d(13.0f);
    const float cy = lp0.y + padT + (lh - padT - cv.d(3.0f)) * 0.5f;
    const float amp = (lh - padT - cv.d(3.0f)) * 0.41f;
    dusk::dashedLine(cv.dl, ImVec2(lp0.x + padX, cy), ImVec2(lp1.x - padX, cy), C.gridLine, cv.d(2.0f), cv.d(3.0f));
    const double tPhase = 0.0;  // drawn at a fixed phase: the engine's LFO phase is not published
    constexpr int kLN = 54;
    ImVec2 ptsVib[kLN + 1], ptsIdx[kLN + 1];
    const float vibScale = 0.45f + 0.55f * std::clamp(vibrato / 100.0f, 0.0f, 1.0f);
    const float idxScale = 0.25f + 0.75f * std::clamp(lfoIdx, 0.0f, 1.0f);
    for (int i = 0; i <= kLN; ++i) {
      const float u = static_cast<float>(i) / static_cast<float>(kLN);
      const float s = std::sin((u * 2.0f + static_cast<float>(tPhase)) * static_cast<float>(dsp::kTwoPi));
      const float x = lp0.x + padX + u * (lw - padX * 2.0f);
      ptsVib[i] = ImVec2(x, cy - s * amp * vibScale);
      ptsIdx[i] = ImVec2(x, cy - (0.5f + 0.5f * s) * amp * 0.85f * idxScale);
    }
    for (int i = 0; i < kLN; i += 2)
      cv.dl->AddLine(ptsIdx[i], ptsIdx[i + 1], theme::withAlpha(opViolet, 0.75f), cv.d(1.1f));
    dusk::glowPoly(cv.dl, ptsVib, kLN + 1, C.mod, cv.d(1.5f), C.dark);
    char lfoCap[40];
    std::snprintf(lfoCap, sizeof lfoCap, "LFO %.1f Hz \xC2\xB7 VIB + IDX", lfoRate);
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    cv.dl->AddText(ImVec2(lp0.x + cv.d(6.0f), lp0.y + cv.d(2.5f)), C.textDim, lfoCap);
    ImGui::PopFont();
  }
  auto fmtOct = [](double v) {
    const int o = static_cast<int>(std::lround(v));
    char b[16];
    if (o == 0) std::snprintf(b, sizeof b, "0 oct");
    else std::snprintf(b, sizeof b, "%+d oct", o);
    return std::string(b);
  };
  auto fmtPEnv = [](double v) {
    const int s = static_cast<int>(std::lround(v));
    char b[16];
    std::snprintf(b, sizeof b, "%+d st", s);
    return std::string(b);
  };
  auto fmtVoices = [](double v) { return std::to_string(std::clamp(static_cast<int>(std::lround(v)), 1, 16)); };
  auto fmtLfoHz = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.1f Hz", v);
    return std::string(b);
  };
  auto fmtVib = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.0f ct", v);
    return std::string(b);
  };
  // Global Row 1 (5 knobs, dx=48, cellW=46)
  dusk::knob(a, t, cv, FmFeedback, 704, 78, 22, "Fdbk", 46, opViolet, false, fmFmtPct);
  dusk::knob(a, t, cv, FmOctave, 752, 78, 22, "Octave", 46, 0, false, fmtOct);
  dusk::knob(a, t, cv, FmPitchEnv, 800, 78, 22, "P. Env", 46, 0, false, fmtPEnv);
  dusk::knob(a, t, cv, FmGlide, 848, 78, 22, "Glide", 46, 0, false, fmFmtTime);
  dusk::knob(a, t, cv, FmVoices, 896, 78, 22, "Voices", 46, C.led, false, fmtVoices);
  // Global Row 2 (4 knobs, dx=60, cellW=56)
  dusk::knob(a, t, cv, FmLfoRate, 710, 138, 26, "LFO Rate", 56, C.mod, false, fmtLfoHz);
  dusk::knob(a, t, cv, FmVibrato, 770, 138, 26, "Vibrato", 56, C.mod, false, fmtVib);
  dusk::knob(a, t, cv, FmLfoIndex, 830, 138, 26, "LFO\xE2\x86\x92""Idx", 56, opViolet, false, fmFmtPct);
  dusk::knob(a, t, cv, FmVolume, 890, 138, 26, "Volume", 56, C.hot, true, fmFmtPct);

  // ---- Row 2: 4-Column Operator Grid (y = 216..596, h = 380)
  for (int o = 0; o < kFmOps; ++o) {
    ImGui::PushID(4000 + o);
    const float x = 12.0f + static_cast<float>(o) * 231.0f;
    const ImU32 col = opCol[o];
    const bool carrier = (kFmAlgoCarriers[algo] & (1 << o)) != 0;
    const bool opOn = lvls[o] > 0.001f;
    if (opOn) ui.savedLvl[o] = lvls[o];

    dusk::card(cv, x, 216, 223, 380, ui.focusOp == o);
    // Top colour-coded accent bar
    cv.dl->AddRectFilled(cv.p(x + 1.0f, 217.0f), cv.p(x + 222.0f, 220.0f),
                         theme::withAlpha(col, opOn ? (carrier ? 0.90f : 0.72f) : 0.25f), cv.d(3.0f), ImDrawFlags_RoundCornersTop);

    // Clickable Power + OP title
    {
      char opTitle[12];
      std::snprintf(opTitle, sizeof opTitle, "OP %d", o + 1);
      ImGui::SetCursorScreenPos(cv.p(x + 8.0f, 223.0f));
      const bool opPwrHit = ImGui::InvisibleButton("##op_pwr", cv.sz(56.0f, 18.0f)); gsf::live::item(("operators/operator[#operator:" + std::to_string(o + 1) + "]/power").c_str()); if (opPwrHit) {
        ui.focusOp = o;
        const double nextLvl = opOn ? 0.0 : static_cast<double>(ui.savedLvl[o] > 0.01f ? ui.savedLvl[o] : defLvls[o]);
        a.doc.setParam(t.pid(fmParam(o, FmLevel)), nextLvl, false);
      }
      if (ImGui::IsItemHovered())
        a.setHint(keycaps::fill(opOn ? i18n::N_("Click to mute Operator %s") : i18n::N_("Click to enable Operator %s"), {std::to_string(o + 1)}));
      dusk::cardTitle(cv, x + 10.0f, 225.0f, opTitle, opOn, true, col);
    }

    // Dynamic Role Badge + Fixed Toggle
    const std::string roleStr = fmOpRoleText(algo, o);
    fmBadge(cv, x + 68.0f, 225.0f, 74.0f, 15.0f, roleStr.c_str(), col);
    if (a11ytree::collecting()) {  // K-475 A8c: the operator's power (its title), on while it sounds
      const ImGuiID pwrItem = ImGui::GetID("##op_pwr");
      a11ytree::nodeFor(pwrItem, a11y::Role::Toggle, std::string(i18n::tr("Operator")) + " " + std::to_string(o + 1));
      if (opOn) a11ytree::statesFor(pwrItem, a11y::state::Pressed);
    }
    dusk::togglePill(a, t, cv, fmExt(o, FmFixed), x + 150.0f, 223.0f, 63.0f, 18.0f, "Fixed", true, col);

    // Dual visualiser row: Phase-distorted wave (76w) + ADSR/Init curve (121w)
    {
      auto [ov0, ov1] = dusk::well(cv, x + 10.0f, 247.0f, 76.0f, 42.0f);
      drawFmOpWavePreview(cv, ov0, ov1, waves[o], phases[o], col);
      auto [ev0, ev1] = dusk::well(cv, x + 92.0f, 247.0f, 121.0f, 42.0f);
      drawFmOpAdsrPreview(cv, ev0, ev1, val(st, fmParam(o, FmAttack), 0.002f), val(st, fmParam(o, FmDecay), o == 0 ? 1.2f : 0.6f),
                          val(st, fmParam(o, FmSustain), o == 0 ? 0.6f : 0.3f), val(st, fmParam(o, FmRelease), 0.4f), inits[o], col);
    }

    // Row 1: Ratio, Fine, Level, Vel (4 knobs, dx=52, diam=23)
    const bool isFix = fixeds[o];
    auto fmtRatio = [isFix](double v) {
      char b[16];
      if (isFix) {
        const double hz = v * 100.0;
        if (hz >= 1000.0) std::snprintf(b, sizeof b, "%.1f kHz", hz / 1000.0);
        else std::snprintf(b, sizeof b, "%.0f Hz", hz);
      } else {
        std::snprintf(b, sizeof b, "%.2f", v);
      }
      return std::string(b);
    };
    const float cx0 = x + 33.0f, dx = 52.0f;
    dusk::knob(a, t, cv, fmParam(o, FmRatio), cx0, 296.0f, 23.0f, isFix ? "Freq" : "Ratio", 50.0f, col, false, fmtRatio);
    dusk::knob(a, t, cv, fmParam(o, FmFine), cx0 + dx, 296.0f, 23.0f, "Fine", 50.0f, 0, false, fmFmtCents);
    dusk::knob(a, t, cv, fmParam(o, FmLevel), cx0 + dx * 2.0f, 296.0f, 23.0f, "Level", 50.0f, col, carrier && o == 0, fmFmtPct);
    dusk::knob(a, t, cv, fmParam(o, FmVel), cx0 + dx * 3.0f, 296.0f, 23.0f, "Vel", 50.0f, 0, false, fmFmtPct);

    // Row 2: Attack, Decay, Sustain, Release
    dusk::knob(a, t, cv, fmParam(o, FmAttack), cx0, 354.0f, 23.0f, "Attack", 50.0f, col, false, fmFmtTime);
    dusk::knob(a, t, cv, fmParam(o, FmDecay), cx0 + dx, 354.0f, 23.0f, "Decay", 50.0f, col, false, fmFmtTime);
    dusk::knob(a, t, cv, fmParam(o, FmSustain), cx0 + dx * 2.0f, 354.0f, 23.0f, "Sustain", 50.0f, col, false, fmFmtPct);
    dusk::knob(a, t, cv, fmParam(o, FmRelease), cx0 + dx * 3.0f, 354.0f, 23.0f, "Release", 50.0f, col, false, fmFmtTime);

    // Divider + Sub-caption
    fmRule(cv, x + 10.0f, 412.0f, 203.0f);
    {
      char thruBuf[24];
      if (o == 0) std::snprintf(thruBuf, sizeof thruBuf, "CARRIER");
      else std::snprintf(thruBuf, sizeof thruBuf, "THRU %d%%", static_cast<int>(std::lround(thrus[o] * 100.0f)));
      dusk::caption(cv, x + 10.0f, 418.0f, 203.0f, "WAVE \xC2\xB7 ROUTING \xC2\xB7 KEY", thruBuf);
    }

    // Row 3: Wave, Thru (disabled on Op 1), Offset, Pan
    dusk::knob(a, t, cv, fmExt(o, FmWave), cx0, 434.0f, 22.0f, "Wave", 50.0f, col, false, fmFmtPct);
    if (o == 0) {
      fmDisabledKnob(a, t, cv, fmExt(o, FmThru), cx0 + dx, 434.0f, 22.0f, "Thru", "CARR", 50.0f,
                     i18n::tr("Operator 1 is a carrier in every algorithm, so its thru level has no effect"));
    } else {
      dusk::knob(a, t, cv, fmExt(o, FmThru), cx0 + dx, 434.0f, 22.0f, "Thru", 50.0f, C.led, false, fmFmtPct);
    }
    dusk::knob(a, t, cv, fmExt(o, FmOffset), cx0 + dx * 2.0f, 434.0f, 22.0f, "Offset", 50.0f, 0, false, fmFmtOffset);
    dusk::knob(a, t, cv, fmExt(o, FmPan), cx0 + dx * 3.0f, 434.0f, 22.0f, "Pan", 50.0f, 0, false, fmFmtPan);

    // Row 4: Key Scl, Phase, Init Lvl (3 wider knobs, dx=68, cellW=64)
    dusk::knob(a, t, cv, fmExt(o, FmKeyScale), x + 43.0f, 492.0f, 22.0f, "Key Scl", 64.0f, C.mod, false, fmFmtSignedPct);
    dusk::knob(a, t, cv, fmExt(o, FmPhase), x + 111.0f, 492.0f, 22.0f, "Phase", 64.0f, 0, false, fmFmtPct);
    dusk::knob(a, t, cv, fmExt(o, FmInit), x + 179.0f, 492.0f, 22.0f, "Init Lvl", 64.0f, col, false, fmFmtPct);

    // Footer status strip: Carrier Out / Mod Index + Level & Pan bar
    {
      char valBuf[32];
      std::snprintf(valBuf, sizeof valBuf, "%d%% \xC2\xB7 %s", static_cast<int>(std::lround(lvls[o] * 100.0f)), fmFmtPan(pans[o]).c_str());
      dusk::plainReadout(cv, x + 10.0f, 558.0f, 203.0f, 24.0f, carrier ? "Carrier Out" : "Mod Index", valBuf, opOn ? col : C.textFaint, 9.8f);
    }
    ImGui::PopID();
  }

  // ---- Row 3: Interactive 4-Octave Audition Keyboard (C2-B5) + 4-Colour Key-Scaling Overlay
  {
    auto [kp0, kp1] = dusk::well(cv, 12.0f, 604.0f, 916.0f, 44.0f);
    iskin::Skin ik;
    ik.o = cv.o;
    ik.s = cv.s;
    const auto& P = theme::pal();
    iskin::KeyColors kc;
    kc.white = C.dark ? theme::mix(C.cardTop, C.raisedTop, 0.45f) : P.keyWhite;
    kc.black = C.dark ? P.surface950 : P.keyBlack;
    kc.pressed = C.hot;
    kc.mark = C.led;
    kc.sep = C.stageBorder;
    iskin::keyboard(a, t, ik, 13.0f, 605.0f, 914.0f, 42.0f, 36, 28, kc, -1, nullptr, false);
    if (C.dark) {
      // Crisp C2..C5 labels matching iskin::keyboard exact font/position so dark-slate keys stay sharp
      const float ww = cv.d(914.0f) / 28.0f;
      const float fs = std::min(9.0f, ww * 0.8f);
      const ImVec2 pK = cv.p(13.0f, 605.0f), qK = cv.p(927.0f, 647.0f);
      for (int octI = 0; octI < 4; ++octI) {
        char nm[8];
        std::snprintf(nm, sizeof nm, "C%d", 2 + octI);
        cv.dl->AddText(app().fontMono, fs, ImVec2(pK.x + static_cast<float>(octI * 7) * ww + 2.0f, qK.y - fs - 3.0f), C.textDim, nm);
      }
    }
    // 4-colour Key-Scaling Tilt Overlay
    const float kh = kp1.y - kp0.y;
    const float kMid = kp0.y + kh * 0.50f;
    for (int o = 0; o < kFmOps; ++o) {
      const float stag = (static_cast<float>(o) - 1.5f) * cv.d(1.4f);
      const float yL = gl::clampSafe(kMid + keyScls[o] * kh * 0.34f + stag, kp0.y + cv.d(3.0f), kp1.y - cv.d(3.0f));
      const float yR = gl::clampSafe(kMid - keyScls[o] * kh * 0.34f + stag, kp0.y + cv.d(3.0f), kp1.y - cv.d(3.0f));
      cv.dl->AddLine(ImVec2(kp0.x + cv.d(6.0f), yL), ImVec2(kp1.x - cv.d(6.0f), yR), theme::withAlpha(opCol[o], 0.88f), cv.d(1.6f));
    }
    // K-539: the overlay is named in the hint bar on hover; a tag drawn on the keys covered them.
    if (ImGui::IsMouseHoveringRect(kp0, kp1)) a.setHint("Coloured lines: each operator's key scaling across the keyboard");
  }

  dusk::end(cv);
}

// ======================================================================= Sampler
// K-401 Batch 3 Option A: Hero Waveform Stage & Live Envelope Overlay (1060 x 742 Dusk Grid).
// A Sampler channel opens the Audio clip window (clipwin::ownsType), so this editor is drawn only for the
// plugin picker's thumbnail (Thumbs.cpp); all 62 real parameters preserved.
void editorSamplerFl(App& a, const PluginTarget& t, float width) { samplerdusk::drawEditor(a, t, width); }

// ======================================================================= Granular
// K-401 Batch 8 Option A — Live Grain-Cloud Waveform Stage & Window/Spray Lab (920 x 602).
// Theme-compliant Dusk Grid layout (zero hardcoded light-neutral literals) preserving
// all 22 real Granular parameters + sample loading / audio drag-and-drop.
constexpr float kGranW = 920.0f, kGranH = 602.0f;

// Theme-compliant recessed telemetry status bar.
void granTelemetryBar(const dusk::Canvas& cv, float x, float y, float w, float h, const char* label, const char* valText,
                      float fill01, ImU32 accentCol, ImU32 valCol = 0) {
  (void)fill01, (void)accentCol;
  dusk::plainReadout(cv, x, y, w, h, label, valText, valCol, 9.0f, false, 6.0f);
}

// Exact Tukey raised-cosine grain window from Generators2.cpp.
double granTukeyWindow(double ph, double edge) {
  const double e = std::clamp(edge, 0.02, 0.5);
  if (ph < e) return 0.5 - 0.5 * std::cos(dsp::kPi * ph / e);
  if (ph > 1.0 - e) return 0.5 - 0.5 * std::cos(dsp::kPi * (1.0 - ph) / e);
  return 1.0;
}

// Fills a closed ribbon polygon between upper and lower point arrays (length N).
void granFillBand(ImDrawList* dl, const ImVec2* hi, const ImVec2* lo, int n, ImU32 col) {
  if (n < 2) return;
  const ImVec2 uv = dl->_Data->TexUvWhitePixel;
  dl->PrimReserve((n - 1) * 6, (n - 1) * 4);
  for (int i = 0; i < n - 1; ++i) {
    const ImDrawIdx idx = static_cast<ImDrawIdx>(dl->_VtxCurrentIdx);
    dl->PrimWriteVtx(hi[i], uv, col);
    dl->PrimWriteVtx(hi[i + 1], uv, col);
    dl->PrimWriteVtx(lo[i + 1], uv, col);
    dl->PrimWriteVtx(lo[i], uv, col);
    dl->PrimWriteIdx(idx);
    dl->PrimWriteIdx(static_cast<ImDrawIdx>(idx + 1));
    dl->PrimWriteIdx(static_cast<ImDrawIdx>(idx + 2));
    dl->PrimWriteIdx(idx);
    dl->PrimWriteIdx(static_cast<ImDrawIdx>(idx + 2));
    dl->PrimWriteIdx(static_cast<ImDrawIdx>(idx + 3));
  }
}

void editorGranularFl(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  const dusk::Canvas cv = b2ed::begin(t, width, kGranW, kGranH, 0);
  const auto& C = cv.c;
  const ImU32 violet = theme::litRole(theme::role::kLfo[0]);
  const ImU32 rose = theme::litRole(theme::role::kLfo[7]);

  // Read live parameter snapshot (22 / 22 real parameters + audio sample slot)
  const double pos = std::clamp(static_cast<double>(val(st, GrPosition, 0.3f)), 0.0, 1.0);
  const double spread = std::clamp(static_cast<double>(val(st, GrSpread, 0.1f)), 0.0, 1.0);
  const double grSize = std::clamp(static_cast<double>(val(st, GrSize, 0.08f)), 0.01, 0.5);
  const double density = std::clamp(static_cast<double>(val(st, GrDensity, 25.0f)), 2.0, 120.0);
  const double pitchRand = std::clamp(static_cast<double>(val(st, GrPitchRand, 0.1f)), 0.0, 12.0);
  const double stereo = std::clamp(static_cast<double>(val(st, GrStereo, 0.6f)), 0.0, 1.0);
  const double attack = std::clamp(static_cast<double>(val(st, GrAttack, 0.05f)), 0.001, 4.0);
  const double release = std::clamp(static_cast<double>(val(st, GrRelease, 0.6f)), 0.01, 8.0);
  const bool freeze = bval(st, GrFreeze, true);
  const double speed = std::clamp(static_cast<double>(val(st, GrSpeed, 1.0f)), -2.0, 2.0);
  const double shape = std::clamp(static_cast<double>(val(st, GrShape, 0.5f)), 0.02, 0.5);
  const bool loop = bval(st, GrLoop, true);
  const int keyMode = std::clamp(ival(st, GrKeyMode, 0), 0, 2);
  const bool tempoSync = bval(st, GrTempoSync, false);
  const double wobble = std::clamp(static_cast<double>(val(st, GrWobble, 0.0f)), 0.0, 12.0);
  const double wobbleRate = std::clamp(static_cast<double>(val(st, GrWobbleRate, 4.0f)), 0.1, 20.0);
  const double jitter = std::clamp(static_cast<double>(val(st, GrJitter, 0.0f)), 0.0, 1.0);
  const bool balanced = ival(st, GrLevel, 1) >= 1;

  // Exact K-341 overlap & Balanced gain math (Generators2.cpp)
  const double effDensity = tempoSync ? density * std::max(20.0, a.doc.song().tempo) / 60.0 / 4.0 : density;
  const double overlap = std::max(0.25, effDensity * grSize);
  const double w2 = (1.0 - 2.0 * shape) + 2.0 * shape * 0.375;
  const double balDb = 20.0 * std::log10(1.0 / std::sqrt(overlap * std::max(0.05, w2)));

  SamplePtr smp = st.data.empty() ? nullptr : sampleCache().get(st.data);
  const bool hasSample = smp && smp->frames() >= 16;
  const double sampleDur = hasSample ? std::max(0.01, smp->seconds()) : 0.0;
  std::string sampleLabel = "Drop or load audio sample...";
  if (!st.data.empty()) {
    std::error_code ec;
    const std::string fn = std::filesystem::path(st.data).filename().string();
    sampleLabel = fn.empty() ? st.data : fn;
  }

  auto launchSamplePicker = [&]() {
    PluginTarget tt = t;
    openSampleDialog(a, "Load sample", [&a, tt](const std::string& path) { urlimportui::loadPluginSample(a, tt, path); });
  };
  auto panCol = [&](float pan) -> ImU32 {
    if (pan < -0.25f) return C.mod;
    if (pan > 0.25f) return rose;
    return C.hot;
  };
  auto fmtPct = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.0f%%", v * 100.0);
    return std::string(b);
  };
  auto fmtTime = [](double v) {
    char b[20];
    if (v < 0.995) std::snprintf(b, sizeof b, "%.0f ms", v * 1000.0);
    else std::snprintf(b, sizeof b, "%.2f s", v);
    return std::string(b);
  };
  auto fmtSpeed = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%+.2fx", v);
    return std::string(b);
  };
  auto fmtStSigned = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%+.1f st", v);
    return std::string(b);
  };
  auto fmtSt = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.2f st", v);
    return std::string(b);
  };
  auto fmtHz = [](double v) {
    char b[16];
    if (v >= 10.0) std::snprintf(b, sizeof b, "%.0f Hz", v);
    else std::snprintf(b, sizeof b, "%.1f Hz", v);
    return std::string(b);
  };
  auto fmtBaseNote = [](double v) {
    const int n = std::clamp(static_cast<int>(std::lround(v)), 0, 127);
    char b[24];
    std::snprintf(b, sizeof b, "%s (%d)", ed::noteName(n).c_str(), n);
    return std::string(b);
  };

  // ---- Top Utility Bar (y=8, h=34)
  // B2: the bar stays (its sample slot is the editor's); its Level switch is on the plugin header row under the
  // header (b2ed strip pass), and the caption names the bar, not the plugin.
  if (b2ed::body()) {
    dusk::card(cv, 12, 8, 896, 34);
    dusk::caption(cv, 22, 20, 178, "CLOUD SYNTH");
  }

  // Sample Loader Slot (clickable field + "..." browse button + drag-and-drop target)
  if (b2ed::body()) {
    const ImVec2 sf0 = cv.p(208, 13), sf1 = cv.p(440, 37);
    const ImVec2 btn0 = cv.p(412, 15), btn1 = cv.p(437, 35);
    ImGui::SetCursorScreenPos(sf0);
    const bool fieldClicked = ImGui::InvisibleButton("##gsmp_field", ImVec2(sf1.x - sf0.x, sf1.y - sf0.y));
    const bool fieldHov = ImGui::IsItemHovered();
    const std::string dropped = acceptAudioDrop();
    if (!dropped.empty()) {
      PluginState ns = st;
      ns.data = dropped;
      setPluginState(a, t, ns, "load sample");
    }
    if (fieldClicked) launchSamplePicker();
    if (fieldHov) a.setHint(keycaps::fill(hasSample ? i18n::N_("%s   (click to load another audio file · or drop onto waveform)")
                                                    : i18n::N_("Click to load an audio file, or drag and drop a sample onto the waveform"),
                                          {st.data}));

    const float r = cv.d(3.5f);
    cv.dl->AddRectFilled(sf0, sf1, fieldHov ? theme::mix(C.fieldBg, C.raisedTop, 0.25f) : C.fieldBg, r);
    cv.dl->AddRect(sf0, sf1, fieldHov ? C.onBorder : C.fieldBorder, r, 0, 1.0f);
    ui::drawIcon(cv.dl, ui::Icon::Folder, ImVec2(sf0.x + cv.d(12.0f), (sf0.y + sf1.y) * 0.5f), cv.d(12.0f), C.mod);

    ImGui::PushFont(a.fontMono, cv.font(9.4f));
    const float ty = theme::textTop(ImGui::GetFont(), cv.font(9.4f), sf0.y, sf1.y - sf0.y);
    theme::textEllipsis(cv.dl, ImGui::GetFont(), cv.font(9.4f), ImVec2(sf0.x + cv.d(23.0f), ty),
                        std::max(10.0f, (btn0.x - cv.d(5.0f)) - (sf0.x + cv.d(23.0f))), hasSample ? C.text : C.textFaint,
                        sampleLabel.c_str());
    ImGui::PopFont();

    // Raised "..." browse cap inside the right end of the sample field
    dusk::vgradRect(cv.dl, btn0, btn1, fieldHov ? theme::mix(C.raisedTop, C.text, 0.10f) : C.raisedTop, C.raisedBot, cv.d(2.5f));
    cv.dl->AddRect(btn0, btn1, C.raisedBorder, cv.d(2.5f), 0, 1.0f);
    ImGui::PushFont(a.fontMonoBold, cv.font(9.2f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.2f), btn0, btn1, C.textHi, "...");
    ImGui::PopFont();
    // K-443: Import from URL beside the sample field, the field's height.
    const ImVec2 u0 = cv.p(444, 13), u1 = cv.p(468, 37);
    ImGui::SetCursorScreenPos(u0);
    if (ImGui::InvisibleButton("##gurl", ImVec2(u1.x - u0.x, u1.y - u0.y))) urlimportui::openForPlugin(a, t, 0);
    if (a11ytree::collecting()) {  // K-475 A8c: this button, and the sample field beside it (by id: its file as the value)
      a11ytree::node(a11y::Role::Button, i18n::tr("Import from URL"));
      a11ytree::nodeFor(ImGui::GetID("##gsmp_field"), a11y::Role::Button, i18n::tr("Sample"),
                        st.data.empty() ? std::string(i18n::tr("Load sample...")) : std::filesystem::path(st.data).filename().string());
    }
    const bool uHov = ImGui::IsItemHovered();
    if (uHov) a.setHint("Import from URL: a web link's audio as the grain source");
    cv.dl->AddRectFilled(u0, u1, uHov ? theme::mix(C.fieldBg, C.raisedTop, 0.25f) : C.fieldBg, r);
    cv.dl->AddRect(u0, u1, uHov ? C.onBorder : C.fieldBorder, r, 0, 1.0f);
    ui::drawIconFitC(cv.dl, ui::Icon::Download, ImVec2((u0.x + u1.x) * 0.5f, (u0.y + u1.y) * 0.5f), cv.sz(11, 11), C.mod);
  }

  // K-341 Level mode switch: Classic / Balanced
  if (b2ed::items(t)) {
    static const char* kLvlLbl[2] = {"Classic", "Balanced"};
    dusk::tintSeg(a, t, cv, GrLevel, 480, 14, 152, 22, kLvlLbl, 2, C.led, 9.4f);
  }
  if (b2ed::inStrip()) return;
  {
    char gCap[36];
    std::snprintf(gCap, sizeof gCap, "96 GRAINS \xC2\xB7 %.1fx", overlap);
    dusk::caption(cv, 646, 20, 222, "", gCap, C.textDim);
  }
  // One output meter: the channel tap carries a single (mono) level, so it shows one real bar.
  const float outDb = dusk::tapPeakDb(t.tap(a));
  dusk::meterBar(cv, 878, 15, 15, 20, outDb, false, 48.0f);

  // ---- Upper Visualiser Row (y=50, h=222)
  // 1. Left Card: Stereo Sample Waveform & Live Grain Cloud
  dusk::card(cv, 12, 50, 574, 222);
  {
    char rCap[56];
    if (freeze) std::snprintf(rCap, sizeof rCap, "POS %.0f%% \xC2\xB7 SPREAD %.0f%% \xC2\xB7 FROZEN", pos * 100.0, spread * 100.0);
    else std::snprintf(rCap, sizeof rCap, "POS %.0f%% \xC2\xB7 SPREAD %.0f%% \xC2\xB7 %+.2fx", pos * 100.0, spread * 100.0, speed);
    dusk::caption(cv, 22, 58, 554, "STEREO SAMPLE WAVEFORM & LIVE GRAIN CLOUD", rCap, C.hot);
  }
  {
    auto [wp0, wp1] = dusk::well(cv, 22, 74, 554, 188);
    const float ww = wp1.x - wp0.x, wh = wp1.y - wp0.y;
    const float padL = cv.d(10.0f), padR = cv.d(10.0f), padT = cv.d(21.0f), padB = cv.d(17.0f);
    const float gx0 = wp0.x + padL, gy0 = wp0.y + padT;
    const float gw = std::max(1.0f, ww - padL - padR);
    const float gh = std::max(1.0f, wh - padT - padB);
    const float lCy = gy0 + gh * 0.28f;
    const float rCy = gy0 + gh * 0.73f;
    const float midY = gy0 + gh * 0.505f;
    const float laneH = gh * 0.21f;

    // Interactive position drag + audio drop target over the whole waveform well
    ImGui::SetCursorScreenPos(wp0);
    ImGui::InvisibleButton("##gwave_cloud", ImVec2(ww, wh));
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Grains"));  // K-475 A8c: the sample and its grains (drop a file on it)
    const std::string dropped = acceptAudioDrop();
    if (!dropped.empty()) {
      PluginState ns = st;
      ns.data = dropped;
      setPluginState(a, t, ns, "load sample");
    }
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f)) {
      const float newPos = std::clamp((ImGui::GetIO().MousePos.x - gx0) / gw, 0.0f, 1.0f);
      a.doc.setParam(t.pid(GrPosition), static_cast<double>(newPos), true);
    }
    if (ImGui::IsItemDeactivated()) a.doc.endGesture();
    if (ImGui::IsItemHovered()) a.setHint("Drag to set the grain position · drop an audio file to load");

    // 16-slice grid (directly mirrors Keys: Steps 1/16 divisions)
    for (int i = 0; i <= 16; ++i) {
      const float gx = gx0 + (static_cast<float>(i) / 16.0f) * gw;
      cv.dl->AddLine(ImVec2(gx, gy0), ImVec2(gx, gy0 + gh), (i % 4 == 0) ? C.gridLine : C.gridSub, 1.0f);
    }
    dusk::dashedLine(cv.dl, ImVec2(gx0, lCy), ImVec2(gx0 + gw, lCy), C.gridSub, cv.d(2.0f), cv.d(3.0f), 1.0f);
    dusk::dashedLine(cv.dl, ImVec2(gx0, rCy), ImVec2(gx0 + gw, rCy), C.gridSub, cv.d(2.0f), cv.d(3.0f), 1.0f);
    cv.dl->AddLine(ImVec2(gx0, midY), ImVec2(gx0 + gw, midY), C.wellBorder, 1.0f);

    // Real stereo sample waveform (L top lane, R bottom lane)
    const ImU32 waveFill = theme::withAlpha(theme::mix(C.textDim, C.mod, 0.22f), C.dark ? 0.30f : 0.28f);
    const ImU32 waveEdge = theme::withAlpha(theme::mix(C.text, C.mod, 0.22f), C.dark ? 0.55f : 0.65f);
    if (hasSample) {
      constexpr int kWaveCols = 160;
      const size_t nFrames = smp->frames();
      auto drawChannelWave = [&](const float* chData, float cy) {
        ImVec2 hi[kWaveCols + 1], lo[kWaveCols + 1];
        for (int i = 0; i <= kWaveCols; ++i) {
          const size_t a0 = (static_cast<size_t>(i) * nFrames) / static_cast<size_t>(kWaveCols + 1);
          const size_t a1 = std::min(nFrames, std::max(a0 + 1, (static_cast<size_t>(i + 1) * nFrames) / static_cast<size_t>(kWaveCols + 1)));
          float pk = 0.0f;
          for (size_t k = a0; k < a1; ++k) pk = std::max(pk, std::fabs(chData[k]));
          const float px = gx0 + (static_cast<float>(i) / static_cast<float>(kWaveCols)) * gw;
          const float dy = std::clamp(pk, 0.02f, 1.0f) * laneH;
          hi[i] = ImVec2(px, cy - dy);
          lo[i] = ImVec2(px, cy + dy);
        }
        granFillBand(cv.dl, hi, lo, kWaveCols + 1, waveFill);
        cv.dl->AddPolyline(hi, kWaveCols + 1, waveEdge, 0, cv.d(0.9f));
        cv.dl->AddPolyline(lo, kWaveCols + 1, waveEdge, 0, cv.d(0.9f));
      };
      drawChannelWave(smp->left.data(), lCy);
      drawChannelWave(smp->right.data(), rCy);
    }

    ImGui::PushFont(a.fontMonoBold, cv.font(7.5f));
    cv.dl->AddText(ImVec2(gx0 + cv.d(4.0f), gy0 + cv.d(3.0f)), C.textFaint, "L");
    cv.dl->AddText(ImVec2(gx0 + cv.d(4.0f), midY + cv.d(3.0f)), C.textFaint, "R");
    ImGui::PopFont();

    // Harvest region [Position .. Position + Spread]
    const float posF = static_cast<float>(pos);
    const float sprF = static_cast<float>(spread);
    const float xPos = gx0 + posF * gw;
    const float xEnd = gx0 + std::min(1.0f, posF + sprF) * gw;
    if (dusk::lg::tracing()) std::fprintf(stderr, "plottick pos %.4f %.1f %.1f\nplottick span %.4f %.1f %.1f\n", posF, xPos, gy0 + gh * 0.5f, 1.0f, gx0, gx0 + gw);  // (dev: k660_graph_pointer_app)
    cv.dl->AddRectFilled(ImVec2(xPos, gy0), ImVec2(std::max(xPos + cv.d(2.0f), xEnd), gy0 + gh),
                         theme::withAlpha(C.hot, C.dark ? 0.11f : 0.13f));
    cv.dl->AddLine(ImVec2(xPos, gy0), ImVec2(xPos, gy0 + gh), C.hot, cv.d(1.6f));
    if (sprF > 0.005f) {
      dusk::dashedLine(cv.dl, ImVec2(xEnd, gy0), ImVec2(xEnd, gy0 + gh), theme::withAlpha(C.hot, 0.72f), cv.d(3.0f), cv.d(2.5f), cv.d(1.0f));
    }

    // Overlapping pan-colored Tukey raised-cosine grain cloud envelopes
    const int nGrains = std::clamp(static_cast<int>(std::lround(overlap * 4.0)), 4, 14);
    const float durRef = hasSample ? static_cast<float>(sampleDur) : 3.0f;
    const float grainW = gl::clampSafe((static_cast<float>(grSize) / std::max(0.25f, durRef)) * gw * 2.0f, cv.d(20.0f), gw * 0.24f);
    const float cloudBase = gy0 + gh - cv.d(1.5f);
    const float cloudMaxH = gh * 0.72f;
    // A still sketch of the grain cloud the settings make (no sample: nothing to sketch).
    const double animT = 0.0;
    cv.dl->PushClipRect(ImVec2(gx0, gy0), ImVec2(gx0 + gw, gy0 + gh), true);
    for (int g = 0; hasSample && g < nGrains; ++g) {
      // Deterministic Halton-like spread & pan scatter scaled by GrSpread & GrStereo
      const float frac = (static_cast<float>(g) + 0.35f) / static_cast<float>(nGrains);
      const float hashPan = std::sin(static_cast<float>(g) * 2.39996f + 0.7f);
      const float pan = hashPan * static_cast<float>(stereo);
      const float ph = static_cast<float>(std::fmod(0.18 + 0.67 * std::fmod(g * 0.618034 + animT, 1.0), 0.92));
      const float hFac = 0.62f + 0.34f * (0.5f + 0.5f * std::cos(static_cast<float>(g) * 1.91f));
      float gu = posF + frac * std::max(0.03f, sprF);
      if (loop) gu = std::fmod(gu, 1.0f);
      else gu = std::clamp(gu, 0.0f, 0.96f);
      const float gxStart = gx0 + gu * gw;
      const float peakH = hFac * cloudMaxH;
      const ImU32 gCol = panCol(pan);
      constexpr int kSegs = 20;
      ImVec2 pts[kSegs + 1];
      for (int j = 0; j <= kSegs; ++j) {
        const double u = static_cast<double>(j) / static_cast<double>(kSegs);
        const float yv = cloudBase - static_cast<float>(granTukeyWindow(u, shape)) * peakH;
        pts[j] = ImVec2(gxStart + static_cast<float>(u) * grainW, yv);
      }
      dusk::fillUnder(cv.dl, pts, kSegs + 1, cloudBase, gCol, C.dark ? 0.12f : 0.11f, 0.0f, cloudBase - peakH);
      cv.dl->AddPolyline(pts, kSegs + 1, theme::withAlpha(gCol, C.dark ? 0.80f : 0.88f), 0, cv.d(1.2f));
      // Grain playhead spark dot on the envelope crest
      const ImVec2 spark(gxStart + ph * grainW, cloudBase - static_cast<float>(granTukeyWindow(ph, shape)) * peakH);
      cv.dl->AddCircleFilled(spark, cv.d(2.3f), C.wellBg, 12);
      cv.dl->AddCircle(spark, cv.d(2.3f), gCol, 12, cv.d(1.3f));
    }

    // Scan playhead & non-overlapping pill badge
    const float scanU = freeze ? posF : std::clamp(posF + sprF * 0.42f, 0.02f, 0.96f);
    const float scanX = gx0 + scanU * gw;
    const ImU32 scanCol = freeze ? C.hot : C.led;
    cv.dl->AddLine(ImVec2(scanX, gy0), ImVec2(scanX, gy0 + gh), scanCol, cv.d(1.7f));
    cv.dl->AddTriangleFilled(ImVec2(scanX - cv.d(4.0f), gy0), ImVec2(scanX + cv.d(4.0f), gy0), ImVec2(scanX, gy0 + cv.d(6.0f)), scanCol);
    {
      char sb[24];
      if (freeze) std::snprintf(sb, sizeof sb, "FROZEN");
      else std::snprintf(sb, sizeof sb, "SCAN %+.2fx", speed);
      const float pillW = cv.d(68.0f), pillH = cv.d(14.0f);
      const float px = (scanX + cv.d(6.0f) + pillW <= gx0 + gw) ? (scanX + cv.d(6.0f)) : (scanX - cv.d(6.0f) - pillW);
      const ImVec2 b0(px, gy0 + cv.d(2.5f)), b1(px + pillW, gy0 + cv.d(2.5f) + pillH);
      ui::face::tag(cv.dl, b0, b1, cv.d(2.5f));
      ImGui::PushFont(a.fontMonoBold, cv.font(7.4f));
      theme::centreText(cv.dl, ImGui::GetFont(), cv.font(7.4f), b0, b1, scanCol, sb);
      ImGui::PopFont();
    }
    cv.dl->PopClipRect();
    if (!hasSample) {  // the hint, beside the position lines and between R's middle line and the centre (K-660: they ran through it)
      ImGui::PushFont(nullptr, cv.font(10.0f));
      const char* hint = i18n::tr("Drop an audio file here or click ... above to load a sample");
      const ImVec2 ts = ui::TextSizeExact(hint);
      dusk::plotLabel(cv.dl, ImVec2(dusk::clearX(gx0, gx0 + gw, ts.x, {xPos, xEnd}, cv.d(6.0f)), std::round((midY + rCy - ts.y) * 0.5f)), C.textDim, hint);
      ImGui::PopFont();
    }

    // Top legend bar inside recessed well (clear of waveform)
    ImGui::PushFont(a.fontMonoBold, cv.font(7.5f));
    const float tLegY = wp0.y + cv.d(5.0f);
    cv.dl->AddText(ImVec2(gx0 + cv.d(2.0f), tLegY), C.textDim, "PAN CLOUD: L CYAN \xC2\xB7 C AMBER \xC2\xB7 R ROSE");
    char rLeg[56];
    if (hasSample) std::snprintf(rLeg, sizeof rLeg, "~%d GRAINS OVERLAP \xC2\xB7 LOOP %s \xC2\xB7 %.2f s", nGrains, loop ? "ON" : "OFF", sampleDur);
    else std::snprintf(rLeg, sizeof rLeg, "LOOP %s \xC2\xB7 NO SAMPLE", loop ? "ON" : "OFF");
    const ImVec2 rls = ui::TextSizeExact(rLeg);
    cv.dl->AddText(ImVec2(gx0 + gw - rls.x, tLegY), hasSample ? C.hot : C.textDim, rLeg);
    ImGui::PopFont();

    // Bottom time ruler
    ImGui::PushFont(a.fontMono, cv.font(7.4f));
    const float rulerY = wp1.y - cv.d(11.5f);
    for (int i = 0; i <= 4; ++i) {
      char tb[16];
      if (hasSample) std::snprintf(tb, sizeof tb, "%.2f s", sampleDur * (static_cast<double>(i) / 4.0));
      else std::snprintf(tb, sizeof tb, "%d%%", i * 25);
      const float tx = gx0 + (static_cast<float>(i) / 4.0f) * gw;
      const ImVec2 ts = ui::TextSizeExact(tb);
      const float ax = i == 0 ? tx : i == 4 ? tx - ts.x : tx - ts.x * 0.5f;
      cv.dl->AddText(ImVec2(ax, rulerY), C.textFaint, tb);
    }
    ImGui::PopFont();
  }

  // 2. Right Card: Stacked Grain Window (Tukey) & Pitch Wobble/Spray Lab
  dusk::card(cv, 596, 50, 312, 222);
  {
    char wCap[32];
    if (balanced) std::snprintf(wCap, sizeof wCap, "BALANCED %+.1f dB", balDb);
    else std::snprintf(wCap, sizeof wCap, "CLASSIC 0.35x");
    dusk::caption(cv, 606, 58, 292, "GRAIN WINDOW & PITCH SPREAD", wCap, balanced ? C.led : C.textDim);
  }
  // Sub-well A: Grain Window (Tukey) Scope
  {
    auto [p0, p1] = dusk::well(cv, 606, 74, 292, 90);
    const float padL = cv.d(12.0f), padR = cv.d(12.0f), padT = cv.d(19.0f), padB = cv.d(14.0f);
    const float gx0 = p0.x + padL, gy0 = p0.y + padT;
    const float gw = std::max(1.0f, (p1.x - p0.x) - padL - padR);
    const float gh = std::max(1.0f, (p1.y - p0.y) - padT - padB);
    const float gBot = gy0 + gh;
    cv.dl->AddLine(ImVec2(gx0, gy0 + gh * 0.5f), ImVec2(gx0 + gw, gy0 + gh * 0.5f), C.gridSub, 1.0f);

    // Shaded cosine ramp zones
    const float eW = static_cast<float>(shape) * gw;
    cv.dl->AddRectFilled(ImVec2(gx0, gy0), ImVec2(gx0 + eW, gBot), theme::withAlpha(C.mod, C.dark ? 0.10f : 0.12f));
    cv.dl->AddRectFilled(ImVec2(gx0 + gw - eW, gy0), ImVec2(gx0 + gw, gBot), theme::withAlpha(C.mod, C.dark ? 0.10f : 0.12f));

    // Hann 50% ghost reference + live Tukey curve
    constexpr int kWinN = 56;
    ImVec2 hann[kWinN + 1], pts[kWinN + 1];
    for (int i = 0; i <= kWinN; ++i) {
      const double ph = static_cast<double>(i) / static_cast<double>(kWinN);
      const float x = gx0 + static_cast<float>(ph) * gw;
      hann[i] = ImVec2(x, gy0 + static_cast<float>(1.0 - granTukeyWindow(ph, 0.5)) * gh);
      pts[i] = ImVec2(x, gy0 + static_cast<float>(1.0 - granTukeyWindow(ph, shape)) * gh);
    }
    cv.dl->AddPolyline(hann, kWinN + 1, theme::withAlpha(C.textDim, 0.42f), 0, cv.d(1.0f));
    dusk::fillUnder(cv.dl, pts, kWinN + 1, gBot, C.hot, 0.24f, 0.0f, gy0);
    dusk::glowPoly(cv.dl, pts, kWinN + 1, C.hot, cv.d(1.7f), C.dark);
    dusk::glowDot(cv.dl, ImVec2(gx0 + eW, gy0), cv.d(2.6f), C.hot, C.dark);
    dusk::glowDot(cv.dl, ImVec2(gx0 + gw - eW, gy0), cv.d(2.6f), C.hot, C.dark);

    ImGui::PushFont(a.fontMonoBold, cv.font(7.4f));
    char wl[36], wr[20];
    std::snprintf(wl, sizeof wl, "GRAIN WINDOW \xC2\xB7 TUKEY %.0f%%", shape * 100.0);
    std::snprintf(wr, sizeof wr, "%.1fx OVL", overlap);
    cv.dl->AddText(ImVec2(gx0, p0.y + cv.d(4.5f)), C.hot, wl);
    const ImVec2 wrs = ui::TextSizeExact(wr);
    cv.dl->AddText(ImVec2(gx0 + gw - wrs.x, p0.y + cv.d(4.5f)), C.led, wr);
    ImGui::PopFont();

    ImGui::PushFont(a.fontMono, cv.font(7.2f));
    const float by = p1.y - cv.d(10.5f);
    cv.dl->AddText(ImVec2(gx0, by), C.textFaint, "0 ms");
    char ft[24];
    const double flatPct = std::max(0.0, (1.0 - 2.0 * shape) * 100.0);
    std::snprintf(ft, sizeof ft, "FLAT TOP %.0f%%", flatPct);
    const ImVec2 fts = ui::TextSizeExact(ft);
    cv.dl->AddText(ImVec2(gx0 + (gw - fts.x) * 0.5f, by), C.textDim, ft);
    const std::string szLbl = fmtTime(grSize);
    const ImVec2 szs = ui::TextSizeExact(szLbl.c_str());
    cv.dl->AddText(ImVec2(gx0 + gw - szs.x, by), C.textFaint, szLbl.c_str());
    ImGui::PopFont();
  }
  // Sub-well B: Pitch Wobble LFO + Pitch Random / Time Jitter Spray Scope
  {
    auto [p0, p1] = dusk::well(cv, 606, 172, 292, 90);
    const float padL = cv.d(12.0f), padR = cv.d(12.0f), padT = cv.d(19.0f), padB = cv.d(14.0f);
    const float gx0 = p0.x + padL, gy0 = p0.y + padT;
    const float gw = std::max(1.0f, (p1.x - p0.x) - padL - padR);
    const float gh = std::max(1.0f, (p1.y - p0.y) - padT - padB);
    const float cy = gy0 + gh * 0.5f;
    dusk::dashedLine(cv.dl, ImVec2(gx0, cy), ImVec2(gx0 + gw, cy), C.gridLine, cv.d(2.0f), cv.d(3.0f), 1.0f);

    // Sine Pitch Wobble LFO wave
    constexpr int kWobN = 64;
    ImVec2 wobPts[kWobN + 1];
    const float wobAmp = static_cast<float>(std::clamp(wobble / 4.0, 0.0, 1.0)) * (gh * 0.44f);
    const float cycles = static_cast<float>(std::clamp(0.8 + std::log2(1.0 + wobbleRate) * 0.85, 1.0, 4.5));
    const float phOfs = motion::sweep(ImGui::GetTime(), std::min(wobbleRate, 6.0) * 0.20);  // K-475 A1
    for (int i = 0; i <= kWobN; ++i) {
      const float u = static_cast<float>(i) / static_cast<float>(kWobN);
      const float v = std::sin((u * cycles + phOfs) * static_cast<float>(dsp::kTwoPi));
      wobPts[i] = ImVec2(gx0 + u * gw, cy - v * wobAmp);
    }
    dusk::glowPoly(cv.dl, wobPts, kWobN + 1, wobble > 0.01 ? violet : theme::withAlpha(violet, 0.45f), cv.d(1.55f), C.dark);

    // Spray scatter grain dots reflecting Pitch Rand, Time Jitter, and Stereo pan
    static constexpr float kDots[11][3] = {
        {0.08f, 0.28f, -0.75f}, {0.16f, 0.72f, 0.55f}, {0.24f, -0.22f, 0.10f}, {0.33f, -0.64f, -0.52f},
        {0.42f, 0.50f, 0.72f},  {0.51f, 0.16f, -0.20f}, {0.60f, -0.70f, 0.44f}, {0.69f, 0.56f, -0.82f},
        {0.78f, -0.36f, 0.62f}, {0.87f, 0.32f, 0.02f},  {0.94f, -0.16f, -0.44f}};
    const float randSpread = static_cast<float>(std::clamp(0.14 + (pitchRand / 3.0) * 0.86, 0.14, 1.0));
    const float jitShift = static_cast<float>(jitter) * 0.045f;
    for (int i = 0; i < 11; ++i) {
      const float xu = std::clamp(kDots[i][0] + (i % 2 == 0 ? 1.0f : -1.0f) * jitShift * (0.4f + 0.6f * std::fabs(kDots[i][1])), 0.04f, 0.96f);
      const float dx = gx0 + xu * gw;
      const float dy = cy - kDots[i][1] * randSpread * (gh * 0.44f);
      const ImU32 dc = panCol(kDots[i][2] * static_cast<float>(stereo));
      cv.dl->AddCircleFilled(ImVec2(dx, dy), cv.d(4.2f), theme::withAlpha(dc, C.dark ? 0.18f : 0.20f), 14);
      cv.dl->AddCircleFilled(ImVec2(dx, dy), cv.d(2.1f), dc, 12);
    }

    ImGui::PushFont(a.fontMonoBold, cv.font(7.4f));
    char sl[36], sr[20];
    std::snprintf(sl, sizeof sl, "WOBBLE %.2f st \xC2\xB7 %.1f Hz", wobble, wobbleRate);
    std::snprintf(sr, sizeof sr, "JITTER %.0f%%", jitter * 100.0);
    cv.dl->AddText(ImVec2(gx0, p0.y + cv.d(4.5f)), violet, sl);
    const ImVec2 srs = ui::TextSizeExact(sr);
    cv.dl->AddText(ImVec2(gx0 + gw - srs.x, p0.y + cv.d(4.5f)), C.mod, sr);
    ImGui::PopFont();

    ImGui::PushFont(a.fontMono, cv.font(7.2f));
    const float by = p1.y - cv.d(10.5f);
    char bl[24], br[24];
    std::snprintf(bl, sizeof bl, "\xC2\xB1%.2f st RND", pitchRand);
    std::snprintf(br, sizeof br, "STEREO %.0f%%", stereo * 100.0);
    cv.dl->AddText(ImVec2(gx0, by), C.textFaint, bl);
    const ImVec2 brs = ui::TextSizeExact(br);
    cv.dl->AddText(ImVec2(gx0 + gw - brs.x, by), C.textDim, br);
    ImGui::PopFont();
  }

  // ---- Middle Row (y=282, h=154): Grain Cloud Generator + Scan Transport & Key Mapping
  // Card 1: Grain Cloud Generator (Position, Spread, Grain Size, Density, Grain Shape, Tempo Sync)
  dusk::stripeCard(cv, 12, 282, 480, 154, C.hot);
  {
    char gcR[48];
    std::snprintf(gcR, sizeof gcR, "%s \xC2\xB7 %s \xC2\xB7 TUKEY %.0f%%", fmtTime(grSize).c_str(), fmtHz(density).c_str(), shape * 100.0);
    dusk::caption(cv, 22, 292, 460, "GRAIN CLOUD GENERATOR", gcR, C.hot);
  }
  dusk::knob(a, t, cv, GrPosition, 62, 314, 40, "Position", 86, C.hot, true, fmtPct);
  dusk::knob(a, t, cv, GrSpread, 154, 314, 40, "Spread", 86, C.hot, false, fmtPct);
  dusk::knob(a, t, cv, GrSize, 246, 314, 40, "Grain Size", 86, C.hot, false, fmtTime);
  dusk::knob(a, t, cv, GrDensity, 338, 314, 40, "Density", 86, C.mod, false, fmtHz);
  dusk::knob(a, t, cv, GrShape, 430, 314, 40, "Grain Shape", 86, C.hot, false, fmtPct);
  dusk::tintToggle(a, t, cv, GrTempoSync, 24, 402, 124, 22, "Tempo Sync", C.mod, 9.4f);
  granTelemetryBar(cv, 156, 402, 146, 22, "Level Mode", balanced ? "Balanced" : "Classic", balanced ? 1.0f : 0.35f,
                   balanced ? C.led : C.textDim, balanced ? C.led : C.textDim);
  {
    char ovStr[32];
    if (balanced) std::snprintf(ovStr, sizeof ovStr, "%.2fx \xC2\xB7 %+.1f dB", overlap, balDb);
    else std::snprintf(ovStr, sizeof ovStr, "%.2fx \xC2\xB7 0.35x", overlap);
    granTelemetryBar(cv, 310, 402, 170, 22, "Overlap", ovStr, static_cast<float>(std::clamp(overlap / 6.0, 0.05, 1.0)), C.mod);
  }

  // Card 2: Scan Transport & Key Mapping (Freeze, Loop, KeyMode, Speed, BaseNote, StepHold)
  dusk::stripeCard(cv, 502, 282, 406, 154, C.mod);
  {
    static const char* kKeyCap[3] = {"KEYS: PITCH", "KEYS: POSITION", "KEYS: STEPS"};
    dusk::caption(cv, 512, 292, 386, "SCAN TRANSPORT & KEY MAPPING", kKeyCap[keyMode], C.mod);
  }
  dusk::tintToggle(a, t, cv, GrFreeze, 514, 310, 114, 24, "Freeze Pos.", C.hot, 9.4f);
  dusk::tintToggle(a, t, cv, GrLoop, 634, 310, 72, 24, "Loop", C.mod, 9.4f);
  {
    static const char* kKeyLbl[3] = {"Pitch", "Position", "Steps"};
    dusk::tintSeg(a, t, cv, GrKeyMode, 714, 310, 182, 24, kKeyLbl, 3, C.mod, 9.2f);
  }
  dusk::knob(a, t, cv, GrSpeed, 574, 350, 38, "Speed", 104, C.led, false, fmtSpeed);
  dusk::knob(a, t, cv, GrBaseNote, 704, 350, 38, "Base Note", 104, C.mod, false, fmtBaseNote);
  dusk::knob(a, t, cv, GrTransientHold, 834, 350, 38, "Step Hold", 104, C.textDim, false, fmtTime);

  // ---- Bottom Row (y=446, h=144): Pitch/Wobble/Jitter/Stereo + Voice Envelope & Output
  // Card 3: Pitch, Wobble, Jitter & Stereo Field (6 knobs)
  dusk::stripeCard(cv, 12, 446, 554, 144, violet);
  {
    char pCap[44];
    std::snprintf(pCap, sizeof pCap, "\xC2\xB1%.2f st RND \xC2\xB7 %.1f Hz WOBBLE", pitchRand, wobbleRate);
    dusk::caption(cv, 22, 456, 534, "PITCH, WOBBLE, JITTER & STEREO FIELD", pCap, violet);
  }
  dusk::knob(a, t, cv, GrPitch, 62, 484, 42, "Pitch", 84, C.hot, false, fmtStSigned);
  dusk::knob(a, t, cv, GrPitchRand, 150, 484, 42, "Pitch Rand", 84, violet, false, fmtSt);
  dusk::knob(a, t, cv, GrWobble, 238, 484, 42, "Wobble", 84, violet, false, fmtSt);
  dusk::knob(a, t, cv, GrWobbleRate, 326, 484, 42, "Wobble Rate", 84, violet, false, fmtHz);
  dusk::knob(a, t, cv, GrJitter, 414, 484, 42, "Time Jitter", 84, C.mod, false, fmtPct);
  dusk::knob(a, t, cv, GrStereo, 502, 484, 42, "Stereo", 84, rose, false, fmtPct);

  // Card 4: Voice Envelope & Output (Attack, Release, Volume + live mini AR envelope scope)
  dusk::stripeCard(cv, 576, 446, 332, 144, C.led);
  dusk::caption(cv, 586, 456, 312, "VOICE ENVELOPE & OUTPUT", "8 POLY VOICES", C.led);
  dusk::knob(a, t, cv, GrAttack, 624, 484, 42, "Attack", 76, C.led, false, fmtTime);
  dusk::knob(a, t, cv, GrRelease, 704, 484, 42, "Release", 76, C.led, false, fmtTime);
  dusk::knob(a, t, cv, GrVolume, 784, 484, 42, "Volume", 76, C.hot, false, fmtPct);
  {
    auto [ep0, ep1] = dusk::well(cv, 828, 480, 70, 92);
    const float pad = cv.d(6.0f);
    const float gx0 = ep0.x + pad, gw = std::max(4.0f, (ep1.x - ep0.x) - pad * 2.0f);
    const float top = ep0.y + cv.d(12.0f), bot = ep1.y - cv.d(18.0f);
    const float aNorm = static_cast<float>(std::clamp(std::log(attack / 0.001) / std::log(4000.0), 0.0, 1.0));
    const float rNorm = static_cast<float>(std::clamp(std::log(release / 0.01) / std::log(800.0), 0.0, 1.0));
    const float ax = gx0 + gw * (0.08f + aNorm * 0.30f);
    const float rx = gx0 + gw * (0.92f - rNorm * 0.36f);
    const float susX = std::max(ax + cv.d(6.0f), rx);
    ImVec2 pts[4] = {ImVec2(gx0, bot), ImVec2(ax, top), ImVec2(susX, top), ImVec2(gx0 + gw, bot)};
    dusk::fillUnder(cv.dl, pts, 4, bot, C.led, 0.24f, 0.0f, top);
    dusk::glowPoly(cv.dl, pts, 4, C.led, cv.d(1.5f), C.dark);
    dusk::glowDot(cv.dl, pts[1], cv.d(2.2f), C.led, C.dark);
    dusk::glowDot(cv.dl, pts[2], cv.d(2.2f), C.led, C.dark);
    ImGui::PushFont(a.fontMono, cv.font(6.8f));
    char aStr[16], rStr[16];
    if (attack < 0.995) std::snprintf(aStr, sizeof aStr, "A%.0f", attack * 1000.0);
    else std::snprintf(aStr, sizeof aStr, "A%.1fs", attack);
    if (release < 0.995) std::snprintf(rStr, sizeof rStr, "R%.0f", release * 1000.0);
    else std::snprintf(rStr, sizeof rStr, "R%.1fs", release);
    const float ly = ep1.y - cv.d(11.0f);
    cv.dl->AddText(ImVec2(ep0.x + cv.d(4.0f), ly), C.textFaint, aStr);
    const ImVec2 rs = ui::TextSizeExact(rStr);
    cv.dl->AddText(ImVec2(ep1.x - cv.d(4.0f) - rs.x, ly), C.textFaint, rStr);
    ImGui::PopFont();
  }

  dusk::end(cv);
}

// ======================================================================= MIDI Out (600 x 458 design)
// Three equal columns (x 22 / 210 / 398, 180 wide) shared by every row: the output fields (channel and
// program, bank MSB and LSB, port and the device the notes go to), the controller page (a 3 x 3 grid: eight
// controllers with their value knob, their type button that opens the controller's set-up, and the note
// velocity scale), then the pitch bend range and the velocity curve. The page shown (1 to 9, eight of the 72
// controllers each) is per-person view state. MPE stays in Channel Settings.
void editorMidiOutFl(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  constexpr float kW = 600, kH = 458;
  constexpr const char* kType = "gl.midiout";
  ImGui::PushID(kType);
  const dusk::Canvas cv = dusk::begin(width, kW, kH);
  const auto& C = cv.c;
  const ImU32 col = duskr::familyColour(kType);
  const duskr::Grid g{22, 556, 8, 3};
  const float hw = (g.colW() - 8.0f) * 0.5f;
  duskr::titleBand(a, cv, kType, 0, 0, kW);

  // ---- output (y 44..94)
  auto fmtInt = [](double v) { return std::to_string(static_cast<int>(std::lround(v))); };
  auto fmtBank = [](double v) { return v < -0.5 ? std::string("off") : std::to_string(static_cast<int>(std::lround(v))); };
  duskr::section(cv, 12, 44, 576, 50, "", col);
  duskr::numField(a, t, cv, MoChannel, g.left(0), 56, hw, 26, "Channel", 300.0f, fmtInt);
  duskr::numField(a, t, cv, MoProgram, g.left(0) + hw + 8, 56, hw, 26, "Patch", 600.0f, fmtInt);
  duskr::numField(a, t, cv, MoBankMsb, g.left(1), 56, hw, 26, "Bank MSB", 600.0f, fmtBank);
  duskr::numField(a, t, cv, MoBankLsb, g.left(1) + hw + 8, 56, hw, 26, "Bank LSB", 600.0f, fmtBank);
  duskr::numField(a, t, cv, MoPort, g.left(2), 56, hw, 26, "Port", 300.0f, fmtInt);
  {
    const bool none = !a.midi || a.midi->output.empty();
    // K-518 (user approved 2026-12-11): no device is a state, in the dim ink (it read as an error in red)
    const std::string dev = none ? i18n::tr("No output") : a.midi->output;  // (where to set it: the hint)
    dusk::readoutSpan(cv, g.left(2) + hw + 8, 56, hw, 26, "", dev.c_str(), 0, 0, 0, C.textDim);
    if (ImGui::IsMouseHoveringRect(cv.p(g.left(2) + hw + 8, 56), cv.p(g.left(2) + g.colW(), 82)))
      a.setHint(keycaps::fill(none ? i18n::N_("No MIDI output device is set (Options > MIDI)") : i18n::N_("The MIDI output device: %s"), {dev}));
  }

  // ---- controllers (y 102..388)
  static std::map<uint64_t, int> pages;  // the page shown, per plugin (view state)
  int& page = pages[t.key()];
  constexpr int kPages = kMoKnobs / 8;
  page = std::clamp(page, 0, kPages - 1);
  char pl[24];
  std::snprintf(pl, sizeof pl, "page %d / %d", page + 1, kPages);
  duskr::section(cv, 12, 102, 576, 286, "CONTROLLERS", col);
  {
    const float bx = 588 - 10 - 24, tw = 64;  // next button, the page text (tw wide, 6 apart), previous button
    const bool nextHit = duskr::button(a, cv, "##pgn", bx, 108, 24, 20, ">", false, page < kPages - 1, "Next page of controllers");
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Next page of controllers"), pl);  // K-475 A8c
    if (nextHit) page = std::min(kPages - 1, page + 1);
    ImGui::PushFont(app().fontMono, cv.font(9.6f));
    const ImVec2 ts = ui::TextSizeExact(pl);
    cv.dl->AddText(ImVec2(cv.p(bx - 6 - tw * 0.5f, 0).x - ts.x * 0.5f, cv.p(0, 112).y), C.textDim, pl);
    ImGui::PopFont();
    const bool prevHit = duskr::button(a, cv, "##pgp", bx - 12 - tw - 24, 108, 24, 20, "<", false, page > 0, "Previous page of controllers");
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Previous page of controllers"), pl);  // K-475 A8c
    if (prevHit) page = std::max(0, page - 1);
  }
  static const char* types[5] = {"CC", "RPN", "NRPN", "AT", "Note"};
  for (int i = 0; i < 9; ++i) {
    const int k = i < 8 ? page * 8 + i : kMoKnobs;
    const float x = g.left(i % 3), y = 132.0f + 84.0f * static_cast<float>(i / 3);
    ImGui::PushID(i + 1000);
    dusk::subCard(cv, x, y, g.colW(), 76);
    if (k < kMoKnobs) {
      duskr::sideKnob(a, t, cv, moKnob(k, MoKnobValue), x + 10, y + 14, 48, nullptr, 0.0f, col);
      char lbl[24];
      std::snprintf(lbl, sizeof lbl, "%s %d", types[std::clamp(ival(st, moKnob(k, MoKnobType)), 0, 4)], ival(st, moKnob(k, MoKnobNumber)));
      const bool cfgHit = duskr::button(a, cv, "##cfg", x + 68, y + 12, g.colW() - 78, 24, lbl, false, true, "Set up this controller: type, number, channel, range"); gsf::live::item(("controllers/controller[#controller:" + std::to_string(k + 1) + "]/setup").c_str());
      if (a11ytree::collecting())  // K-475 A8c: the controller's setup, its type and number as the value
        a11ytree::node(a11y::Role::Button, std::string(i18n::tr("Set up controller")) + " " + std::to_string(k + 1), lbl);
      if (cfgHit)
        ImGui::OpenPopup("##knobcfg");
      const ParamId vp = t.pid(moKnob(k, MoKnobValue));
      char vb[48];
      std::snprintf(vb, sizeof vb, "%d  \xC2\xB7  knob %d", static_cast<int>(std::lround(pui::shownValue(a, vp, val(st, moKnob(k, MoKnobValue))))), k + 1);
      ImGui::PushFont(app().fontMono, cv.font(9.8f));
      cv.dl->AddText(cv.p(x + 70, y + 46), C.textDim, vb);
      ImGui::PopFont();
      if (ImGui::BeginPopup("##knobcfg")) {
        ImGui::TextDisabled(i18n::tr("Controller %d"), k + 1);
        pui::segmented(a, t, moKnob(k, MoKnobType), 260, types);
        pui::stepper(a, t, moKnob(k, MoKnobNumber), 110, "Number");
        pui::stepper(a, t, moKnob(k, MoKnobChannel), 110, "Channel (0 = plugin)");
        pui::stepper(a, t, moKnob(k, MoKnobMin), 110, "Min");
        pui::stepper(a, t, moKnob(k, MoKnobMax), 110, "Max");
        ImGui::EndPopup();
      }
    } else {
      duskr::sideKnob(a, t, cv, MoVelocity, x + 10, y + 14, 48, "Velocity", g.colW() - 78, col);
    }
    ImGui::PopID();
  }

  // ---- bend and velocity curve (y 396..446)
  duskr::section(cv, 12, 396, 576, 50, "", col);
  duskr::numField(a, t, cv, MoBendRange, g.left(0), 408, g.colW(), 26, "Bend range", 300.0f,
                  [](double v) { return std::to_string(static_cast<int>(std::lround(v))) + " st"; });
  static const char* vc[4] = {"Linear", "Soft", "Hard", "Fixed 100"};
  dusk::segSwitch(a, t, cv, MoVelCurve, g.left(1), 408, g.spanW(1, 2), 26, vc, 4);
  dusk::end(cv);
  ImGui::PopID();
}

// ======================================================================= Hardware Insert (K-101; 564 x 280 design)
// Three equal columns (x 22 / 198 / 374, 168 wide) shared by the three rows: where it goes and comes back
// (send pair, return pair, stereo or mono return), the three levels, then the round trip, its offset, the
// ping that measures it (written into the project as one undo step) and whether the device has the pairs.
void editorHwInsert(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  constexpr float kW = 564, kH = 280;
  constexpr const char* kType = "gl.hwinsert";
  ImGui::PushID(kType);
  const dusk::Canvas cv = dusk::begin(width, kW, kH);
  const auto& C = cv.c;
  const ImU32 col = duskr::familyColour(kType);
  const duskr::Grid g{22, 520, 8, 3};
  duskr::titleBand(a, cv, kType, 0, 0, kW);

  // ---- routing (y 44..112)
  duskr::section(cv, 12, 44, 540, 68, "", col);
  dusk::caption(cv, g.left(0), 54, g.colW(), "SEND");
  dusk::caption(cv, g.left(1), 54, g.colW(), "RETURN");
  dusk::caption(cv, g.left(2), 54, g.colW(), "INPUT");
  dusk::comboField(a, t, cv, HwSend, g.left(0), 72, g.colW(), 26);
  dusk::comboField(a, t, cv, HwReturn, g.left(1), 72, g.colW(), 26);
  duskr::toggleSeg(a, t, cv, HwReturnMono, g.left(2), 72, g.colW(), 26, "Stereo", "Mono");

  // ---- levels (y 120..208)
  duskr::section(cv, 12, 120, 540, 88, "", col);
  const int knobs[3] = {HwSendGain, HwReturnGain, HwMix};
  static const char* names[3] = {"Send level", "Return level", "Mix"};
  for (int i = 0; i < 3; ++i) duskr::sideKnob(a, t, cv, knobs[i], g.left(i) + 8, 138, 52, names[i], g.colW() - 70, col);

  // ---- round trip (y 216..268)
  auto rt = t.isChannel() ? nullptr : a.builder.effectRuntime(t.owner, t.slot);
  auto* fx = rt ? dynamic_cast<HwInsertFx*>(rt->fx.get()) : nullptr;
  const bool connected = rt && rt->bands[2].load() > 0.5f;
  const bool pinging = rt && rt->bands[1].load() > 0.5f;
  duskr::section(cv, 12, 216, 540, 52, "", col);
  duskr::numField(a, t, cv, HwLatency, g.left(0), 229, g.colW(), 26, "Round trip", 2000.0f,
                  [](double v) { return std::to_string(static_cast<long>(std::lround(v))) + " smp"; });
  duskr::numField(a, t, cv, HwOffset, g.left(1), 229, g.colW(), 26, "Offset", 400.0f,
                  [](double v) { return std::to_string(static_cast<long>(std::lround(v))) + " smp"; });
  const bool canPing = fx && connected && ival(st, HwSend) > 0;
  const float pw = (g.colW() - 8.0f) * 0.5f;
  const bool pingHit = duskr::button(a, cv, "##ping", g.left(2), 229, pw, 26, pinging ? "Pinging" : "Ping", pinging, canPing || pinging,
                                     canPing ? "Send one click out and time how long it takes to come back: that is the round trip"
                                             : "The ping needs a send and a return the audio device has");
  if (a11ytree::collecting()) {  // K-475 A8c: measures the round trip (disabled without a send and a return)
    a11ytree::node(a11y::Role::Button, i18n::tr(pinging ? "Pinging" : "Ping"));
    if (!(canPing || pinging)) a11ytree::states(a11y::state::Disabled);
  }
  if (pingHit && canPing)
    fx->requestPing();
  // A ping that ended since it was asked for writes its result (one undo step).
  static std::map<uint64_t, int> done;  // per insert: the last ping serial seen
  if (fx) {
    int& seen = done[t.key()];
    const int serial = fx->pingSerial();
    if (serial != seen) {
      seen = serial;
      const int r = fx->pingResult();
      if (r >= 0) {
        a.doc.setParam(t.pid(HwLatency), r, false);
        a.notify(i18n::plural(r, "Round trip: %d sample", "Round trip: %d samples"), false);
      } else if (r == -2) {
        a.notify("No click came back within a second: check the cables and the return input", true);
      }
    }
  }
  if (rt) {
    const float sx = g.left(2) + pw + 8;
    const ImVec2 lc = cv.p(sx + 6, 242);
    cv.dl->AddCircleFilled(lc, cv.d(3.5f), connected ? C.led : C.danger, 12);
    ImGui::PushFont(nullptr, cv.font(10.0f));
    const float ty = theme::textTop(ImGui::GetFont(), cv.font(10.0f), cv.p(0, 229).y, cv.d(26));
    cv.dl->AddText(ImVec2(cv.p(sx + 14, 0).x, ty), connected ? C.textDim : C.danger, connected ? "connected" : "not connected");
    ImGui::PopFont();
    if (!connected && ImGui::IsMouseHoveringRect(cv.p(sx, 229), cv.p(g.left(2) + g.colW(), 255)))
      a.setHint("The audio device has no such output pair or input: the insert passes the sound on unchanged");
  }
  dusk::end(cv);
  ImGui::PopID();
}

// B2: the Level switch on the plugin header row (b2ed strip pass).
constexpr pui::HeaderPartsEntry kHeaderParts[] = {
    {"gl.granular", b2ed::stripParts<editorGranularFl, 480, 632, 25>},
};

}  // namespace

pui::HeaderPartsFn flSynth2HeaderParts(const std::string& type) { return pui::findParts(kHeaderParts, type); }

bool drawFlSynthEditor2(App& a, const PluginTarget& t, float width) {
  const PluginState* st = t.state(a.doc.song());
  if (!st) return false;
  const std::string& ty = st->type;
  if (ty == "gl.fm") editorFmFl(a, t, width);
  else if (ty == "gl.sampler") editorSamplerFl(a, t, width);
  else if (ty == "gl.granular") editorGranularFl(a, t, width);
  else if (ty == "gl.midiout") editorMidiOutFl(a, t, width);
  else if (ty == "gl.hwinsert") editorHwInsert(a, t, width);
  else return false;
  return true;
}

}  // namespace gl
