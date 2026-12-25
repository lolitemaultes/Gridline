// Gridline — "spectral" pack: Stereo Spread editor (gl.spread), 740 x 414 design.
//   title band (wordmark, tagline; Enabled (reference engine) and the engine switch on the right);
//   the stereo image: a half-disc scope of the output (and the input, faint) from the running effect, with the
//   correlation bar, beside the Method card (four methods, separation before or after);
//   Width, Bass and Output cards.
// Grid: cards 12 px from the edges and 8 px apart; knob rows 26 px under a card's top.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>
#include "../../app/App.h"
#include "../../engine/Program.h"
#include "../spacefx/hb2_row.h"
#include "../spacefx/k401fx_ui.h"
#include "spectral.h"

namespace gl::packs::spectral {

void editorSpreadK401(App& a, const PluginTarget& t, float width);

namespace {

using namespace k401fx;

constexpr float kW = 740.0f, kH = 414.0f;
constexpr const char* kType = "gl.spread";
constexpr double kPiD = 3.14159265358979323846;

// B2: the engine on the plugin header row (K-543, batch 3 review: Enabled moved into the body, the stereo image card's
// title row, so the header keeps the plugin's name: with it the row was too full and the wordmark folded to its icon).
pui::HeaderParts spreadHeader(App& a, const PluginTarget& t) {
  pui::HeaderParts p;
  hb2::Row r;
  r.choice(a, t, SrModel, i18n::N_("Engine"), i18n::N_("Engine: the legacy spread or the reference")).into(p);
  return p;
}
const pui::HeaderPartsReg kSpreadHeader(kType, spreadHeader);

}  // namespace

void editorSpreadK401(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  const bool ref = iv(st, SrModel, 1) == 1;
  const bool enabled = !ref || bv(st, SrEnabled, true);
  const bool showPre = ref && bv(st, SrPreMonitor, true), showPost = !ref || bv(st, SrPostMonitor, true);
  std::shared_ptr<EffectRuntime> rt = t.isChannel() ? nullptr : a.builder.effectRuntime(t.owner, t.slot);
  const SpectralFx* fx = rt ? dynamic_cast<const SpectralFx*>(rt->fx.get()) : nullptr;
  ImGui::PushID(kType);
  // B2: under the plugin header its switches are on its row (spreadHeader) and the band is left out.
  const bool hdr = pui::headerDrawn(t);
  hb2::trace(t, kType, !hdr);
  const Canvas cv = dusk::begin(width, kW, kH, hdr ? kBand : 0.0f);
  const auto& C = cv.c;
  const ImU32 col = theme::litRole(theme::role::kGraph), colB = theme::litRole(theme::role::kPaint), colOut = theme::litRole(theme::role::kStamp);

  titleBand(a, cv, kType, kW, hdr ? 0 : ref ? 330 : 200);
  if (!hdr) {
    static const char* kEngines[2] = {"Legacy", "Reference"};
    dusk::segSwitch(a, t, cv, SrModel, kW - kPad - 184, 9, 184, kRowH, kEngines, 2);
    if (ref) dusk::togglePill(a, t, cv, SrEnabled, kW - kPad - 184 - kGap - 120, 9, 120, kRowH, "Enabled");
  }

  // ---- stereo image (x 12..492, y 44..254)
  constexpr float sx = kPad, sy = 44, sw = 480, sh = 210;
  {
    dusk::well(cv, sx, sy, sw, sh);
    heading(cv, sx + 10, sy + 8, 112, i18n::tr("STEREO IMAGE"), nullptr);  // (Enabled sits after it)
    if (ref) {
      if (hdr) {  // (without the header, the title band carries it)
        dusk::OnOffOpts eo;
        dusk::onOff(a, t, cv, SrEnabled, sx + 130, sy + 6, 120, 18, "Enabled", eo);
        togglelog::noteBox("spread::switch", "Enabled", cv.p(sx + 130, sy + 6), cv.p(sx + 250, sy + 24));
      }
      dusk::togglePill(a, t, cv, SrPreMonitor, sx + sw - 12 - 164, sy + 6, 78, 18, "Input", false);  // K-542: worded, as Output beside it
      dusk::togglePill(a, t, cv, SrPostMonitor, sx + sw - 12 - 78, sy + 6, 78, 18, "Output", false);  // K-542: worded face
    }
    const ImVec2 c = cv.p(sx + sw * 0.5f, sy + sh - 34);
    const float R = cv.d(std::min(sw * 0.5f - 30.0f, sh - 80.0f));  // ("M" keeps a gap under the Enabled switch)
    cv.dl->PathArcTo(c, R, static_cast<float>(kPiD), static_cast<float>(2 * kPiD), 48);
    cv.dl->PathStroke(C.gridLine, 0, 1.0f);
    cv.dl->AddLine(ImVec2(c.x - R, c.y), ImVec2(c.x + R, c.y), C.gridLine, 1.0f);
    cv.dl->AddLine(c, ImVec2(c.x, c.y - R), C.gridSub, 1.0f);
    cv.dl->AddLine(c, ImVec2(c.x - R * 0.7071f, c.y - R * 0.7071f), C.gridSub, 1.0f);
    cv.dl->AddLine(c, ImVec2(c.x + R * 0.7071f, c.y - R * 0.7071f), C.gridSub, 1.0f);
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    cv.dl->AddText(ImVec2(c.x - R * 0.7071f - cv.d(14.0f), c.y - R * 0.7071f - cv.d(14.0f)), C.textDim, "L");
    cv.dl->AddText(ImVec2(c.x + R * 0.7071f + cv.d(5.0f), c.y - R * 0.7071f - cv.d(14.0f)), C.textDim, "R");
    cv.dl->AddText(ImVec2(c.x - cv.d(3.0f), c.y - R - cv.d(14.0f)), C.textDim, "M");
    togglelog::noteBox("spread::graph", "M", ImVec2(c.x - cv.d(3.0f), c.y - R - cv.d(14.0f)), ImVec2(c.x + cv.d(3.0f), c.y - R - cv.d(3.0f)));
    ImGui::PopFont();
    if (fx) {
      float l[128], r[128], il[128], ir[128];
      float mx = 1e-4f;
      for (int i = 0; i < 128; ++i) {
        l[i] = fx->tel.wave[static_cast<size_t>(i * 2)].load(std::memory_order_relaxed);
        r[i] = fx->tel.wave[static_cast<size_t>(i * 2 + 1)].load(std::memory_order_relaxed);
        il[i] = showPre ? fx->tel.a[static_cast<size_t>(i)].load(std::memory_order_relaxed) : 0.f;
        ir[i] = showPre ? fx->tel.b[static_cast<size_t>(i)].load(std::memory_order_relaxed) : 0.f;
        if (std::fabs(il[i]) > 50) il[i] = 0;  // unwritten slots
        if (std::fabs(ir[i]) > 50) ir[i] = 0;
        mx = std::max({mx, std::hypot(l[i], r[i]), std::hypot(il[i], ir[i])});  // (a point's distance from the centre: none leaves the half circle)
      }
      const float k = R * 0.9f / std::max(0.05f, mx);
      auto dot = [&](float a1, float b1, ImU32 cc, float rad) {
        const float m = (a1 + b1) * 0.7071f, sd = (b1 - a1) * 0.7071f;
        cv.dl->AddCircleFilled(ImVec2(c.x + sd * k, c.y - std::fabs(m) * k), rad, cc);
      };
      if (showPre)
        for (int i = 0; i < 128; ++i) dot(il[i], ir[i], theme::withAlpha(C.textDim, 0.55f), cv.d(1.5f));
      if (showPost)
        for (int i = 0; i < 128; ++i) dot(l[i], r[i], theme::withAlpha(col, 0.9f), cv.d(1.7f));
    } else {
      tag(cv, sx + sw * 0.5f, sy + sh * 0.45f, i18n::tr("the scope shows while the effect runs on a mixer track"), C.textDim, 0);
    }
    if (!enabled) {  // inside the graph, on a plain base (the graph's lines stay out of the words)
      const char* off = i18n::tr("ENGINE OFF: THE SIGNAL PASSES UNCHANGED");
      ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
      const float half = ui::TextSizeExact(off).x * 0.5f + cv.d(8.0f);  // as wide as the words: they are longer in other languages
      ImGui::PopFont();
      const ImVec2 b0 = cv.p(sx + sw * 0.5f, sy + 84), b1 = cv.p(sx + sw * 0.5f, sy + 104);
      cv.dl->AddRectFilled(ImVec2(b0.x - half, b0.y), ImVec2(b1.x + half, b1.y), C.wellBg, cv.d(3.0f));
      tag(cv, sx + sw * 0.5f, sy + 88, off, colB, 0, true);
    }
    // correlation bars (y sh - 20)
    const float post = fx ? fx->tel.v[TvCorrelation].load(std::memory_order_relaxed) : 1.0f;
    const float pre = fx ? fx->tel.v[TvSrPreCorr].load(std::memory_order_relaxed) : 1.0f;
    auto bar = [&](float x0, float w, float corr, bool on, const char* label) {
      const float y = sy + sh - 18;
      tag(cv, x0, y - 2, label, C.textDim, -1, true);
      const ImVec2 b0 = cv.p(x0 + 34, y), b1 = cv.p(x0 + w, y + 6);
      cv.dl->AddRectFilled(b0, b1, C.fieldBg, cv.d(2.0f));
      const float cx = (b0.x + b1.x) * 0.5f;
      cv.dl->AddLine(ImVec2(cx, b0.y - cv.d(2.0f)), ImVec2(cx, b1.y + cv.d(2.0f)), C.textDim, 1.0f);
      if (on && fx) {
        const float vx = cx + std::clamp(corr, -1.0f, 1.0f) * (b1.x - b0.x) * 0.5f;
        cv.dl->AddRectFilled(ImVec2(std::min(cx, vx), b0.y + 1), ImVec2(std::max(cx, vx), b1.y - 1), corr < 0 ? C.danger : col, cv.d(2.0f));
      }
    };
    if (ref) {
      bar(sx + 14, sw * 0.5f - 60, pre, showPre, i18n::tr(C_("signal level", "IN")));
      bar(sx + sw * 0.5f - 34, sw * 0.5f - 60, post, showPost, i18n::tr(C_("signal level", "OUT")));
    } else {
      bar(sx + 14, sw - 120, post, showPost, i18n::tr(C_("signal level", "OUT")));
    }
    char b[48];
    std::snprintf(b, sizeof b, "%+.2f", static_cast<double>(post));
    tag(cv, sx + sw - 14, sy + sh - 20, fx ? b : "--", C.text, 1);
  }

  // ---- Method card (x 500..728, y 44..254)
  {
    constexpr float mx = sx + sw + kGap, mw = kW - kPad - mx;
    section(cv, mx, sy, mw, sh, i18n::tr("METHOD"), col);
    static const char* kMethods[4] = {i18n::N_("Complement"), i18n::N_("Haas"), i18n::N_("Chorus"), i18n::N_("Mid-side")};
    choiceList(a, t, cv, SrMode, mx + 12, sy + 28, mw - 24, 24, 6, kMethods);
    tag(cv, mx + 12, sy + 152, i18n::tr("SEPARATION"), C.textDim, -1, true);
    static const char* kPos[2] = {"Before", "After"};
    dusk::segSwitch(a, t, cv, SrPosition, mx + 12, sy + 168, mw - 24, 26, kPos, 2, 11.0f);
  }

  // ---- cards (y 262..402)
  constexpr float cy = 262, ch = 140;
  {
    constexpr float wx = kPad, ww = 268;
    section(cv, wx, cy, ww, ch, i18n::tr("WIDTH"), col);
    knobRow(a, t, cv,
            {{SrSpread, "Spread", pct},
             {SrSeparation, "Separation", [](double v) { char b[16]; std::snprintf(b, sizeof b, "%+.0f%%", v * 100); return std::string(b); }},
             {SrOffset, "L/R offset", [](double v) { char b[16]; std::snprintf(b, sizeof b, "%+.1f ms", v); return std::string(b); }}},
            wx + 8, cy + 26, ww - 16, col);
    tag(cv, wx + 12, cy + 90, i18n::tr("POLARITY"), C.textDim, -1, true);
    static const char* kInv[4] = {"Normal", "L", "R", "Both"};
    dusk::segSwitch(a, t, cv, SrInvert, wx + 12, cy + 104, ww - 24, kRowH, kInv, 4);
  }
  {
    constexpr float bx = kPad + 268 + kGap, bw = 216;
    section(cv, bx, cy, bw, ch, i18n::tr("BASS"), colB);
    const bool split = ref ? (bv(st, SrLowBypass) || bv(st, SrBassMono)) : bv(st, SrBassMono);
    if (ref) {
      const float hw = (bw - 24 - kGap) * 0.5f;
      dusk::togglePill(a, t, cv, SrBassMono, bx + 12, cy + 28, hw, kRowH, "Mono bass", false);  // K-542: worded faces
      dusk::togglePill(a, t, cv, SrLowBypass, bx + 12 + hw + kGap, cy + 28, hw, kRowH, "Low bypass", false);
    } else {
      dusk::togglePill(a, t, cv, SrBassMono, bx + 12, cy + 28, bw - 24, kRowH, "Mono bass", false);
    }
    ImGui::BeginDisabled(!split);
    knob(a, t, cv, ref ? SrLowFreq : SrBassFreq, bx + bw * 0.5f, cy + 62, ref ? C_("crossover frequency", "Split") : "Bass freq", colB, bw - 16, hz);
    ImGui::EndDisabled();
    if (!split) veil(cv, bx + 8, cy + 60, bw - 16, 60, "");
  }
  {
    constexpr float ox = kPad + 268 + kGap + 216 + kGap, ow = kW - kPad - ox;
    section(cv, ox, cy, ow, ch, i18n::tr("OUTPUT"), colOut);
    knobRow(a, t, cv,
            {{SrPan, "Pan",
              [](double v) {
                if (std::fabs(v) < 0.005) return std::string("C");
                char b[16];
                std::snprintf(b, sizeof b, "%.0f%s", std::fabs(v) * 100, v < 0 ? "L" : "R");
                return std::string(b);
              }},
             {SrVolume, "Volume", {}}},
            ox + 8, cy + 26, ow - 16, colOut);
    const float hw = (ow - 24 - kGap) * 0.5f;
    dusk::togglePill(a, t, cv, SrMonoCheck, ox + 12, cy + 104, hw, kRowH, "Mono check", false);
    dusk::togglePill(a, t, cv, SrDcBlock, ox + 12 + hw + kGap, cy + 104, hw, kRowH, "Remove DC", false);
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::spectral
