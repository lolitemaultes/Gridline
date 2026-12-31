// Gridline — "models" pack: Membrane Pad editor (gl.membranepad), 1096 x 324 design.
//   title band: wordmark; on the right the read-out (the modal engine's fundamental and ring time, or the
//   reference engine's lowest line and its ring time), Output, the Strike pad and the engine switch
//   (Modal / Reference);
//   the drum model's eight cards on one fourteen-column grid (membrane_ui.cpp).
#include <cmath>
#include "../../app/KeyLight.h"
#include "drums.h"
#include "../spacefx/hb2_row.h"
#include "membrane_ui.h"

namespace gl::packs::models {

void drawMembranePadB21(App& a, const PluginTarget& t, float width);

namespace {
using namespace dr;
using namespace b21;
constexpr float kW = 1096.0f, kH = 324.0f;
constexpr const char* kType = "gl.membranepad";
constexpr float kEngW = 200, kStrW = 96, kOutW = 150, kTy = 7;
constexpr float kEngX = kW - kPad - kEngW, kStrX = kEngX - kGap - kStrW, kOutX = kStrX - kGap - kOutW;
// The band's right slot before the engine: the read-out (right-aligned at kOutX - 12), Output, Strike.
float readoutW(const Canvas& cv, const PluginState& st, bool ref) {
  const std::string ro = membraneReadout(st, PdModel, ref);
  return lg::textW(cv, app().fontMono, lg::kFValue, ro.c_str());
}
void padSlot(App& a, const PluginTarget& t, const Canvas& cv, const PluginState& st, bool ref) {
  const ImU32 outCol = theme::litRole(theme::role::kSnap), hot = cv.c.hot;
  {  // read-out
    const std::string ro = membraneReadout(st, PdModel, ref);
    lg::textRight(cv, app().fontMono, lg::kFValue, kOutX - 12, kTy + 6, cv.c.textDim, ro.c_str());
    const float tw = lg::textW(cv, app().fontMono, lg::kFValue, ro.c_str());
    hintOver(a, cv, kOutX - 12 - tw, kTy, tw, kCtl,
             ref ? "The longest heard line's pitch and ring time (Size, Decay, Pitch)" : "The membrane's fundamental and ring time (Size, Tension, Pitch, Decay)");
  }
  lg::valueBar(a, t, cv, PdOutput, kOutX, kTy, kOutW, kCtl, "Output", outCol, [](double v) { return pctText(v); });
  {  // Strike: plays C5 while held
    const ImVec2 p0 = cv.p(kStrX, kTy), p1 = cv.p(kStrX + kStrW, kTy + kCtl);
    ImGui::SetCursorScreenPos(p0);
    ImGui::InvisibleButton("##strike", ImVec2(p1.x - p0.x, p1.y - p0.y));
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Strike"));  // K-475 A8c: plays the pad while held
    const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    lg::face(cv, p0, p1, act, hov, hot);
    if (t.isChannel()) keylight::drawFlash(cv.dl, p0, p1, hot, keylight::flashAny(a, t.owner) * (cv.c.dark ? 1.0f : 0.45f), cv.d(4.0f));
    lg::faceLabel(cv, p0, p1, act, hov, hot, i18n::tr("Strike"));
    if (ImGui::IsItemActivated()) a.engine.noteOn(t.owner, 60, 0.9f);
    if (ImGui::IsItemDeactivated()) a.engine.noteOff(t.owner, 60);
    if (hov) a.setHint(i18n::tr("Strikes the drum (C5) while held"));
    lg::geo("btn", "Strike", kStrX, kTy, kStrW, kCtl);
  }
}
// B2: the read-out, Output, Strike and the engine on the plugin header row.
pui::HeaderParts padHeader(App& a, const PluginTarget& t) {
  pui::HeaderParts p;
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return p;
  const bool ref = k401fx::pv(*sp, PdEngine, 1) >= 0.5f;
  const float rw = readoutW(hb2::rowCanvas(0, 0, kCtl), *sp, ref);
  hb2::Row()
      .slot(kOutX - 12 - rw, kStrX + kStrW, kTy, kCtl,
            [](App& a2, const PluginTarget& t2, const Canvas& cv) {
              const PluginState* s2 = t2.state(a2.doc.song());
              if (s2) padSlot(a2, t2, cv, *s2, k401fx::pv(*s2, PdEngine, 1) >= 0.5f);
            })
      .choice(a, t, PdEngine, i18n::N_("Engine"),
              i18n::N_("Engine: modal (modes of a membrane; the key transposes the drum; older projects) or reference (a bank of comb "
                       "lines; the key does not transpose; new instances and imported files)"))
      .into(p);
  return p;
}
const pui::HeaderPartsReg kPadHeader(kType, padHeader);

}  // namespace

void drawMembranePadB21(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  const bool ref = k401fx::pv(st, PdEngine, 1) >= 0.5f;
  ImGui::PushID(kType);
  // B2: under the plugin header the read-out, Output, Strike and the engine are on its row (padHeader) and the
  // band is left out; drawn alone (a device chain card) the editor keeps its band with them.
  const bool hdr = pui::headerDrawn(t);
  hb2::trace(t, kType, !hdr);
  const Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : 0.0f);
  lg::traceCanvas(cv);
  k401fx::titleBand(a, cv, kType, kW, hdr ? 0 : kW - kOutX + 200);
  if (!hdr) {
    padSlot(a, t, cv, st, ref);
    static const char* kEng[2] = {"Modal", "Reference"};
    static const char* kEngHint[2] = {"modes of a membrane; the key transposes the drum (older projects)",
                                      "a bank of comb lines; the key does not transpose (new instances and imported files)"};
    engineSwitch(a, t, cv, PdEngine, kEngX, kTy, kEngW, kEng, kEngHint);
  }

  drawMembraneModel(a, t, cv, st, PdModel, kPad, 44, kW - 2 * kPad, ref);
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::models
