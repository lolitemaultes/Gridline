// Gridline — plugin editor dispatch. The built-in editors live in
// PluginEditors{Instr*,Fl,FlSynth*,K3*}.cpp, with the remaining pre-J-19 ones
// reached via PluginEditorsEq.cpp; the registry (packs::drawPluginEditor,
// src/packs/RegistryUi.cpp) asks them and then the packs; anything else gets a
// generic grouped knob grid.
#include "../packs/PacksUi.h"
#include <cctype>
#include "PluginEditorsCommon.h"
#include "PluginEditorsK3.h"
#include "NoteRefs.h"

namespace gl {

namespace {

void editorKnobRow(App& a, const PluginTarget& t, float width, const char* title) {
  const PluginState st = *t.state(a.doc);
  const PluginInfo* info = findPlugin(st.type);
  pui::beginPanel(title, width);
  int perRow = std::max(1, static_cast<int>((width - 24) / 76));
  int col = 0;
  for (size_t k = 0; k < info->params.size(); ++k) {
    const ParamDesc& d = info->params[k];
    if (!d.listed()) continue;  // K-535: no control (A10: nor the editor's own view)
    if (col) ImGui::SameLine(0, 0);
    if (d.kind == ParamKind::Toggle) {
      ImGui::BeginGroup();
      ImGui::Dummy(ImVec2(0, 10));
      pui::led(a, t, static_cast<int>(k));
      ImGui::EndGroup();
    } else if (d.kind == ParamKind::Choice) {
      ImGui::BeginGroup();
      ImGui::TextDisabled("%s", d.name.c_str());
      pui::choiceButtons(a, t, static_cast<int>(k));
      ImGui::EndGroup();
      col = perRow - 1;
    } else {
      pui::knob(a, t, static_cast<int>(k), nullptr, pui::KnobMedium, 76);
    }
    col = (col + 1) % perRow;
  }
  pui::endPanel();
}

}  // namespace

bool drawCustomEditorImpl(App& a, const PluginTarget& t, float width);

bool drawCustomEditor(App& a, const PluginTarget& t, float width) {
  const bool drawn = drawCustomEditorImpl(a, t, width);
  noteref::editorDrawn(t);  // c080: drags out of this editor can become note references
  return drawn;
}

bool drawCustomEditorImpl(App& a, const PluginTarget& t, float width) {
  const PluginState* st = t.state(a.doc);
  if (!st) return false;
  drawStandInNote(a, t, width);  // a missing Serum / Kickstart played by a built-in (PluginStandIn.h)
  if (packs::drawPluginEditor(a, t, width)) return true;  // K-484: built-in editors, then the packs' (RegistryUi.cpp)
  if (findPlugin(st->type)) {  // J-136: the header above shows the wordmark; no second name as text
    editorKnobRow(a, t, width, "PARAMETERS");
    return true;
  }
  return false;
}

}  // namespace gl
