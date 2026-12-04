// Gridline — "models" pack, group "drums": the editors' dispatcher. Each editor has its own file:
//   Membrane Pad  — membranepad_ui.cpp (the drum model's cards in membrane_ui.cpp);
//   Membrane Kit  — membranekit_ui.cpp (the same model cards for the selected channel);
//   Kick Sculptor — kicksculpt_ui.cpp;
//   Sweep Kick    — sweepkick_ui.cpp.
#include "b21_ui.h"
#include "drums.h"

namespace gl::packs::models {

void drawKickSculptB21(App& a, const PluginTarget& t, float width);   // kicksculpt_ui.cpp
void drawSweepKickB21(App& a, const PluginTarget& t, float width);    // sweepkick_ui.cpp
void drawMembranePadB21(App& a, const PluginTarget& t, float width);  // membranepad_ui.cpp
void drawMembraneKitB21(App& a, const PluginTarget& t, float width);  // membranekit_ui.cpp

bool drawDrumsEditors(App& a, const PluginTarget& t, float width) {
  const PluginState* st = t.state(a.doc.song());
  if (!st) return false;
  if (st->type == "gl.membranepad") drawMembranePadB21(a, t, width);
  else if (st->type == "gl.membranekit") drawMembraneKitB21(a, t, width);
  else if (st->type == "gl.kicksculpt") drawKickSculptB21(a, t, width);
  else if (st->type == "gl.sweepkick") drawSweepKickB21(a, t, width);
  else return false;
  return true;
}

}  // namespace gl::packs::models
