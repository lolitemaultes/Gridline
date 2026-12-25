// Gridline — K-477 H3: the Fit to chords popover. See FitChordsUi.h.
#include "FitChordsUi.h"
#include "../core/StepNotes.h"
#include <algorithm>
#include <cstdio>
#include "../../third_party/imgui/imgui.h"
#include "../core/ClampSafe.h"
#include "../core/I18n.h"
#include "../core/Meter.h"
#include "../core/SongTools.h"
#include "App.h"
#include "GsfLive.h"
#include "HarmonyUi.h"
#include "Keys.h"
#include "Theme.h"
#include "Widgets.h"

namespace gl::fitui {

namespace {

constexpr const char* kPopup = "##fitchords";
// The three modes (ops::FitMode order) and what each does, shown under the choice.
const char* const kModes[] = {i18n::N_("Keep passing notes"), i18n::N_("Nearest chord tone"), i18n::N_("Follow the root")};
const char* const kModeHints[] = {
    i18n::N_("Notes on a beat move to the nearest chord tone; notes between beats only need to be in the key."),
    i18n::N_("Every note moves to the nearest tone of the chord over it."),
    i18n::N_("Every note moves with the chord's root, from the first chord (for riffs and bass lines).")};

// Focus stops for the keyboard (in Tab order).
enum Stop { kMode = 0, kCopy, kFit, kCancel, kStops };

struct State {
  bool wanted = false;  // open from the next frame on
  bool open = false;
  Target t;
  int mode = 0;
  int copy = 0;  // reused question: 0 fit the pattern, 1 make a copy for the clip's place
  bool reused = false;
  int hereBar = 1, otherBar = 1;
  int focus = kMode;
  ImVec2 at{0, 0};
  int lastMoved = -1, lastTotal = -1;
  std::string lastText;  // what the fit said (dev)
  ImVec2 winMin{0, 0}, winSize{0, 0};  // the popover's window last frame (dev: exact crops)
  float hintContrast = 0;  // the mode hint's text against the popover's fill (dev: WCAG ratio)
} g;

int barOf(const Song& s, Tick t) {
  const MeterMap mm(s);
  return static_cast<int>(mm.barIndex(std::max<Tick>(0, t))) + 1;
}

// The moved / total line (plural on the total), translated.
std::string movedText(int moved, int total) {
  return i18n::pluralf(total, "Moved %d of %d note", "Moved %d of %d notes", moved, total);
}

void apply(App& a) {
  ops::FitRequest rq;
  rq.pattern = g.t.pattern;
  rq.channels = g.t.channels;
  rq.sel = g.t.sel;
  rq.shownList = g.t.shownList;
  rq.fromClip = g.t.fromClip;
  rq.playhead = static_cast<Tick>(a.engine.position());
  rq.makeCopy = g.reused && g.copy == 1 && g.t.fromClip != kNoId;
  ObjectId copied = kNoId;
  const ops::FitResult r = ops::fitPattern(a.doc, rq, static_cast<ops::FitMode>(g.mode), &copied);
  if (copied != kNoId) {
    a.selectPattern(copied);
    a.pianoFromClip = g.t.fromClip;
  }
  // The notes are sorted by pitch where they start together: the selection stays with its notes, not with their places.
  if (const auto it = r.selected.find(a.selChannel); it != r.selected.end() && rq.shownList && (copied != kNoId ? copied : rq.pattern) == a.curPattern) {
    a.piano.selected = stepnotes::places(stepnotes::view(a.doc.song(), a.curPattern, a.selChannel), it->second);
    a.piano.selPattern = a.curPattern, a.piano.selChannel = a.selChannel;
  }
  g.lastMoved = r.moved, g.lastTotal = r.total;
  a.settings.set("piano.fitMode", static_cast<double>(g.mode));
  g.lastText = movedText(r.moved, r.total);
  a.notify(g.lastText);
}

// A focus outline around the item just drawn (keyboard focus only).
void ring(int stop) {
  if (g.focus != stop) return;
  const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
  ImGui::GetWindowDrawList()->AddRect(ImVec2(mn.x - 2, mn.y - 2), ImVec2(mx.x + 2, mx.y + 2), theme::pal().accent, 4.0f, 0, 2.0f);
}

}  // namespace

bool available(const App& a) { return !a.doc.song().harmony.chords.empty(); }

const char* unavailableHint() { return i18n::tr("Add chords to the song's chord lane first"); }

Target pianoTarget(const App& a) {
  Target t;
  t.pattern = a.curPattern;
  if (a.selChannel != kNoId) t.channels = {a.selChannel};
  const Pattern* p = a.doc.song().pattern(a.curPattern);
  t.shownList = true;  // K-22: the piano roll's list, with the channel's rack steps; its selection counts them
  if (p && a.selChannel != kNoId && a.piano.selPattern == a.curPattern && a.piano.selChannel == a.selChannel && !a.piano.selected.empty()) {
    std::vector<bool> sel(stepnotes::view(a.doc.song(), *p, a.selChannel).size(), false);
    for (size_t i : a.piano.selected)
      if (i < sel.size()) sel[i] = true;
    if (!sel.empty()) t.sel[a.selChannel] = sel;
  }
  t.fromClip = a.pianoFromClip;
  return t;
}

void open(App& a, const Target& t) {
  if (!available(a) || !a.doc.song().pattern(t.pattern)) {
    a.notify(unavailableHint());
    return;
  }
  g.t = t;
  g.wanted = true;
  g.mode = std::clamp(static_cast<int>(a.settings.getNumber("piano.fitMode")), 0, 2);
  g.copy = 0;
  g.focus = kMode;
  g.at = ImGui::GetIO().MousePos;
  const Song& s = a.doc.song();
  Tick other = -1;
  const Tick playhead = static_cast<Tick>(a.engine.position());
  g.reused = ops::reusedUnderOtherChords(s, t.pattern, t.fromClip, playhead, &other);
  g.hereBar = barOf(s, ops::patternSongPosition(s, t.pattern, t.fromClip, playhead));
  g.otherBar = barOf(s, other);
}

void rowHint(App& a, bool ok, const char* english) {
  if (ok) {
    ui::Hint(english);
  } else {
    ui::Hint("Add chords to the song's chord lane first");
    // (a disabled row is not hovered for ui::Hint: its reason is shown here)
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) a.setHint(unavailableHint());
  }
}

