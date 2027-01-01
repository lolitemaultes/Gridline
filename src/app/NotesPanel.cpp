// Gridline - the Notes panel. See NotesPanel.h (K-534: moved out of SmoothPanels.cpp unchanged).
#include "NotesPanel.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/I18n.h"
#include "../core/MenuOpsExtra.h"
#include "../core/Meter.h"
#include "../core/Params.h"
#include "../core/Project.h"
#include "../core/SongTools.h"
#include "App.h"
#include "LayoutParts.h"
#include "../core/Harmony.h"
#include "Theme.h"
#include "Widgets.h"
#include "NoteEdit.h"
#include "NoteRefs.h"
#include "CollabUi.h"
#include "UndoUi.h"
#include "../packs/utility/utility_widgets.h"

namespace gl::notespanel {

using theme::pal;

namespace {

struct ActiveTarget {
  const Pattern* pat = nullptr;
  const Channel* ch = nullptr;
  ObjectId patId = kNoId;
  ObjectId chId = kNoId;
};

ActiveTarget resolveTarget(App& a) {
  ActiveTarget t;
  const Song& s = a.doc.song();
  t.pat = s.pattern(a.curPattern);
  if (!t.pat && !s.patterns.empty()) t.pat = &s.patterns[0];
  t.ch = s.channel(a.selChannel);
  if (!t.ch && !s.channels.empty()) t.ch = &s.channels[0];
  if (t.pat) t.patId = t.pat->id;
  if (t.ch) t.chId = t.ch->id;
  return t;
}

struct NotesState {
  int tab = 0;  // 0 Project, 1 Track
  std::string projBuf;
  std::string trackBuf;
  ObjectId trackBufCh = kNoId;
  bool editing = false;
  bool focus = false;
  bool blur = false;
  // c080: the rich page editor per tab (0 project, 1 track), what it last saw and an edit not written yet
  noteedit::State ed[2];
  std::string seen[2];
  ObjectId seenCh = kNoId;
  bool dirty[2] = {false, false};
  double dirtyT[2] = {0, 0};
  // collab merge (as the Notes pages): the text before this panel's current burst, its last write,
  // and the undo position seen (an undo / redo is taken as it is, never merged)
  std::string base[2];
  double lastWrite[2] = {-100.0, -100.0};
  uint64_t moveSerial = 0;
};

NotesState gNotes;

void drawNotesImpl(App& a) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  const Channel* ch = s.channel(a.selChannel);
  if (!ch && !s.channels.empty()) ch = &s.channels[0];

  // Top segmented tabs: Project | Track.
  {
    const float W = ImGui::GetContentRegionAvail().x;
    const char* tabs[] = {i18n::tr("Project"), i18n::tr("Track")};
    const char* hints[] = {i18n::tr("Song-level project notes"), i18n::tr("Notes for the selected track")};
    const float segW = std::min(110.0f, std::floor((W - 8.0f) * 0.5f));
    const float x0 = ImGui::GetCursorPosX();
    ImGui::SetCursorPosX(x0 + std::max(0.0f, std::floor((W - segW * 2.0f - 4.0f) * 0.5f)));
    int nextTab = gNotes.tab;
    if (ui::Segmented("##lgnotestabs", tabs, 2, &nextTab, segW, 0, hints)) {
      if (gNotes.editing) ImGui::ClearActiveID();
      gNotes.tab = nextTab;
    }
  }

  ImGui::Dummy(ImVec2(0, 3));

  // Subtle header strip showing context (Project title or Track colour + name) and character count.
  const bool isTrack = gNotes.tab == 1;
  const std::string& activeSource = isTrack ? (ch ? ch->notes : std::string{})
                                            : s.info.comments;
  {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 h0 = ImGui::GetCursorScreenPos();
    const float hw = ImGui::GetContentRegionAvail().x;
    const float hh = 24.0f;
    dl->AddRectFilled(h0, ImVec2(h0.x + hw, h0.y + hh), P.surface900, 4.0f);
    dl->AddRect(h0, ImVec2(h0.x + hw, h0.y + hh), P.line, 4.0f, 0, 1.0f);
    float tx = h0.x + 8.0f;
    const float fs = theme::kFontCaption;
    const float ty = theme::textTop(a.fontRegular, fs, h0.y, hh);
    if (isTrack && ch) {
      dl->AddCircleFilled(ImVec2(tx + 4.0f, h0.y + hh * 0.5f), 4.0f, theme::content(ch->color));
      tx += 14.0f;
    }
    const std::string title = isTrack ? (ch ? ch->name : std::string(i18n::tr("No track selected")))
                                      : (s.info.title.empty() ? std::string(i18n::tr("Project notes")) : s.info.title);
    const size_t chars = (gNotes.editing ? (isTrack ? gNotes.trackBuf.size() : gNotes.projBuf.size()) : activeSource.size());
    char countBuf[48];
    std::snprintf(countBuf, sizeof countBuf, "%s", i18n::plural(static_cast<long>(chars), "%d char", "%d chars").c_str());
    const float cw = a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, countBuf).x;
    theme::textEllipsis(dl, a.fontBold, fs, ImVec2(tx, ty), std::max(20.0f, hw - (tx - h0.x) - cw - 14.0f), P.text, title.c_str());
    dl->AddText(a.fontRegular, fs, ImVec2(std::round(h0.x + hw - 8.0f - cw), ty), P.textDim, countBuf);
    ImGui::Dummy(ImVec2(hw, hh));
  }

