// Gridline — "utility" pack: the Notes editor (c080). A notebook of up to 100 pages that lives in
// the project. Each page is note text (core/NoteText.h), edited in place by the rich page editor
// (app/NoteEdit.h): headings, lists, checkboxes, highlights, links and references.
#include "app/GsfLive.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>

#include "../../app/A11yTree.h"  // K-475 A8g
#include "../../app/NoteEdit.h"
#include "../../app/NoteRefs.h"
#include "../../core/TrackModes.h"
#include "../../app/UndoUi.h"
#include "../../app/CollabUi.h"
#include "../../core/Automation.h"
#include "../../core/Harmony.h"
#include "../../core/I18n.h"
#include "utility.h"
#include "utility_widgets.h"
#include "../dynamics/hb2_parts.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::utility {

namespace nt = gl::notetext;

namespace {

struct NotesUi {
  noteedit::State ed;
  int page = -1;          // the page the editor shows
  std::string data;       // the plugin data the editor last saw / wrote
  bool todos = false;     // the To-dos view (every task of every page) instead of the page
  bool showDone = false;  // the To-dos view lists ticked tasks too
  float todoScroll = 0;
  int jumpLine = -1;      // after a jump from the To-dos view: the caret goes to this line of the page
  // collab page merge: the data before this editor's current burst of writes, when it last wrote,
  // and the undo position it saw (an undo / redo is taken as it is, never merged)
  std::string base;
  double lastWrite = -100.0;
  uint64_t moveSerial = 0;
};

// Two people edited the notebook at the same time and the other edit replaced this one (the
// project keeps the last write of the whole notebook): each page is merged line by line from the
// version both started from (core/NoteText.h merge3), so neither edit is lost.
std::string mergeNotebooks(const std::string& base, const std::string& mine, const std::string& theirs) {
  const std::vector<std::string> b = decodeNotes(base), m = decodeNotes(mine), t = decodeNotes(theirs);
  std::vector<std::string> out = t;
  for (size_t i = 0; i < out.size() && i < b.size() && i < m.size(); ++i)
    if (m[i] != b[i] && m[i] != t[i]) out[i] = nt::merge3(b[i], m[i], t[i]);
  return encodeNotes(out);
}
std::map<uint64_t, NotesUi> notesUis;
PluginTarget gLastNotes;  // the last Notes editor drawn (dev commands)

// ---- editor grid (logical px; the form scales it to the window) ----
constexpr float kW = 580, kPad = 12;
constexpr float kToolY = 10, kToolH = 26;
constexpr float kPageY = kToolY + kToolH + 8, kPageH = 430;
constexpr float kBarY = kPageY + kPageH + 10, kBarH = 26;
constexpr float kH = kBarY + kBarH + kPad;

// A flat button on the editor grid (theme roles).
bool barButton(const char* id, ImVec2 p0, ImVec2 p1, const char* label, bool on, ImFont* font, float size, const char* spoken = nullptr) {
  const auto& P = theme::pal();
  ImGui::SetCursorScreenPos(p0);
  const bool click = ImGui::InvisibleButton(id, ImVec2(p1.x - p0.x, p1.y - p0.y));
  a11ytree::node(a11y::Role::Button, spoken ? spoken : label);  // `spoken`: what an arrow does
  a11ytree::states(on ? a11y::state::Pressed : 0);
  const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ui::IconFace(dl, p0, p1, hov, held, on);
  const ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, 0, label);
  dl->AddText(font, size, ImVec2(std::round((p0.x + p1.x - ts.x) * 0.5f), std::round((p0.y + p1.y - ts.y) * 0.5f)), on ? P.hot : P.text, label);
  return click;
}

// "2:48.0" (minutes, seconds, tenths) of a song tick.
std::string timeLabel(const Song& s, Tick t) {
  TempoMap tm;
  tm.build(s);
  const double sec = tm.secondsAt(static_cast<double>(t));
  const int tenths = static_cast<int>(std::floor(sec * 10.0 + 1e-6));
  char b[32];
  std::snprintf(b, sizeof b, "%d:%02d.%d", tenths / 600, (tenths / 10) % 60, tenths % 10);
  return b;
}

