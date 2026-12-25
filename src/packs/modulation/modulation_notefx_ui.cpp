// Gridline — "modulation" pack: note processor chain panel and editors. The
// editors follow the reference note-processor family: slate panel, sober
// panels, tab selectors and drop-downs, a dark title strip along the bottom,
// one value colour per processor (layout per reference form where one exists:
// sequencer, key mapper, keyboard splitter, level scaler, colour mapper, script).
#include "../../app/A11yTree.h"
#include "../../app/PluginSkin.h"
#include "../../app/Widgets.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "../../core/I18n.h"
#include "../../core/PluginBrand.h"
#include "../../engine/NoteFx.h"
#include "modulation.h"
#include "modulation_dsp.h"
#include "modulation_skin.h"
#include "modulation_ui.h"
#include "modulation_widgets.h"
#include "notefx_ui.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::modulation {

using theme::pal;

void drawNoteFxEditor(App& a, ObjectId channel, int index, float width) {
  EditTarget e = noteFxTarget(a, channel, index, width);
  if (!e.st) return;
  const std::string& ty = e.st->type;
  ImGui::PushID(static_cast<int>(e.key));
  if (ty == "gl.arp") arpEditorB(e);
  else if (ty == "gl.chord") chordEditorB(e);
  else if (ty == "gl.notesq") seqEditorB(e);
  else if (ty == "gl.keymap") keymapEditorB(e);
  else if (ty == "gl.split") splitEditorB(e);
  else if (ty == "gl.velscale") velEditorB(e);
  else if (ty == "gl.colormap") colourEditorB(e);
  else if (ty == "gl.notescript") scriptEditorB(e, noteFxDrawingPopout());
  ImGui::PopID();
}

// K-630: the panel is one card (notefx_chain_ui.cpp), as wide as its place.
void drawChannelNoteFx(App& a, ObjectId channel, float width, bool framed) { drawNoteFxCard(a, channel, width, framed); }

}  // namespace gl::packs::modulation