  ImGui::Dummy(ImVec2(0, 3));

  if (isTrack && !ch) {
    const ImVec2 p0 = ImGui::GetCursorScreenPos(), av = ImGui::GetContentRegionAvail();
    ui::EmptyState(ImGui::GetWindowDrawList(), p0, ImVec2(p0.x + av.x, p0.y + std::max(av.y, 90.0f)), "No track selected",
                   "Select a track to write notes for it");
    ImGui::Dummy(ImVec2(av.x, std::max(av.y, 90.0f)));
    return;
  }

  // c080: the same rich page editor as the Notes plugin (formatting, checklists, links, references).
  const int ti = isTrack ? 1 : 0;
  noteedit::State& ed = gNotes.ed[ti];
  const ObjectId chId = ch ? ch->id : kNoId;
  std::string& buf = isTrack ? gNotes.trackBuf : gNotes.projBuf;
  auto commit = [&]() {
    if (!gNotes.dirty[ti]) return;
    gNotes.dirty[ti] = false;
    if (isTrack && ch) {
      if (ch->notes != ed.src) {
        const std::string next = ed.src;
        a.doc.editChannel(ch->id, "edit track notes", [&next](Channel& c) { c.notes = next; }, ed.burst);
      }
    } else if (!isTrack && s.info.comments != ed.src) {  // the project's comments (Project info shows the same text)
      SongInfo info = s.info;
      info.comments = ed.src;
      a.doc.setInfo(info);
    }
    gNotes.seen[ti] = ed.src;
  };
  if (isTrack && gNotes.seenCh != chId) {  // another track: write the last one's edit first
    gNotes.dirty[1] = false;
    gNotes.seenCh = chId;
    gNotes.seen[1] = activeSource;
    gNotes.base[1] = activeSource;
    noteedit::setSource(ed, activeSource);
    ed.caret = ed.anchor = {};
    ed.scroll = 0;
  } else if (gNotes.seen[ti] != activeSource) {  // undo, a collaborator, Project info
    const bool undoMove = a.doc.moveSerial() != gNotes.moveSerial;
    if (!undoMove && collabui::active(a) && ed.src != gNotes.base[ti] && ImGui::GetTime() - gNotes.lastWrite[ti] < 15.0) {
      // a collaborator's edit replaced (or crossed) ours made since `base`: both kept, line by line
      const std::string merged = notetext::merge3(gNotes.base[ti], ed.src, activeSource);
      gNotes.base[ti] = activeSource;
      gNotes.seen[ti] = activeSource;
      if (merged != ed.src) {
        const notetext::Pos keep = ed.caret;
        noteedit::setSource(ed, merged);
        ed.caret = ed.anchor = notetext::clampPos(ed.doc, keep);
      }
      if (merged != activeSource) gNotes.dirty[ti] = true, gNotes.dirtyT[ti] = 0;  // written below
    } else {
      gNotes.dirty[ti] = false;
      gNotes.seen[ti] = activeSource;
      gNotes.base[ti] = activeSource;
      noteedit::setSource(ed, activeSource);
    }
  }
  gNotes.moveSerial = a.doc.moveSerial();
  if (gNotes.focus) {
    noteedit::focus(ed);
    gNotes.focus = false;
  }
  if (gNotes.blur) {
    ed.focused = false;
    gNotes.blur = false;
  }
  noteedit::Style sty;
  sty.k = 1.0f;
  sty.regular = a.fontRegular;
  sty.bold = a.fontBold;
  sty.mono = a.fontMono;
  sty.italic = a.fontItalic;
  sty.body = 13.0f;
  sty.padX = 10.0f;
  sty.padY = 8.0f;
  sty.placeholder = isTrack ? i18n::tr("Notes for this track. # heading, - list, [ ] task") : i18n::tr("Project notes. # heading, - list, [ ] task");
  noteedit::Host host;
  noteref::hook(a, host);
  host.hint = [&a](const std::string& h) { a.setHint(h); };
  host.undo = [&a](bool redo) { redo ? undoui::redo(a) : undoui::undo(a); };
  host.timeNow = [&a]() { return packs::utility::timeRef(a, static_cast<Tick>(std::max(0.0, a.engine.position()))); };
  ed.keepFocus = false;
  const float W = ImGui::GetContentRegionAvail().x;
  if (W >= 470.0f) {  // the toolbar when the panel is wide enough; narrower: "/", the selection bar and the right-click menu
    const ImVec2 t0 = ImGui::GetCursorScreenPos();
    noteedit::toolbar(ed, t0, ImVec2(t0.x + W, t0.y + 26.0f), sty, host);
    ImGui::SetCursorScreenPos(ImVec2(t0.x, t0.y + 26.0f + 6.0f));
  }
  {
    const ImVec2 q0 = ImGui::GetCursorScreenPos();
    const ImVec2 av = ImGui::GetContentRegionAvail();
    const ImVec2 sz(av.x, std::max(80.0f, av.y - ImGui::GetTextLineHeightWithSpacing() - 4.0f));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(q0, ImVec2(q0.x + sz.x, q0.y + sz.y), P.field, 4.0f);
    dl->AddRect(q0, ImVec2(q0.x + sz.x, q0.y + sz.y), ed.focused ? theme::withAlpha(P.hot, 0.55f) : P.line, 4.0f, 0, 1.0f);
    if (noteedit::page(isTrack ? "##track_notes" : "##notes", ed, ImVec2(q0.x + 1, q0.y + 1), ImVec2(sz.x - 2, sz.y - 2), sty, host)) {
      if (ImGui::GetTime() - gNotes.lastWrite[ti] > 2.0) gNotes.base[ti] = gNotes.seen[ti];  // a new burst
      gNotes.lastWrite[ti] = ImGui::GetTime();
      gNotes.dirty[ti] = true;
      gNotes.dirtyT[ti] = ImGui::GetTime();
    }
    noteedit::overlays(ed, sty, host);
    if (ed.changed) {
      if (ImGui::GetTime() - gNotes.lastWrite[ti] > 2.0) gNotes.base[ti] = gNotes.seen[ti];  // a new burst
      gNotes.lastWrite[ti] = ImGui::GetTime();
      gNotes.dirty[ti] = true;
      gNotes.dirtyT[ti] = ImGui::GetTime();
      ed.changed = false;
    }
    ImGui::SetCursorScreenPos(ImVec2(q0.x, q0.y + sz.y + 2.0f));
    ImGui::Dummy(ImVec2(0, 0));  // (claims the page's space in the panel)
  }
  buf = ed.src;
  gNotes.editing = ed.focused;
  // Track notes merge per typing burst; project notes are written when a burst ends (a pause, or the page loses the keyboard).
  if (gNotes.dirty[ti] && (isTrack || !ed.focused || ImGui::GetTime() - gNotes.dirtyT[ti] > 1.2)) commit();
  ui::Hint(isTrack ? "Notes for this track (saved with the project, shared with collaborators)"
                   : "Project notes (saved with the project, shared with collaborators)");
}


}  // namespace