void pianoMenuItem(App& a) {
  const bool ok = available(a) && a.doc.song().pattern(a.curPattern);
  if (ImGui::MenuItem(i18n::tr("Fit to chords..."), keys::label("piano.fitToChords"), false, ok)) open(a, pianoTarget(a));
  rowHint(a, ok, "Move the selected notes (or all) onto the song's chords: one undo step");
}

void draw(App& a) {
  if (g.wanted) {
    g.wanted = false;
    g.open = true;
    ImGui::OpenPopup(kPopup);
  }
  if (!g.open) return;
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(gl::clampSafe(g.at.x, vp->WorkPos.x + 8, vp->WorkPos.x + vp->WorkSize.x - 8),
                                 gl::clampSafe(g.at.y, vp->WorkPos.y + 8, vp->WorkPos.y + vp->WorkSize.y - 8)),
                          ImGuiCond_Appearing, ImVec2(0.0f, 0.0f));
  if (!ImGui::BeginPopup(kPopup, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
    g.open = false;
    return;
  }
  gsf::live::Scope scope("fitToChords");  // fitToChords/title, mode[#option:k], modeHint, question, copy[#option:k], cancel, fit
  auto skip = [&](int f) { return f == kCopy && !g.reused; };
  // Keyboard: Tab / Shift+Tab, Left / Right on a choice, Enter fits, Esc cancels.
  bool fit = false, cancel = false;
  if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
    if (ImGui::IsKeyPressed(ImGuiKey_Tab)) {
      const int d = ImGui::GetIO().KeyShift ? -1 : 1;
      do g.focus = (g.focus + d + kStops) % kStops;
      while (skip(g.focus));
    }
    if (g.focus == kMode && ImGui::IsKeyPressed(ImGuiKey_RightArrow)) g.mode = std::min(2, g.mode + 1);
    if (g.focus == kMode && ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) g.mode = std::max(0, g.mode - 1);
    if (g.focus == kCopy && g.t.fromClip != kNoId && ImGui::IsKeyPressed(ImGuiKey_RightArrow)) g.copy = 1;
    if (g.focus == kCopy && ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) g.copy = 0;
    if (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)) (g.focus == kCancel ? cancel : fit) = true;
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) cancel = true;
  }
  ImGui::PushFont(a.fontBold, theme::kFontBody);
  ImGui::TextUnformatted(i18n::tr("Fit to chords"));
  ImGui::PopFont();
  gsf::live::itemAbs("fitToChords/title");
  ImGui::Spacing();
  const char* modes[3] = {i18n::tr(kModes[0]), i18n::tr(kModes[1]), i18n::tr(kModes[2])};
  const char* hints[3] = {i18n::tr(kModeHints[0]), i18n::tr(kModeHints[1]), i18n::tr(kModeHints[2])};
  if (ui::Segmented("mode", modes, 3, &g.mode, 0.0f, 0.0f, hints)) g.focus = kMode;
  const ImVec2 m0 = ImGui::GetItemRectMin(), m1 = ImGui::GetItemRectMax();
  const float rowW = m1.x - m0.x;  // the popover's text and buttons keep to the choice's width
  ring(kMode);
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + rowW);
  // the hint in the quiet text colour, raised to WCAG AA (4.5:1) on the popover's fill where the theme's is fainter
  const ImU32 popBg = ImGui::GetColorU32(ImGuiCol_PopupBg);
  const ImU32 hintCol = theme::readableOn(ImGui::GetColorU32(ImGuiCol_TextDisabled), popBg, 4.5f);
  g.hintContrast = theme::contrastRatio(hintCol, popBg);
  ImGui::PushStyleColor(ImGuiCol_Text, hintCol);
  ImGui::TextUnformatted(hints[g.mode]);
  ImGui::PopStyleColor();
  ImGui::PopTextWrapPos();
  gsf::live::itemAbs("fitToChords/modeHint");
  if (g.reused) {
    ImGui::Spacing();
    char q[160];
    std::snprintf(q, sizeof q, i18n::tr("This pattern also plays at bar %d, under other chords."), g.otherBar);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + rowW);
    ImGui::TextUnformatted(q);
    ImGui::PopTextWrapPos();
    gsf::live::itemAbs("fitToChords/question");
    char o0[96], o1[96];
    std::snprintf(o0, sizeof o0, i18n::tr("Fit it for bar %d"), g.hereBar);
    std::snprintf(o1, sizeof o1, i18n::tr("Make a copy for bar %d"), g.hereBar);
    const char* copyOpts[2] = {o0, o1};
    const char* copyHints[2] = {i18n::tr("The pattern changes everywhere it plays"),
                                i18n::tr("This clip gets its own copy of the pattern, fitted; the other places keep the original")};
    ImGui::BeginDisabled(g.t.fromClip == kNoId);
    // the full content width in equal halves (the control adds 4 px of frame to its segments): its edges line up with the mode choice's
    if (ui::Segmented("copy", copyOpts, 2, &g.copy, (rowW - 4.0f) * 0.5f, 0.0f, copyHints)) g.focus = kCopy;
    ImGui::EndDisabled();
    ring(kCopy);
  }
  ImGui::Spacing();
  ImGui::Spacing();
  // Cancel and Fit at the right edge of the choice's row
  const char* lCancel = i18n::tr("Cancel");
  const char* lFit = i18n::tr("Fit");
  const ImGuiStyle& st = ImGui::GetStyle();
  const float bw = std::ceil(std::max(ImGui::CalcTextSize(lCancel).x, ImGui::CalcTextSize(lFit).x) + st.FramePadding.x * 4);
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, rowW - bw * 2 - st.ItemSpacing.x));
  if (ui::TextButton(lCancel, false, bw, "Close without changing anything (Esc)")) cancel = true;
  gsf::live::itemAbs("fitToChords/cancel");
  ring(kCancel);
  ImGui::SameLine();
  if (ui::PrimaryButton(lFit, bw, "Fit the notes (Enter): one undo step")) fit = true;
  gsf::live::itemAbs("fitToChords/fit");
  ring(kFit);
  g.winMin = ImGui::GetWindowPos(), g.winSize = ImGui::GetWindowSize();
  if (fit) apply(a);
  if (fit || cancel) {
    g.open = false;
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

namespace {
ImVec2 gMenuPos{0, 0}, gMenuSize{0, 0};
}
void devNoteMenuRect(ImVec2 pos, ImVec2 size) { gMenuPos = pos, gMenuSize = size; }

std::string devReport(const App&) {
  char buf[200];
  std::snprintf(buf, sizeof buf, "open %d mode %d focus %d reused %d copy %d here %d other %d moved %d total %d", g.open ? 1 : 0, g.mode, g.focus,
                g.reused ? 1 : 0, g.copy, g.hereBar, g.otherBar, g.lastMoved, g.lastTotal);
  char r[96];
  std::snprintf(r, sizeof r, " rect %.0f %.0f %.0f %.0f", static_cast<double>(g.winMin.x), static_cast<double>(g.winMin.y),
                static_cast<double>(g.winSize.x), static_cast<double>(g.winSize.y));
  char mr[96];
  std::snprintf(mr, sizeof mr, " menu %.0f %.0f %.0f %.0f", static_cast<double>(gMenuPos.x), static_cast<double>(gMenuPos.y),
                static_cast<double>(gMenuSize.x), static_cast<double>(gMenuSize.y));
  char hc[48];
  std::snprintf(hc, sizeof hc, " hintContrast %.2f", static_cast<double>(g.hintContrast));
  return std::string(buf) + " said \"" + g.lastText + "\"" + r + mr + hc;
}

}  // namespace gl::fitui