// One task of the To-dos view.
struct TodoRow {
  int page = 0, line = 0;
  bool checked = false;
  int indent = 0;
  std::string text;
};

std::vector<TodoRow> collectTodos(const std::vector<std::string>& pages) {
  std::vector<TodoRow> out;
  for (size_t pg = 0; pg < pages.size(); ++pg) {
    if (pages[pg].find('[') == std::string::npos) continue;
    const nt::Doc d = nt::parse(pages[pg]);
    for (size_t li = 0; li < d.lines.size(); ++li)
      if (d.lines[li].kind == nt::Kind::Task)
        out.push_back(TodoRow{static_cast<int>(pg), static_cast<int>(li), d.lines[li].checked, d.lines[li].indent, nt::plainLine(d, static_cast<int>(li))});
  }
  return out;
}

// The To-dos view in the page's place: every task of every page, grouped by page (its title), open
// ones first unless "Show done". A tick toggles the task in its page (one undo step); a click on the
// text opens the page with the caret on that line. Returns the page to jump to (-1: none).
int drawTodos(App& a, NotesUi& ui, std::vector<std::string>& pages, const std::vector<TodoRow>& rows, ImVec2 p0, ImVec2 p1, float k, bool* toggled) {
  const auto& P = theme::pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImFont* fb = a.fontBold;
  ImFont* fr = a.fontRegular;
  const float rowH = 26.0f * k, headH = 30.0f * k, padX = 16.0f * k, padY = 10.0f * k, fs = 13.0f * k, hs = 11.0f * k;
  int jump = -1;
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##todos", ImVec2(p1.x - p0.x, p1.y - p0.y));
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("To-dos"), i18n::plural(static_cast<int>(rows.size()), "%d task", "%d tasks"));
  const bool hovered = ImGui::IsItemHovered();
  if (hovered) ui.todoScroll -= ImGui::GetIO().MouseWheel * rowH * 3.0f;
  // content height
  float total = padY * 2;
  int lastPage = -1, shown = 0;
  for (const TodoRow& r : rows) {
    if (r.checked && !ui.showDone) continue;
    if (r.page != lastPage) total += headH, lastPage = r.page;
    total += rowH;
    ++shown;
  }
  ui.todoScroll = gl::clampSafe(ui.todoScroll, 0.0f, std::max(0.0f, total - (p1.y - p0.y)));
  dl->PushClipRect(p0, p1, true);
  if (shown == 0) {
    const char* msg = rows.empty() ? i18n::tr("No tasks yet. Start a line with [ ] on any page.") : i18n::tr("Every task is done.");
    const ImVec2 ts = fr->CalcTextSizeA(fs, FLT_MAX, 0, msg);
    dl->AddText(fr, fs, ImVec2(std::round((p0.x + p1.x - ts.x) * 0.5f), std::round((p0.y + p1.y - ts.y) * 0.5f)), P.textFaint, msg);
  }
  const ImVec2 m = ImGui::GetIO().MousePos;
  float y = p0.y + padY - ui.todoScroll;
  lastPage = -1;
  for (const TodoRow& r : rows) {
    if (r.checked && !ui.showDone) continue;
    if (r.page != lastPage) {
      lastPage = r.page;
      std::string title = nt::pageTitle(pages[static_cast<size_t>(r.page)]);
      char head[200];
      std::snprintf(head, sizeof head, "%s %d%s%s", i18n::tr("Page"), r.page + 1, title.empty() ? "" : "  \xC2\xB7  ", title.substr(0, 80).c_str());
      dl->AddText(fb, hs, ImVec2(p0.x + padX, std::round(y + headH - hs - 7.0f * k)), P.textDim, head);
      dl->AddLine(ImVec2(p0.x + padX, std::round(y + headH - 2.0f * k) + 0.5f), ImVec2(p1.x - padX, std::round(y + headH - 2.0f * k) + 0.5f), P.line, std::max(1.0f, k));
      y += headH;
    }
    const float x = p0.x + padX + r.indent * 22.0f * k, cy = y + rowH * 0.5f;
    const ImVec2 b0(std::round(x + 1.0f * k), std::round(cy - 7.0f * k));
    const bool inRow = hovered && m.y >= y && m.y < y + rowH;
    const bool onBox = inRow && m.x >= b0.x - 4.0f * k && m.x < b0.x + 18.0f * k;
    noteedit::drawCheckbox(dl, b0, k, r.checked, onBox);
    const float tx = x + 22.0f * k;
    const ImVec2 ts = fr->CalcTextSizeA(fs, FLT_MAX, 0, r.text.c_str());
    const bool onText = inRow && !onBox && m.x >= tx && m.x < tx + ts.x;
    const ImU32 col = r.checked ? P.textFaint : onText ? P.hot : P.text;
    dl->AddText(fr, fs, ImVec2(tx, std::round(cy - fs * 0.6f)), col, r.text.c_str());
    if (r.checked) dl->AddLine(ImVec2(tx, std::round(cy) + 0.5f), ImVec2(tx + ts.x, std::round(cy) + 0.5f), P.textFaint, std::max(1.0f, k));
    if (onBox || onText) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (onBox) a.setHint(r.checked ? i18n::tr("Untick this task") : i18n::tr("Tick this task"));
    else if (onText) a.setHint(i18n::tr("Open this task's page"));
    if (ImGui::IsItemClicked()) {
      if (onBox) {
        pages[static_cast<size_t>(r.page)] = nt::toggleTask(pages[static_cast<size_t>(r.page)], r.line);
        *toggled = true;
      } else if (onText) {
        jump = r.page;
        ui.jumpLine = r.line;
      }
    }
    y += rowH;
  }
  dl->PopClipRect();
  return jump;
}

}  // namespace

