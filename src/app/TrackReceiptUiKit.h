// Gridline - the Track Receipt window's shared parts (see TrackReceiptUi.h). The shell
// (TrackReceiptUi.cpp) owns the window, the steps, the measuring job and the footer; each page
// has its own file:
//   TrackReceiptUiFiles.cpp    the files page (tick the licensed samples, link files to songs)
//   TrackReceiptUiResults.cpp  the results summary and the song cards
//   TrackReceiptUiUses.cpp     the uses inside a song card, parts typed by hand, uses not counted
//   TrackReceiptUiAreas.cpp    what each marker area of the arrangement uses
//   TrackReceiptUiRelease.cpp  the release and the writers
//   TrackReceiptUiCompare.cpp  versions: keep one, compare with one (K-321j)
// The pieces they share (the window state, a text field, labels, chips, the timeline bar) are here.
#pragma once
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>
#include "../core/I18n.h"
#include "../core/ReceiptSnapshot.h"
#include "../core/TrackReceipt.h"
#include "../engine/TrackReceiptPass.h"
#include "A11yTree.h"
#include "Theme.h"
#include "TrackReceiptLook.h"

namespace gl {

class App;

namespace receiptui {

constexpr float kW = 720.0f;  // content width

struct State {
  bool open = false, focus = false;
  int page = 0;  // 0 picker, 1 measuring, 2 results, 3 compare (K-321j)
  char search[128] = {};
  int filter = 0;  // K-321m: the files page shows 0 all, 1 licensed (ticked), 2 derived, 3 not measured, 4 missing
  receipt::Measurement scanned, measured;
  std::shared_ptr<const Song> measuredSong;  // K-602: the song `measured` was read from
  uint64_t changedAt = ~uint64_t{0};         // the document revision `changed` was found for
  bool changed = false;                      // the song is no longer the one measured
  receipt::Report pick, report;
  receipt::Saved saved;
  std::vector<receipt::FileRef> refs;
  std::string lastFile;
  double demoProgress = -1;  // screenshots: a frozen progress page
  int demoScrollAreas = 0;   // screenshots ("areas"): frames left to scroll the results to the areas
  int demoHover = 0;         // screenshots ("hover", K-321m): frames left to hold the mouse on the first timeline part
  int demoHoverPart = 0;     // (the part of the first timeline that "hover" / `receipt hover` points at)
  int demoScrollDetail = 0;
  std::string demoPopup;     // (dev, screenshots: `receipt menu versions|saveas`, K-321j)
  float demoScrollTo = -1;   // (dev, screenshots: `receipt scroll <y>`: the results list held at y)  // screenshots ("detail", K-321g): frames left to scroll to the first "How it is played"
  // K-321m (dev, `receipt geom`): the last frame's first timeline as drawn.
  struct Geom {
    int waveCols = 0;              // waveform columns drawn
    ImU32 wave = 0, well = 0;      // the waveform's colour as drawn (alpha included) and the well's
    bool tip = false;              // a timeline tooltip was shown
    int part = -1;                 // the part it is for
    Box partBox, rowBox, tipBox, win, list;
    float listScroll = 0, listMax = 0;  // the results list's scroll and its end
    // The results list's bottom edge: text glyphs that reach within 4 px of it (or cross it), and how many of
    // those lie under its bottom fade (a row cut by the edge must read as "more below").
    int edgeNear = 0, edgeFaded = 0;
    unsigned focus = 0;             // the list's field with the keyboard (0 = none), its top and bottom, 1 = a fade lies on it
    float focusY0 = 0, focusY1 = 0;
    int focusFaded = 0;
    int topNear = 0, topFaded = 0;  // the same at its top edge, once the list is scrolled
    int page = -1;                 // the page drawn (as State::page; -1: the window was not)
    const char* menu = "-";        // the footer menu drawn open: "versions" or "saveas"
  } geom, geomNext;
  struct Compare {           // K-321j: the comparison shown on page 3
    receipt::Snapshot base, now;
    receipt::Diff diff;
    std::string from;        // the version's date, or the file's name
  } cmp;
  std::string docJson;       // Song::trackReceipt as `saved` last took it up (a change elsewhere is taken up)
};
State& S();  // (TrackReceiptUi.cpp)
// The song pages of the Tracklib samples are being read (core/TracklibLookup.h).
bool lookingUp();

// The typed fields changed: saved in the project (one undo step) and the reports rebuilt.
void commit(App& a);

// ---- pages

void filesPage(App& a);                                          // TrackReceiptUiFiles.cpp
void resultsPage(App& a);                                        // TrackReceiptUiResults.cpp
void timelineUses(const receipt::Timeline& t, float x0);         // TrackReceiptUiUses.cpp
void drawTimeline(App& a, const receipt::Timeline& t, float w);  // TrackReceiptUiUses.cpp (K-321m: waveform, hover, click)
void goToUse(App& a, ObjectId owner);                               // TrackReceiptUiUses.cpp (K-321m): a click on a timeline part
void timelineLegend(const receipt::SongRow& sr);                  // TrackReceiptUiUses.cpp (K-321m)
void drawUnmeasured(App& a, const receipt::SongRow& sr, float x0);  // TrackReceiptUiUses.cpp (K-321f)
void usedAndPlays(const receipt::SongRow& sr, float x0);           // TrackReceiptUiUses.cpp (K-321g)
void heardRow(App& a, const receipt::SongRow& sr, float x0);       // TrackReceiptUiUses.cpp (K-321h)
void startHeard(App& a);                                           // TrackReceiptUi.cpp (K-321h): listen on the reads measured
void startCalculate(App& a);                                       // TrackReceiptUi.cpp: as the Calculate button
bool songChanged(App& a);                                          // TrackReceiptUi.cpp (K-602): since it was measured
std::string fingerprintDir(const App& a);                          // TrackReceiptUi.cpp (K-321i): <config>/fingerprints
void rebuildIndex(App& a);                                         // TrackReceiptUi.cpp (K-321i): the licensed folder, in the background
bool indexing();
void useOrReject(App& a, const std::string& fileHash, bool use);  // TrackReceiptUiFiles.cpp (K-321i): one undo step
void drawUseDetail(App& a, const receipt::SongRow& sr, float x0);  // TrackReceiptUiUses.cpp (K-321g)
void notCounted(App& a, const receipt::Report& r);               // TrackReceiptUiUses.cpp
void areasSection(App& a, const receipt::Report& r);             // TrackReceiptUiAreas.cpp
void releaseSection(App& a);                                     // TrackReceiptUiRelease.cpp
// K-321j (TrackReceiptUiCompare.cpp): versions.
receipt::Snapshot currentSnapshot(const std::string& date = {});  // the results as a version (date "" = now)
void keepVersion(App& a);                                          // kept in the project (one undo step); the user told when the oldest go
void compareWith(App& a, const receipt::Snapshot& base, const std::string& from);  // opens page 3
void compareWithFile(App& a, const std::string& path);             // a saved .json (told when it is not one)
void versionsPopup(App& a);                                        // "##versions": keep, the kept ones, a file
void comparePage(App& a);

// ---- the kit

namespace kit {

inline int resizeCb(ImGuiInputTextCallbackData* d) {
  if (d->EventFlag == ImGuiInputTextFlags_CallbackResize) {
    auto* str = static_cast<std::string*>(d->UserData);
    str->resize(static_cast<size_t>(d->BufTextLen));
    d->Buf = str->data();
  }
  return 0;
}

}  // namespace kit

// A text field bound to a std::string; true when an edit is finished (focus left / Enter).
inline bool field(const char* id, std::string& v, float w, const char* hint = "") {
  ImGui::SetNextItemWidth(w);
  if (v.capacity() < 64) v.reserve(64);
  ImGui::InputTextWithHint(id, hint, v.data(), v.capacity() + 1, ImGuiInputTextFlags_CallbackResize, kit::resizeCb, &v);
  return ImGui::IsItemDeactivatedAfterEdit();
}

// While a song's card is drawn and the list has several: the song its fields are for (a11y names, "Fee, Lead vocal").
inline std::string& fieldsSong() {
  static std::string s;
  return s;
}
inline std::string fieldName(const char* t) { return fieldsSong().empty() ? std::string(t) : t + (", " + fieldsSong()); }

// A field's label, with the field at x = w: it is the field's name for a screen reader too.
inline void label(const char* t, float w) {
  const auto& P = theme::pal();
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(theme::vec(P.textDim), "%s", t);
  ImGui::SameLine(w);
  if (a11ytree::collecting()) a11ytree::formLabel(fieldName(t).c_str());
}

// The accent as a text colour: only as far from the plain accent as 4.5:1 needs on the window, which all of
// this window's accent texts stand on.
inline ImU32 accentText() {
  const auto& P = theme::pal();
  return theme::readableOnEach(P.accent | IM_COL32_A_MASK, {P.surface900});
}

// The used parts of one original on a bar (seconds 0..length).
inline void timelineBar(const receipt::Timeline& t, float w) {
  const auto& P = theme::pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float h = 10.0f;
  dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), P.well, h * 0.5f);
  const double len = std::max(t.length, 0.001);
  for (const receipt::Range& r : t.used) {
    const float a = p.x + w * static_cast<float>(std::clamp(r.a / len, 0.0, 1.0));
    const float b = p.x + w * static_cast<float>(std::clamp(r.b / len, 0.0, 1.0));
    dl->AddRectFilled(ImVec2(a, p.y), ImVec2(std::max(a + 1.5f, b), p.y + h), P.accent);
  }
  ImGui::Dummy(ImVec2(w, h));
  ImGui::PushFont(nullptr, theme::kFontLabel);
  ImGui::TextColored(theme::vec(P.textFaint), "0:00");
  const std::string end = receipt::timeText(t.length);
  ImGui::SameLine(w - ImGui::CalcTextSize(end.c_str()).x + ImGui::GetStyle().WindowPadding.x * 0.0f);
  ImGui::TextColored(theme::vec(P.textFaint), "%s", end.c_str());
  ImGui::PopFont();
}

inline std::string tierText(const receipt::SongRow& s) {
  if (s.seconds <= 0) return i18n::tr("Not played");
  if (s.over) return i18n::tr("Over 60 s: not licensable");
  char b[64];
  std::snprintf(b, sizeof b, i18n::tr("Up to %d s"), s.tier);
  return b;
}

inline void chip(const std::string& t, ImU32 bg, ImU32 fg) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 ts = ImGui::CalcTextSize(t.c_str());
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const ImVec2 sz(ts.x + 16, ts.y + 4);
  dl->AddRectFilled(p, ImVec2(p.x + sz.x, p.y + sz.y), bg, sz.y * 0.5f);
  dl->AddText(ImVec2(p.x + 8, p.y + 2), fg, t.c_str());
  ImGui::Dummy(sz);
}

inline std::string songDisplay(const std::string& key, const receipt::Report& r) {
  for (const receipt::SongRow& s : r.songs)
    if (s.key == key) return s.artist.empty() ? s.title : s.artist + " - " + s.title;
  for (const receipt::FileRow& f : r.files)  // a song with nothing counted yet (not ticked)
    if (f.song == key && !f.songTitle.empty()) return f.songTitle;
  return key;
}

}  // namespace receiptui

}  // namespace gl