void drawNotes(App& a) { drawNotesImpl(a); }

bool devCommand(App& a, const std::vector<std::string>& args) {
  if (args.size() < 2) return false;
  if (args[0] == "notes") {
    std::string rest;
    for (size_t i = 2; i < args.size(); ++i) rest += (i > 2 ? " " : "") + args[i];
    if (args[1] == "focus") {
      gNotes.focus = true;
    } else if (args[1] == "blur") {
      gNotes.blur = true;
    } else if (args[1] == "tab") {
      gNotes.tab = (rest == "track" || rest == "1") ? 1 : 0;
    } else if (args[1] == "set" && !rest.empty()) {
      std::ifstream f(rest, std::ios::binary);
      std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
      SongInfo info = a.doc.song().info;
      info.comments = text;
      a.doc.setInfo(info);
    } else if (args[1] == "projtext") {
      SongInfo info = a.doc.song().info;
      info.comments = rest;
      a.doc.setInfo(info);
    } else if (args[1] == "dump" && !rest.empty()) {
      const Song& s = a.doc.song();
      writeFileAtomic(rest, s.info.comments);
    } else if (args[1] == "trackset" && !rest.empty()) {
      const ActiveTarget tgt = resolveTarget(a);
      if (tgt.chId != kNoId) {
        std::ifstream f(rest, std::ios::binary);
        std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        a.doc.editChannel(tgt.chId, "edit track notes", [&text](Channel& c) { c.notes = text; });
      }
    } else if (args[1] == "tracktext") {
      const ActiveTarget tgt = resolveTarget(a);
      if (tgt.chId != kNoId) {
        a.doc.editChannel(tgt.chId, "edit track notes", [&rest](Channel& c) { c.notes = rest; });
      }
    } else if (args[1] == "trackdump" && !rest.empty()) {
      const ActiveTarget tgt = resolveTarget(a);
      writeFileAtomic(rest, tgt.ch ? tgt.ch->notes : std::string{});
    } else if (args[1] == "state") {
      const Song& s = a.doc.song();
      const ActiveTarget tgt = resolveTarget(a);
      std::printf("notes tab %d projLen %zu trackLen %zu\n", gNotes.tab, s.info.comments.size(), tgt.ch ? tgt.ch->notes.size() : 0u);
    }
    return true;
  }
  return false;
}

}  // namespace gl::notespanel