nt::Ref timeRef(App& a, Tick t) {
  return nt::Ref{"gl:t/" + std::to_string(t), timeLabel(a.doc.song(), t), nt::RefKind::Time, true};
}

// A click on a link, chip or time stamp (app/NoteRefs.h: every layout).
void openRef(App& a, const nt::Ref& r, int clicks) { noteref::open(a, r, clicks); }

void editorNotes(App& a, const PluginTarget& t, float width) {
  const PluginState* cur = t.state(a.doc.song());
  if (!cur) return;
  const PluginState st = *cur;
  gLastNotes = t;
  const auto& P = theme::pal();
  skin::Form F = skin::Form::fit(width, kW);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(F.p(0, 0), F.p(kW, kH), P.surface800, F.u(4));
  NotesUi& ui = notesUis[t.key()];
  std::vector<std::string> pages = decodeNotes(st.data);
  const int page = std::clamp(static_cast<int>(val(st, NtPage, 1) + 0.5f), 1, kNotePages) - 1;
  auto setPage = [&](int pg) { a.doc.setParam(t.pid(NtPage), std::clamp(pg, 0, kNotePages - 1) + 1, false); };
  if (ui.page == page && ui.data != st.data && !ui.data.empty() && ui.base != ui.data && a.doc.moveSerial() == ui.moveSerial &&
      collabui::active(a) && ImGui::GetTime() - ui.lastWrite < 15.0) {
    // a collaborator's edit replaced ours made since `base`: merge both and write the result
    const std::string merged = mergeNotebooks(ui.base, ui.data, st.data);
    ui.base = st.data;
    if (merged != st.data) {
      PluginState ns = st;
      ns.data = merged;
      ui.data = merged;
      setPluginState(a, t, ns, "Merge notes");
      noteedit::setSource(ui.ed, decodeNotes(merged)[static_cast<size_t>(page)]);
      ui.page = page;
    }
  }
  ui.moveSerial = a.doc.moveSerial();
  if (ui.page != page || ui.data != st.data) {  // a page switch, an undo, a collaborator's edit
    ui.base = st.data;
    if (ui.page != page) {
      ui.ed.caret = ui.ed.anchor = {};
      ui.ed.scroll = 0;
    }
    noteedit::setSource(ui.ed, pages[static_cast<size_t>(page)]);
    ui.page = page;
    ui.data = st.data;
  }
  if (ui.jumpLine >= 0 && !ui.todos) {
    const int n = static_cast<int>(ui.ed.doc.lines.size());
    if (n > 0) {
      const int l = gl::clampSafe(ui.jumpLine, 0, n - 1);
      ui.ed.caret = ui.ed.anchor = nt::Pos{l, static_cast<int>(ui.ed.doc.lines[static_cast<size_t>(l)].cells.size())};
      noteedit::focus(ui.ed);
    }
    ui.jumpLine = -1;
  }

  // ---- page ----
  const ImVec2 w0 = F.p(kPad, kPageY), w1 = F.p(kW - kPad, kPageY + kPageH);
  dl->AddRectFilled(w0, w1, P.field, F.u(4));
  dl->AddRect(w0, w1, ui.ed.focused ? theme::withAlpha(P.hot, 0.55f) : P.line, F.u(4), 0, std::max(1.0f, F.u(1)));
  noteedit::Style sty;
  sty.k = F.s;
  sty.regular = a.fontRegular;
  sty.bold = a.fontBold;
  sty.mono = a.fontMono;
  sty.italic = a.fontItalic;
  sty.body = 13.0f;
  sty.placeholder = i18n::tr("Write here. # heading, - list, [ ] task");
  noteedit::Host host;
  noteref::hook(a, host);
  host.hint = [&a](const std::string& h) { a.setHint(h); };
  host.undo = [&a](bool redo) { redo ? undoui::redo(a) : undoui::undo(a); };
  host.timeNow = [&a]() { return timeRef(a, static_cast<Tick>(std::max(0.0, a.engine.position()))); };
  ui.ed.keepFocus = false;
  const ImVec2 in0(w0.x + F.u(1), w0.y + F.u(1)), in1(w1.x - F.u(1), w1.y - F.u(1));
  const std::vector<TodoRow> todoRows = collectTodos(pages);
  int openTasks = 0;
  for (const TodoRow& r : todoRows) openTasks += !r.checked;
  if (ui.todos) {
    // header row in the toolbar's place: the view's name and count, Show done, Back to the page
    char head[96];
    std::snprintf(head, sizeof head, "%s  \xC2\xB7  %s", i18n::tr("To-dos"), i18n::plural(openTasks, "%d open task", "%d open tasks").c_str());
    const float hfs = F.u(13.0f);
    const ImVec2 hts = a.fontBold->CalcTextSizeA(hfs, FLT_MAX, 0, head);
    dl->AddText(a.fontBold, hfs, ImVec2(F.p(kPad + 4, 0).x, std::round(F.p(0, kToolY + kToolH * 0.5f).y - hts.y * 0.5f)), P.text, head);
    if (barButton("##tdone", F.p(kW - kPad - 196, kToolY), F.p(kW - kPad - 100, kToolY + kToolH), i18n::tr("Show done"), ui.showDone, a.fontRegular, F.u(12.0f))) ui.showDone = !ui.showDone;
    if (ImGui::IsItemHovered()) a.setHint(i18n::tr("List ticked tasks too"));
    if (barButton("##tback", F.p(kW - kPad - 92, kToolY), F.p(kW - kPad, kToolY + kToolH), i18n::tr("Back to page"), false, a.fontRegular, F.u(12.0f))) ui.todos = false;
    bool toggled = false;
    const int jump = drawTodos(a, ui, pages, todoRows, in0, in1, F.s, &toggled);
    if (toggled) {
      PluginState ns = st;
      ns.data = encodeNotes(pages);
      setPluginState(a, t, ns, "Tick a task in notes");
    }
    if (jump >= 0) {
      ui.todos = false;
      if (jump != page) setPage(jump);
      else ui.page = -1;  // same page: sync again so the caret lands on the line
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) ui.todos = false;
  } else {
  noteedit::toolbar(ui.ed, F.p(kPad, kToolY), F.p(kW - kPad, kToolY + kToolH), sty, host);
  if (noteedit::page("##notespage", ui.ed, in0, ImVec2(in1.x - in0.x, in1.y - in0.y), sty, host)) {
    pages[static_cast<size_t>(page)] = ui.ed.src;
    PluginState ns = st;
    ns.data = encodeNotes(pages);
    if (ImGui::GetTime() - ui.lastWrite > 2.0) ui.base = ui.data;  // a new burst starts from what is there now
    ui.lastWrite = ImGui::GetTime();
    ui.data = ns.data;
    setPluginState(a, t, ns, ui.ed.editLabel, ui.ed.burst);
  }
  noteedit::overlays(ui.ed, sty, host);
  if (ui.ed.changed) {  // a toolbar or menu edit after the page was drawn
    pages[static_cast<size_t>(page)] = ui.ed.src;
    PluginState ns = st;
    ns.data = encodeNotes(pages);
    if (ImGui::GetTime() - ui.lastWrite > 2.0) ui.base = ui.data;  // a new burst starts from what is there now
    ui.lastWrite = ImGui::GetTime();
    ui.data = ns.data;
    setPluginState(a, t, ns, ui.ed.editLabel, ui.ed.burst);
    ui.ed.changed = false;
  }
  if (ui.ed.focused && ImGui::IsKeyPressed(ImGuiKey_PageDown, false) && ImGui::GetIO().KeyCtrl) setPage(page + 1);
  if (ui.ed.focused && ImGui::IsKeyPressed(ImGuiKey_PageUp, false) && ImGui::GetIO().KeyCtrl) setPage(page - 1);
  }

  // ---- page bar: previous, page number, next, the 100-page strip ----
  const float fs = F.u(12.0f);
  const bool prevHit = barButton("##prev", F.p(kPad, kBarY), F.p(kPad + 26, kBarY + kBarH), "<", false, a.fontBold, fs, i18n::tr("Previous page")); gsf::live::item("previousPage"); if (prevHit) setPage(page - 1);
  if (ImGui::IsItemHovered()) a.setHint(i18n::tr("Previous page"));
  {
    const ImVec2 q0 = F.p(kPad + 30, kBarY), q1 = F.p(kPad + 118, kBarY + kBarH);
    dl->AddRectFilled(q0, q1, P.field, F.u(3));
    char buf[32];
    std::snprintf(buf, sizeof buf, "%s %d", i18n::tr("Page"), page + 1);
    const ImVec2 ts = a.fontRegular->CalcTextSizeA(fs, FLT_MAX, 0, buf);
    dl->AddText(a.fontRegular, fs, ImVec2(std::round((q0.x + q1.x - ts.x) * 0.5f), std::round((q0.y + q1.y - ts.y) * 0.5f)), P.text, buf);
  }
  const bool nextHit = barButton("##next", F.p(kPad + 122, kBarY), F.p(kPad + 148, kBarY + kBarH), ">", false, a.fontBold, fs, i18n::tr("Next page")); gsf::live::item("nextPage"); if (nextHit) setPage(page + 1);
  if (ImGui::IsItemHovered()) a.setHint(i18n::tr("Next page"));
  {
    const ImVec2 q = F.p(kPad + 156, kBarY), q1 = F.p(kW - kPad - 104, kBarY + kBarH);
    dl->AddRectFilled(q, q1, P.field, F.u(3));
    ImGui::SetCursorScreenPos(q);
    ImGui::InvisibleButton("##strip", ImVec2(q1.x - q.x, q1.y - q.y));
    gsf::live::item("pageStrip");
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Pages"), std::to_string(page + 1) + " / " + std::to_string(kNotePages));
    const float cw = (q1.x - q.x - F.u(8)) / kNotePages;
    for (int k = 0; k < kNotePages; ++k) {
      const float x = q.x + F.u(4) + k * cw;
      const bool on = k == page, used = !pages[static_cast<size_t>(k)].empty();
      const float hh = on ? F.u(16) : used ? F.u(10) : F.u(6);
      const float cy = (q.y + q1.y) * 0.5f;
      dl->AddRectFilled(ImVec2(std::round(x + cw * 0.2f), std::round(cy - hh * 0.5f)), ImVec2(std::round(x + cw * 0.2f) + std::max(1.0f, std::round(cw * 0.6f)), std::round(cy + hh * 0.5f)),
                        on ? P.hot : used ? P.textDim : theme::withAlpha(P.textFaint, 0.5f), F.u(1));
    }
    if (ImGui::IsItemHovered()) {
      const int k = std::clamp(static_cast<int>((ImGui::GetIO().MousePos.x - q.x - F.u(4)) / cw), 0, kNotePages - 1);
      int used = 0;
      for (const auto& pg : pages) used += !pg.empty();
      const std::string title = nt::pageTitle(pages[static_cast<size_t>(k)]);
      char buf[160];
      std::snprintf(buf, sizeof buf, "%s %d%s%s \xC2\xB7 %d / %d", i18n::tr("Page"), k + 1, title.empty() ? "" : ": ", title.substr(0, 60).c_str(), used, kNotePages);
      a.setHint(buf);
      if (ImGui::IsItemClicked()) setPage(k);
    }
  }
  {
    char lab[64];
    std::snprintf(lab, sizeof lab, openTasks > 0 ? "%s  %d" : "%s", i18n::tr("To-dos"), openTasks);
    if (barButton("##todosbtn", F.p(kW - kPad - 96, kBarY), F.p(kW - kPad, kBarY + kBarH), lab, ui.todos, a.fontRegular, fs)) ui.todos = !ui.todos;
    if (ImGui::IsItemHovered()) a.setHint(i18n::tr("Every task of every page in one list"));
  }
  hb2::trace(t, "gl.notes", F.p(0, 0).y, F.p(0, kH).y);
  F.end(kW, kH);
}

