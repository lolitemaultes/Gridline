// Gridline — "modulation" pack: note processor chain panel and editors. The
// editors follow the reference note-processor family: slate panel, sober
// panels, tab selectors and drop-downs, a dark title strip along the bottom,
// one value colour per processor (layout per reference form where one exists:
// sequencer, key mapper, keyboard splitter, level scaler, colour mapper, script).
#include "../../app/PluginSkin.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include "../../core/I18n.h"
#include "../../core/PluginBrand.h"
#include "../../engine/NoteFx.h"
#include "modulation.h"
#include "modulation_dsp.h"
#include "modulation_skin.h"
#include "modulation_ui.h"
#include "modulation_widgets.h"
#include "notefx_ui.h"

namespace gl::packs::modulation {

using theme::pal;

namespace {

std::map<ObjectId, int>& selected() {
  static std::map<ObjectId, int> m;
  return m;
}

}  // namespace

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

namespace {
// K-223: the note processor panel of a channel without any: one slim row (the panel's title, the
// add list and a hint, as far as it fits) in the panel's colours, so a tall editor above it keeps
// its room in the window.
void drawEmptyNoteFxRow(App& a, ObjectId channel, float width) {
  const auto& P = pal();
  const float fh = ImGui::GetFrameHeight(), padY = 4.0f;
  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::vec(P.surface800));
  ImGui::PushStyleColor(ImGuiCol_Border, theme::vec(theme::mix(P.surface800, P.text, 0.07f)));
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 7);
  ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, padY));
  ImGui::BeginChild("##notefxrow", ImVec2(width, fh + 2 * padY), ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_Borders,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  constexpr float kSmall = 10.5f;
  const auto small = [&](const char* text, float maxW) {  // faint mono text, centred on the row
    ImGui::PushFont(a.fontMono, kSmall);
    const float w = std::min(maxW, ImGui::CalcTextSize(text).x);
    ImGui::PopFont();
    const ImVec2 c = ImGui::GetCursorScreenPos();
    theme::textEllipsis(dl, a.fontMono, kSmall, ImVec2(c.x, std::round(c.y + (fh - kSmall) * 0.5f)), w + 1, P.textFaint, text);
    ImGui::Dummy(ImVec2(std::max(1.0f, w), fh));
  };
  small("NOTE FX", 200);
  ImGui::SameLine(0, theme::kS3);
  ImGui::SetNextItemWidth(220);
  if (ImGui::BeginCombo("##add", i18n::tr("Add note processor..."))) {
    for (const auto& p : pluginCatalog())
      if (p.kind == PluginKind::NoteFx && ImGui::Selectable(p.name.c_str())) a.doc.addNoteFx(channel, p.type);
    ImGui::EndCombo();
  }
  ImGui::SameLine(0, theme::kS3);
  // The kinds there are, as many as fit (a shorter list where the row is narrow, the full one in its tooltip).
  const float room = ImGui::GetContentRegionAvail().x;
  const char* const kinds[] = {i18n::N_("Arpeggiator, chords, step sequencer, key mapping..."), i18n::N_("Arpeggiator, chords, step sequencer..."),
                               i18n::N_("Arpeggiator, chords..."), i18n::N_("Arpeggiator...")};
  ImGui::PushFont(a.fontMono, kSmall);
  int fits = -1;
  for (int k = 0; k < 4 && fits < 0; ++k)
    if (ImGui::CalcTextSize(i18n::tr(kinds[k])).x <= room) fits = k;
  ImGui::PopFont();
  if (fits >= 0) {
    small(i18n::tr(kinds[fits]), room);
    if (fits > 0) ui::Tooltip(kinds[0]);
  }
  ImGui::EndChild();
  ImGui::PopStyleVar(3);
  ImGui::PopStyleColor(2);
}
}  // namespace

static void drawChannelNoteFxIn(App& a, ObjectId channel, float width);

// K-457: the note processors' editors take the Light text pass like every other editor.
void drawChannelNoteFx(App& a, ObjectId channel, float width) {
  const int inkFrom = skin::light::inkPassBegin();
  drawChannelNoteFxIn(a, channel, width);
  skin::light::inkPassEnd(inkFrom);
}

static void drawChannelNoteFxIn(App& a, ObjectId channel, float width) {
  const auto& P = pal();
  const Channel* c = a.doc.song().channel(channel);
  if (!c) return;
  int& sel = selected()[channel];
  int n = static_cast<int>(c->noteFx.size());
  sel = n ? std::clamp(sel, 0, n - 1) : 0;
  ImGui::PushID("notefx");
  if (n == 0) {  // K-223: none yet: one slim row with the add button inline (the full box once one is added)
    drawEmptyNoteFxRow(a, channel, width);
    ImGui::PopID();
    return;
  }
  pui::beginSection("NOTE FX", width);
  ImGui::PushFont(a.fontMono, 10.5f);
  ImGui::TextColored(theme::vec(P.textFaint), n ? "Notes pass through these processors, top to bottom, before the instrument."
                                                  : "No note processors. Add an arpeggiator, chords, a step sequencer, key mapping...");
  ImGui::PopFont();
  int removeAt = -1;
  for (int i = 0; i < n; ++i) {
    ImGui::PushID(i);
    const PluginInfo* info = findPlugin(c->noteFx[static_cast<size_t>(i)].type);
    std::string label = std::to_string(i + 1) + "  " + (info ? info->name : c->noteFx[static_cast<size_t>(i)].type);
    if (ui::TextButton(label.c_str(), i == sel, width - 146)) sel = i;
    ImGui::SameLine(0, 4);
    // round 22: the processors that also open in their own window
    if (noteFxPopsOut(c->noteFx[static_cast<size_t>(i)].type)) {
      const bool open = noteFxWindowOpen(channel, i);
      if (ui::IconButton("pop", ui::Icon::WindowPopout, open, 24, open ? "Close its window" : "Open in its own window")) toggleNoteFxWindow(a, channel, i);
    } else {
      ImGui::Dummy(ImVec2(24, 24));
    }
    ImGui::SameLine(0, 2);
    if (ui::IconButton("up", ui::Icon::Up, false, 24, "Move up") && i > 0) {
      a.doc.moveNoteFx(channel, i, i - 1);
      noteFxMoved(channel, i, i - 1);
      sel = i - 1;
    }
    ImGui::SameLine(0, 2);
    if (ui::IconButton("dn", ui::Icon::Down, false, 24, "Move down") && i + 1 < n) {
      a.doc.moveNoteFx(channel, i, i + 1);
      noteFxMoved(channel, i, i + 1);
      sel = i + 1;
    }
    ImGui::SameLine(0, 2);
    if (ui::IconButton("rm", ui::Icon::Trash, false, 24, "Remove")) removeAt = i;
    ImGui::PopID();
  }
  if (removeAt >= 0) a.doc.removeNoteFx(channel, removeAt);
  ImGui::SetNextItemWidth(220);
  if (n < kMaxNoteFx && ImGui::BeginCombo("##add", "Add note processor...")) {
    for (const auto& p : pluginCatalog())
      if (p.kind == PluginKind::NoteFx && ImGui::Selectable(p.name.c_str()))
        if (a.doc.addNoteFx(channel, p.type)) sel = static_cast<int>(a.doc.song().channel(channel)->noteFx.size()) - 1;
    ImGui::EndCombo();
  }
  pui::endSection();
  c = a.doc.song().channel(channel);
  if (c && sel >= 0 && sel < static_cast<int>(c->noteFx.size())) drawNoteFxEditor(a, channel, sel, width);
  ImGui::PopID();
}

}  // namespace gl::packs::modulation
