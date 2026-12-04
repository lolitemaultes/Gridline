// Gridline — "utility" pack: editors for the EQ / filter / routing plugins and
// the dispatcher (visual editors live in utility_view_ui.cpp).
#include "../../core/I18n.h"
#include "../../engine/FlFilterRef.h"
#include "../PacksUi.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <cstdio>
#include <map>
#include <random>
#include "../../core/Params.h"
#include "../../engine/Dsp.h"
#include "../../app/DrawSmoothUi.h"
#include "utility_widgets.h"

namespace gl::packs::utility {

void editorMuteB21(App& a, const PluginTarget& t, float width);          // utility_b21_ui.cpp
void editorStereoMatrixB21(App& a, const PluginTarget& t, float width);  // utility_b21_ui.cpp

using theme::pal;

namespace {

}  // namespace
// ------------------------------------------------- reference skin helpers

const skin::Skin& fruitySkin(uint32_t fill) {
  static std::map<uint32_t, skin::Skin> cache;
  auto it = cache.find(fill);
  if (it != cache.end()) return it->second;
  skin::Skin s = skin::Skin::fl(0x31373B, 0x3C4346, 0x464E51, fill, 0x3F484D, 0xA2B0B7);
  s.pillBg = skin::hex(0x444D53);
  s.valueBg = skin::hex(0x656F74);
  s.valueText = skin::hex(fill);
  s.rail = skin::hex(0x464E51);
  s.handle = skin::hex(0x30373A);
  s.graphCurve = skin::lighten(skin::hex(fill), 0.2f);
  return cache.emplace(fill, s).first->second;
}

namespace {
// Shared frame of a wheel module: well, wheel on the left, caption pill;
// returns the module geometry (skin::module, Q-7 shared inset).
skin::Module boxFrame(App& a, const PluginTarget& t, int param, const skin::Form& F, float x, float y, float w, float h, const skin::Skin& k,
                      const char* caption, bool& changed) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const skin::Module m = skin::module(F, x, y, w, h);
  skin::well(dl, m.b0, m.b1, k, 4 * F.s);
  changed = skin::wheel(a, t, param, m.wheelTl, m.wheelSize, k, skin::WheelBigLine);
  skin::pill(dl, m.pill0, m.pill1, k, caption, F.font(8.5f));
  return m;
}
}  // namespace

bool sliderBox(App& a, const PluginTarget& t, int param, const skin::Form& F, float x, float y, float w, float h, const skin::Skin& k,
               const char* caption) {
  bool ch = false;
  const skin::Module m = boxFrame(a, t, param, F, x, y, w, h, k, caption, ch);
  ch |= skin::hslider(a, t, param, m.row0, ImVec2(m.row1.x - m.row0.x, m.row1.y - m.row0.y), k);
  return ch;
}

bool menuParamBox(App& a, const PluginTarget& t, int param, const skin::Form& F, float x, float y, float w, float h, const skin::Skin& k,
                  const char* caption) {
  bool ch = false;
  const skin::Module m = boxFrame(a, t, param, F, x, y, w, h, k, caption, ch);
  const float rh = std::max(m.row1.y - m.row0.y, 16.0f * F.s * 0.8f);
  ch |= skin::menuBox(a, t, param, ImVec2(m.row0.x, m.row1.y - rh), ImVec2(m.row1.x - m.row0.x, rh), k, F.font(8.5f));
  return ch;
}

void soberPanel(ImDrawList* dl, const skin::Form& F, float x, float y, float w, float h, const skin::Skin& k, const char* caption) {
  skin::well(dl, F.p(x, y), F.p(x + w, y + h), k, 3 * F.s);
  if (caption && *caption) skin::text(dl, F.p(x + 6, y + 3), k.textDim, caption, F.font(8.0f));
}


void editorCurveEqB21(App& a, const PluginTarget& t, float width);  // utility_curveeq_ui.cpp
void editorFreeFilterB21(App& a, const PluginTarget& t, float width);  // utility_filters_ui.cpp
void editorQuickLpB21(App& a, const PluginTarget& t, float width);
void editorBassBoostB21(App& a, const PluginTarget& t, float width);

bool drawEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return false;
  const std::string& type = sp->type;
  if (type.compare(0, 3, "gl.") != 0) return false;
  width = std::max(width, 360.0f);
  if (type == "gl.drawneq") editorCurveEqB21(a, t, width);
  else if (type == "gl.bankeq") editorBankEq(a, t, width);
  else if (type == "gl.freefilter") editorFreeFilterB21(a, t, width);
  else if (type == "gl.fastlp") editorQuickLpB21(a, t, width);
  else if (type == "gl.bassboost") editorBassBoostB21(a, t, width);
  else if (type == "gl.scope") editorScope(a, t, width);
  else if (type == "gl.spectro") editorSpectro(a, t, width);
  else if (type == "gl.meter") editorMeter(a, t, width);
  else if (type == "gl.clock") editorClock(a, t, width);
  else if (type == "gl.notes") editorNotes(a, t, width);
  else if (type == "gl.mute") editorMuteB21(a, t, width);
  else if (type == "gl.stereomatrix") editorStereoMatrixB21(a, t, width);
  else return false;
  return true;
}

}  // namespace gl::packs::utility