// Dev checks (--dev-input): "notesed set <file> [page]" · "notesed dump <file> [page]" · "notesed focus" ·
// "notesed caret <line> <cell> [<anchor line> <anchor cell>]" · "notesed todos [on|off|done]" · "notesed ref <kind> <index>" · "notesed chips" · "notesed state".
bool notesDevCommand(App& a, const std::string& cmd, const std::vector<std::string>& args) {
  if (cmd != "notesed" || args.empty()) return false;
  const std::string& op = args[0];
  PluginTarget t = gLastNotes;
  if (t.owner == kNoId) {  // no editor drawn yet: the first Notes in the song
    const Song& s = a.doc.song();
    for (const auto& tr : s.mixer)
      for (size_t k = 0; k < tr.slots.size(); ++k)
        if (tr.slots[k].plugin.type == "gl.notes" && t.owner == kNoId) t = PluginTarget{tr.id, static_cast<int>(k)};
  }
  const PluginState* cur = t.state(a.doc.song());
  if (!cur) {
    std::printf("notesed: no Notes\n");
    return true;
  }
  NotesUi& ui = notesUis[t.key()];
  const bool pageArg = (op == "set" || op == "dump") && args.size() > 2;  // "ref <kind> <index>" takes the open page
  const int page = pageArg ? std::atoi(args[2].c_str()) - 1 : std::clamp(static_cast<int>(val(*cur, NtPage, 1) + 0.5f), 1, kNotePages) - 1;
  if (op == "set" && args.size() > 1) {
    std::ifstream in(args[1], std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    std::vector<std::string> pages = decodeNotes(cur->data);
    pages[static_cast<size_t>(std::clamp(page, 0, kNotePages - 1))] = ss.str();
    PluginState ns = *cur;
    ns.data = encodeNotes(pages);
    setPluginState(a, t, ns, "set notes");
  } else if (op == "dump" && args.size() > 1) {
    const std::vector<std::string> pages = decodeNotes(cur->data);
    std::ofstream out(args[1], std::ios::binary);
    out << pages[static_cast<size_t>(std::clamp(page, 0, kNotePages - 1))];
  } else if (op == "focus") {
    noteedit::focus(ui.ed);
  } else if (op == "caret" && args.size() > 2) {
    ui.ed.caret = nt::Pos{std::atoi(args[1].c_str()), std::atoi(args[2].c_str())};
    ui.ed.anchor = args.size() > 4 ? nt::Pos{std::atoi(args[3].c_str()), std::atoi(args[4].c_str())} : ui.ed.caret;
    noteedit::focus(ui.ed);
  } else if (op == "todos") {  // "notesed todos [on|off|done]": the To-dos view (done: Show done on)
    const std::string v = args.size() > 1 ? args[1] : "on";
    ui.todos = v != "off";
    ui.showDone = v == "done";
    if (ui.todos) {
      const std::vector<TodoRow> rows = collectTodos(decodeNotes(cur->data));
      int open = 0;
      for (const TodoRow& r : rows) open += !r.checked;
      std::printf("notesed: todos %zu open %d\n", rows.size(), open);
    }
  } else if (op == "ref" && args.size() > 2) {  // "notesed ref track|channel|mixer|scene|marker <index>": a reference at the page's end
    const Song& s = a.doc.song();
    const int i = std::atoi(args[2].c_str());
    const std::string& kind = args[1];
    nt::Ref r;
    if (kind == "track") r = noteref::trackRef(a, i);
    else if (kind == "marker") r = noteref::markerRef(a, i);
    else if (kind == "mixer" && i >= 0 && i < static_cast<int>(s.mixer.size())) r = noteref::mixerRef(a, s.mixer[static_cast<size_t>(i)].id);
    else if (kind == "channel" && i >= 0 && i < static_cast<int>(s.channels.size()))
      r = nt::Ref{"gl:ch/" + std::to_string(s.channels[static_cast<size_t>(i)].id), s.channels[static_cast<size_t>(i)].name, nt::RefKind::Channel, true};
    else if (kind == "scene") r = nt::Ref{"gl:scene/+" + std::to_string(i), "Scene", nt::RefKind::Scene, true};
    else if (kind == "chord" && i >= 0 && i < static_cast<int>(s.harmony.chords.size())) r = noteref::chordRef(a, s.harmony.chords[static_cast<size_t>(i)].id);
    else if (kind == "region" && !s.patterns.empty() && !s.channels.empty())
      r = noteref::regionRef(a, s.patterns[0].id, s.channels[0].id, 0, static_cast<Tick>(i), 1);
    else if (kind == "workspace") {
      for (const nt::Ref& m : noteref::mentions(a, ""))
        if (m.kind == nt::RefKind::Workspace && r.target.empty()) r = m;
    }
    if (r.target.empty()) {
      std::printf("notesed: no such item\n");
    } else {
      r = noteref::materialize(a, r);
      const PluginState* now = t.state(a.doc.song());
      std::vector<std::string> pages = decodeNotes(now->data);
      std::string& pg = pages[static_cast<size_t>(std::clamp(page, 0, kNotePages - 1))];
      pg += (pg.empty() || pg.back() == '\n' ? "" : " ") + nt::refMarkup(r);
      PluginState ns = *now;
      ns.data = encodeNotes(pages);
      setPluginState(a, t, ns, "Insert a reference in notes");
        std::printf("notesed: ref %s\n", r.target.c_str());
    }
  } else if (op == "resettrack" && args.size() > 1) {  // a playlist track back to its defaults, as Clips and Reset empty tracks do
    const int i = std::atoi(args[1].c_str());
    a.doc.editSong("reset a track", [i](Song& x) {
      if (i >= 0 && i < static_cast<int>(x.tracks.size())) {
        x.tracks[static_cast<size_t>(i)].name = "Gone";
        trackmodes::resetTrack(x.tracks[static_cast<size_t>(i)]);
      }
    });
  } else if (op == "fixture") {  // a chord (Am7 at the start) and a marker ("Drop", bar 2) to refer to
    a.doc.editSong("notes fixture", [](Song& x) {
      harmony::typeChords(x.harmony, x, 0, x.barTicks(), "Am7");
      Marker m;
      m.pos = x.barTicks();
      m.name = "Drop";
      x.markers.push_back(m);
    });
  } else if (op == "chips") {  // every reference on the page as it resolves now
    const nt::Doc d = nt::parse(decodeNotes(cur->data)[static_cast<size_t>(std::clamp(page, 0, kNotePages - 1))]);
    for (const nt::Ref& r : d.refs) {
      const noteedit::ChipView v = noteref::chip(a, r);
      std::printf("notesed: chip %s [%s] gone %d\n", r.target.c_str(), v.label.empty() ? r.label.c_str() : v.label.c_str(), v.gone ? 1 : 0);
    }
  } else if (op == "state") {
    std::printf("notesed: focused %d caret %d:%d anchor %d:%d lines %zu bytes %zu\n", ui.ed.focused ? 1 : 0, ui.ed.caret.line, ui.ed.caret.cell, ui.ed.anchor.line,
                ui.ed.anchor.cell, ui.ed.doc.lines.size(), ui.ed.src.size());
  } else {
    return false;
  }
  std::fflush(stdout);
  return true;
}

}  // namespace gl::packs::utility
