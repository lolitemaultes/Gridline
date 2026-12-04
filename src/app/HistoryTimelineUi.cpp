// Gridline — K-98: Visual Project History Timeline & Checkpoints window.
#include "HistoryTimelineUi.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../core/HistoryTimeline.h"
#include "../core/I18n.h"
#include "App.h"
#include "Theme.h"
#include "UndoUi.h"
#include "Widgets.h"

namespace gl::historyui {

namespace {

using theme::pal;

// Checkpoint markers: the theme's solo colour (a warm gold in both themes).
ImU32 goldColor() { return pal().solo; }

ImU32 domainColor(history::Domain d, const theme::Palette& P) {
  switch (d) {
    case history::Domain::Checkpoints: return goldColor();
    case history::Domain::Notes: return P.accent;
    case history::Domain::Clips: return P.led;
    case history::Domain::Mixer: return P.hot;
    case history::Domain::Plugins: return P.monitor;
    case history::Domain::Project:
    case history::Domain::All:
    case history::Domain::Count: break;
  }
  return P.textDim;
}

void drawDiamond(ImDrawList* dl, ImVec2 c, float r, ImU32 fill, ImU32 stroke) {
  const ImVec2 pts[4] = {
      ImVec2(c.x, c.y - r),
      ImVec2(c.x + r, c.y),
      ImVec2(c.x, c.y + r),
      ImVec2(c.x - r, c.y),
  };
  dl->AddConvexPolyFilled(pts, 4, fill);
  dl->AddPolyline(pts, 4, stroke, ImDrawFlags_Closed, 1.25f);
}

// Decoded checkpoint cache keyed by checkpoint id, plus live diff cache keyed by document revision.
struct CheckpointCache {
  std::unordered_map<std::string, Song> decoded;
  std::unordered_map<std::string, std::string> diffs;
  uint64_t diffRevision = ~uint64_t{0};

  const std::string& diffVsCurrent(const HistoryCheckpoint& cp, const Song& current, uint64_t rev) {
    if (diffRevision != rev) {
      diffs.clear();
      diffRevision = rev;
    }
    auto it = diffs.find(cp.id);
    if (it != diffs.end()) return it->second;
    auto dit = decoded.find(cp.id);
    if (dit == decoded.end()) {
      Song s;
      if (history::decodeCheckpointSong(cp, s)) {
        dit = decoded.emplace(cp.id, std::move(s)).first;
      } else {
        return diffs.emplace(cp.id, i18n::tr("Snapshot unavailable")).first->second;
      }
    }
    return diffs.emplace(cp.id, history::diffSummary(dit->second, current)).first->second;
  }

  void prune(const std::vector<HistoryCheckpoint>& cps) {
    if (decoded.size() <= cps.size() + 8) return;
    std::unordered_map<std::string, Song> keep;
    for (const auto& cp : cps) {
      if (auto it = decoded.find(cp.id); it != decoded.end()) keep.emplace(cp.id, std::move(it->second));
    }
    decoded = std::move(keep);
  }
};

struct UiState {
  history::Domain filter = history::Domain::All;
  bool savingOpen = false;
  char nameBuf[128] = "";
  bool focusName = false;
  bool wasShown = false;
  CheckpointCache cache;
};

UiState& uiState() {
  static UiState s;
  return s;
}

// Finds the undo step index (1..N) that saved a given checkpoint name, or -1 if from an earlier session.
int findCheckpointStep(const UndoStack& h, const std::string& cpName) {
  const std::string needle = "save checkpoint: " + cpName;
  for (size_t i = h.size(); i > 0; --i) {
    if (h.labelAt(i - 1) == needle) return static_cast<int>(i);
  }
  return -1;
}

void drawScrubberBar(App& a, float width) {
  const auto& P = pal();
  const UndoStack& h = a.doc.history();
  const auto& cps = a.doc.song().historyCheckpoints;
  const size_t n = h.size();
  const size_t pos = h.position();
  const float barH = 62.0f;

  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p0 = ImGui::GetCursorScreenPos();
  const ImVec2 p1(p0.x + width, p0.y + barH);

  ImGui::InvisibleButton("##hist_scrub", ImVec2(width, barH));
  const bool hovered = ImGui::IsItemHovered();
  const bool active = ImGui::IsItemActive();

  // Background panel.
  dl->AddRectFilled(p0, p1, P.field, theme::kRadius);
  dl->AddRect(p0, p1, hovered || active ? P.lineStrong : P.line, theme::kRadius);

  const float padX = 16.0f;
  const float trackX0 = p0.x + padX;
  const float trackX1 = std::max(trackX0 + 8.0f, p1.x - padX);
  const float trackW = trackX1 - trackX0;
  const float railY = std::round(p0.y + 38.0f);
  const float railH = 6.0f;

  auto posToX = [&](size_t idx) -> float {
    if (n == 0) return trackX0;
    const float t = static_cast<float>(idx) / static_cast<float>(n);
    return trackX0 + t * trackW;
  };

  // Click / drag scrubbing along the horizontal undo timeline.
  if (active && n > 0) {
    const float mx = ImGui::GetIO().MousePos.x;
    const float t = std::clamp((mx - trackX0) / trackW, 0.0f, 1.0f);
    const size_t target = static_cast<size_t>(std::lround(t * static_cast<float>(n)));
    if (target != pos) a.doc.jumpTo(target);
  }

  // Rail background + applied fill.
  dl->AddRectFilled(ImVec2(trackX0, railY - railH * 0.5f), ImVec2(trackX1, railY + railH * 0.5f),
                    theme::withAlpha(P.lineStrong, 0.45f), 3.0f);
  const float curX = posToX(pos);
  if (curX > trackX0) {
    dl->AddRectFilled(ImVec2(trackX0, railY - railH * 0.5f), ImVec2(curX, railY + railH * 0.5f),
                      theme::withAlpha(P.accent, 0.75f), 3.0f);
  }

  // Edit tick marks along the rail.
  for (size_t i = 0; i <= n; ++i) {
    const float tx = std::round(posToX(i)) + 0.5f;
    const bool applied = i <= pos;
    const bool isCur = i == pos;
    const float tickTop = isCur ? railY - 10.0f : railY - 6.0f;
    const float tickBot = isCur ? railY + 10.0f : railY + 6.0f;
    ImU32 col = isCur ? P.hot : applied ? P.textDim : P.textFaint;
    if (i > 0 && !isCur) {
      const history::Domain d = history::classifyEditLabel(h.labelAt(i - 1));
      col = applied ? theme::mix(domainColor(d, P), P.text, 0.25f) : theme::withAlpha(P.textFaint, 0.65f);
    }
    dl->AddLine(ImVec2(tx, tickTop), ImVec2(tx, tickBot), col, isCur ? 2.5f : 1.5f);
  }

  // Scrubber cursor handle.
  dl->AddCircleFilled(ImVec2(curX, railY), 5.5f, P.hot, 16);
  dl->AddCircle(ImVec2(curX, railY), 5.5f, P.ink, 16, 1.25f);

  // Golden diamond checkpoint markers above the rail.
  const float diamondY = std::round(p0.y + 15.0f);
  int hoveredCp = -1;
  const ImVec2 mouse = ImGui::GetIO().MousePos;
  for (size_t ci = 0; ci < cps.size(); ++ci) {
    const int step = findCheckpointStep(h, cps[ci].name);
    float dx = trackX0;
    if (step >= 0 && n > 0) {
      dx = posToX(static_cast<size_t>(step));
    } else if (cps.size() > 1) {
      dx = trackX0 + trackW * (0.12f + 0.76f * static_cast<float>(ci) / static_cast<float>(cps.size() - 1));
    } else {
      dx = trackX0 + trackW * 0.15f;
    }
    const bool nearMouse = hovered && std::fabs(mouse.x - dx) <= 9.0f && std::fabs(mouse.y - diamondY) <= 9.0f;
    if (nearMouse) hoveredCp = static_cast<int>(ci);
    dl->AddLine(ImVec2(dx, diamondY + 6.0f), ImVec2(dx, railY - 4.0f), theme::withAlpha(goldColor(), 0.55f), 1.0f);
    drawDiamond(dl, ImVec2(dx, diamondY), nearMouse ? 7.0f : 6.0f, goldColor(), P.ink);
  }

  // Labels on the left/right edges of the scrubber.
  const char* startTxt = i18n::tr("Start");
  char posBuf[64];
  std::snprintf(posBuf, sizeof posBuf, i18n::tr("Step %zu / %zu"), pos, n);
  dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(p0.x + 8.0f, p1.y - 16.0f), P.textFaint, startTxt);
  const float pw = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, posBuf).x;
  dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(p1.x - pw - 8.0f, p1.y - 16.0f), P.textDim, posBuf);

  // Hover tooltip for checkpoints or nearest undo step.
  if (hovered) {
    if (hoveredCp >= 0) {
      const auto& cp = cps[static_cast<size_t>(hoveredCp)];
      ImGui::BeginTooltip();
      ImGui::TextColored(theme::vec(goldColor()), "%s", cp.name.c_str());
      ImGui::TextColored(theme::vec(P.textDim), "%s", history::formatTimestampDisplay(cp.timestampIso).c_str());
      ImGui::TextColored(theme::vec(P.textFaint), "%s", cp.summary.c_str());
      ImGui::EndTooltip();
    } else if (n > 0) {
      const float t = std::clamp((mouse.x - trackX0) / trackW, 0.0f, 1.0f);
      const size_t idx = static_cast<size_t>(std::lround(t * static_cast<float>(n)));
      ImGui::BeginTooltip();
      if (idx == 0) {
        ImGui::TextUnformatted(i18n::tr("Step 0: Start of session"));
      } else {
        const std::string lbl = h.labelAt(idx - 1);
        const history::Domain d = history::classifyEditLabel(lbl);
        ImGui::Text("#%zu  %s", idx, i18n::tr(lbl.c_str()));
        ImGui::TextColored(theme::vec(P.textDim), "%s · %s", i18n::tr(history::domainName(d)),
                           history::formatTimeShort(h.timestampAt(idx - 1)).c_str());
      }
      ImGui::EndTooltip();
    }
  }
}

void drawCheckpointCard(App& a, const HistoryCheckpoint& cp, size_t idx, float width, UiState& st,
                        std::string& restoreId, std::string& deleteId) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p0 = ImGui::GetCursorScreenPos();
  const float cardH = 74.0f;
  const float pad = 10.0f;
  const float btnW = 72.0f;
  const float btnGap = 6.0f;
  const float btnBlockW = btnW * 2.0f + btnGap + pad;
  const float textX = p0.x + pad + 18.0f;
  const float textMaxW = std::max(80.0f, width - (textX - p0.x) - btnBlockW - 8.0f);

  // Card frame.
  dl->AddRectFilled(p0, ImVec2(p0.x + width, p0.y + cardH), P.surface800, theme::kRadius);
  dl->AddRect(p0, ImVec2(p0.x + width, p0.y + cardH), P.line, theme::kRadius);
  // Subtle golden left accent strip.
  dl->AddRectFilled(ImVec2(p0.x, p0.y + 4.0f), ImVec2(p0.x + 3.0f, p0.y + cardH - 4.0f), goldColor(), 1.5f);

  // Golden diamond badge.
  drawDiamond(dl, ImVec2(p0.x + pad + 6.0f, p0.y + 18.0f), 5.5f, goldColor(), P.ink);

  // Row 1: Checkpoint name (left) + timestamp (right of text column).
  const std::string ts = history::formatTimestampDisplay(cp.timestampIso);
  const float tsW = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, ts.c_str()).x;
  const float nameMaxW = std::max(60.0f, textMaxW - tsW - 10.0f);
  theme::textEllipsis(dl, a.fontBold, theme::kFontBody, ImVec2(textX, p0.y + 10.0f), nameMaxW, P.text, cp.name.c_str());
  dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(p0.x + width - btnBlockW - tsW - 10.0f, p0.y + 12.0f), P.textDim, ts.c_str());

  // Row 2: Snapshot stats summary.
  theme::textEllipsis(dl, ImGui::GetFont(), theme::kFontCaption, ImVec2(textX, p0.y + 30.0f), textMaxW, P.textDim, cp.summary.c_str());

  // Row 3: Live diff vs current song.
  const std::string& diff = st.cache.diffVsCurrent(cp, a.doc.song(), a.doc.revision());
  const std::string diffLine = std::string(i18n::tr("vs current: ")) + diff;
  const ImU32 diffCol = diff == "No differences" ? P.textFaint : P.accent;
  theme::textEllipsis(dl, ImGui::GetFont(), theme::kFontCaption, ImVec2(textX, p0.y + 49.0f), textMaxW, diffCol, diffLine.c_str());

  // Right-aligned Restore and Delete buttons.
  ImGui::PushID(static_cast<int>(idx));
  const float btnY = std::round(p0.y + (cardH - ImGui::GetFrameHeight()) * 0.5f);
  const float btnX = p0.x + width - btnBlockW + 4.0f;
  ImGui::SetCursorScreenPos(ImVec2(btnX, btnY));
  if (ui::TextButton(i18n::tr("Restore"), false, btnW, "Restore this checkpoint as a single undoable step")) {
    restoreId = cp.id;
  }
  ImGui::SetCursorScreenPos(ImVec2(btnX + btnW + btnGap, btnY));
  if (ui::TextButton(i18n::tr("Delete"), false, btnW, "Remove this checkpoint (undoable)")) {
    deleteId = cp.id;
  }
  ImGui::PopID();

  ImGui::SetCursorScreenPos(ImVec2(p0.x, p0.y + cardH + theme::kS2));
}

}  // namespace

void populateDemo(App& a) {
  a.doc.reset(makeEmptySong());
  a.doc.editSong("set tempo", [](Song& s) { s.tempo = 120.0; });
  const ObjectId lead = a.doc.addChannel("Lead Synth", "gl.synth");
  const ObjectId bass = a.doc.addChannel("Sub Bass", "gl.synth");
  const ObjectId pat = a.doc.song().patterns.empty() ? a.doc.addPattern("Pattern 1") : a.doc.song().patterns[0].id;
  a.doc.setNotes(pat, lead, {Note(0, 96, 60, 100), Note(96, 96, 64, 96), Note(192, 96, 67, 104), Note(288, 96, 72, 110)},
                 "add melody notes");
  a.doc.addClip(pat, 0, 0, 384);
  history::saveCheckpoint(a.doc, "Verse Sketch", "2026-11-25T14:15:00Z");

  a.doc.editSong("set tempo", [](Song& s) { s.tempo = 128.0; });
  const ObjectId pad = a.doc.addChannel("Warm Pad", "gl.synth");
  a.doc.setNotes(pat, bass, {Note(0, 192, 36, 110), Note(192, 192, 43, 106)}, "add bass notes");
  a.doc.addClip(pat, 1, 384, 384);
  if (a.doc.song().mixer.size() > 1) {
    const ObjectId mx = a.doc.song().mixer[1].id;
    a.doc.routeChannel(lead, mx);
    a.doc.setSlotPlugin(mx, 0, "gl.reverb");
  }
  history::saveCheckpoint(a.doc, "Chorus Lift Mix", "2026-11-25T14:42:00Z");

  a.doc.setNotes(pat, pad, {Note(0, 384, 60, 82), Note(0, 384, 67, 80), Note(0, 384, 71, 78)}, "add pad chord notes");
  a.doc.addClip(pat, 2, 768, 384);
  a.showHistoryTimeline = true;
}

void draw(App& a) {
  UiState& st = uiState();
  if (!a.showHistoryTimeline) {
    st.wasShown = false;
    return;
  }
  const bool opened = !st.wasShown;
  st.wasShown = true;
  if (opened) ImGui::SetNextWindowFocus();
  ImGui::SetNextWindowSize(ImVec2(760, 560), ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSizeConstraints(ImVec2(480, 360), ImVec2(1400, 1000));
  ui::PlaceNextDialog(ImVec2(760, 560), ImGuiCond_FirstUseEver);

  const bool open = ImGui::Begin(ui::windowTitle("Project history timeline").c_str(), &a.showHistoryTimeline);
  if (!open) {
    ImGui::End();
    return;
  }

  const auto& P = pal();
  const UndoStack& h = a.doc.history();
  st.cache.prune(a.doc.song().historyCheckpoints);

  // --- Header toolbar: Save checkpoint + Undo / Redo + stats ---
  {
    if (ui::PrimaryButton(i18n::tr("Save checkpoint..."), 0, "Save a named snapshot of the current project")) {
      st.savingOpen = !st.savingOpen;
      if (st.savingOpen) {
        const size_t nextNum = a.doc.song().historyCheckpoints.size() + 1;
        std::snprintf(st.nameBuf, sizeof st.nameBuf, "Checkpoint %zu", nextNum);
        st.focusName = true;
      }
    }
    ImGui::SameLine(0, theme::kS3);
    ImGui::BeginDisabled(!h.canUndo());
    if (ui::TextButton(i18n::tr("Undo"), false, 68, "Undo the last step")) undoui::undo(a);
    ImGui::EndDisabled();
    ImGui::SameLine(0, theme::kS2);
    ImGui::BeginDisabled(!h.canRedo());
    if (ui::TextButton(i18n::tr("Redo"), false, 68, "Redo the next step")) undoui::redo(a);
    ImGui::EndDisabled();

    const size_t cpCount = a.doc.song().historyCheckpoints.size();
    char info[96];
    std::snprintf(info, sizeof info, i18n::tr("%zu edits · %zu checkpoints"), h.size(), cpCount);
    const float iw = ImGui::CalcTextSize(info).x;
    const float avail = ImGui::GetContentRegionAvail().x;
    if (avail > iw + 16.0f) {
      ImGui::SameLine(ImGui::GetCursorPosX() + avail - iw);
      ImGui::AlignTextToFramePadding();
      ImGui::TextColored(theme::vec(P.textDim), "%s", info);
    }
  }

  // Inline checkpoint name entry bar when saving.
  if (st.savingOpen) {
    ImGui::Dummy(ImVec2(0, theme::kS1));
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Checkpoint label"));
    ImGui::SameLine(0, theme::kS2);
    const float inpW = std::max(160.0f, ImGui::GetContentRegionAvail().x - 166.0f);
    ImGui::SetNextItemWidth(inpW);
    if (st.focusName) {
      ImGui::SetKeyboardFocusHere();
      st.focusName = false;
    }
    const bool enter = ImGui::InputText("##cpname", st.nameBuf, sizeof st.nameBuf, ImGuiInputTextFlags_EnterReturnsTrue);
    ui::FocusRing();
    ImGui::SameLine(0, theme::kS2);
    const bool doSave = ui::PrimaryButton(i18n::tr("Save"), 72) || enter;
    ImGui::SameLine(0, theme::kS2);
    if (ui::TextButton(i18n::tr("Cancel"), false, 72)) st.savingOpen = false;
    if (doSave) {
      std::string lbl = st.nameBuf;
      if (lbl.empty()) lbl = "Checkpoint";
      history::saveCheckpoint(a.doc, lbl);
      a.notify("Saved checkpoint: " + lbl);
      st.savingOpen = false;
    }
  }

  ImGui::Dummy(ImVec2(0, theme::kS2));

  // --- Horizontal visual scrubber bar ---
  drawScrubberBar(a, ImGui::GetContentRegionAvail().x);
  ImGui::Dummy(ImVec2(0, theme::kS2));

  // --- Filter chips ---
  {
    static const history::Domain kFilters[] = {
        history::Domain::All,   history::Domain::Checkpoints, history::Domain::Notes,
        history::Domain::Clips, history::Domain::Mixer,       history::Domain::Plugins,
    };
    for (size_t i = 0; i < sizeof(kFilters) / sizeof(kFilters[0]); ++i) {
      if (i > 0) ImGui::SameLine(0, theme::kS2);
      const history::Domain d = kFilters[i];
      const bool sel = st.filter == d;
      if (ui::TextButton(i18n::tr(history::domainName(d)), sel, 0)) st.filter = d;
    }
  }

  ImGui::Dummy(ImVec2(0, theme::kS2));
  ImGui::Separator();
  ImGui::Dummy(ImVec2(0, theme::kS2));

  // --- Main scrollable timeline body ---
  ImGui::BeginChild("##timeline_body", ImVec2(0, 0), 0);
  const float bodyW = ImGui::GetContentRegionAvail().x;
  const auto& cps = a.doc.song().historyCheckpoints;

  std::string restoreId, deleteId;
  if (st.filter == history::Domain::All || st.filter == history::Domain::Checkpoints) {
    ui::Label(i18n::tr("SAVED CHECKPOINTS"));
    if (cps.empty()) {
      ImGui::TextColored(theme::vec(P.textFaint), "%s",
                         i18n::tr("No saved checkpoints yet. Click \"Save checkpoint...\" to mark a milestone."));
      ImGui::Dummy(ImVec2(0, theme::kS2));
    } else {
      for (size_t i = cps.size(); i > 0; --i) {
        drawCheckpointCard(a, cps[i - 1], i - 1, bodyW, st, restoreId, deleteId);
      }
    }
  }

  if (st.filter != history::Domain::Checkpoints) {
    if (st.filter == history::Domain::All) ImGui::Dummy(ImVec2(0, theme::kS1));
    ui::Label(i18n::tr("SESSION EDIT HISTORY"));
    const auto entries = history::buildSessionTimeline(a.doc, st.filter);
    int editRows = 0;
    const float rowH = ImGui::GetFontSize() + 12.0f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (const auto& e : entries) {
      if (e.isCheckpoint) continue;
      ++editRows;
      const ImVec2 q = ImGui::GetCursorScreenPos();
      const float w = ImGui::GetContentRegionAvail().x;
      if (e.current) {
        dl->AddRectFilled(q, ImVec2(q.x + w, q.y + rowH), theme::withAlpha(P.accent, 0.22f), theme::kRadiusSm);
      } else if (editRows % 2 == 0) {
        dl->AddRectFilled(q, ImVec2(q.x + w, q.y + rowH), theme::withAlpha(P.text, 0.03f), theme::kRadiusSm);
      }
      ImGui::PushID(static_cast<int>(e.undoIndex) + 10000);
      const bool clicked = ImGui::Selectable("##step", e.current, 0, ImVec2(w, rowH));
      ImGui::PopID();

      const float cy = std::round(q.y + rowH * 0.5f);
      const float ty = std::round(q.y + (rowH - ImGui::GetFontSize()) * 0.5f);
      // Current indicator dot.
      if (e.current) {
        dl->AddCircleFilled(ImVec2(q.x + 10.0f, cy), 3.5f, P.hot, 12);
      }
      // Step number.
      char idxBuf[16];
      std::snprintf(idxBuf, sizeof idxBuf, "#%zu", e.undoIndex);
      dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(q.x + 20.0f, ty + 1.0f),
                  e.applied ? P.textDim : P.textFaint, idxBuf);

      // Domain pill.
      const char* domTxt = i18n::tr(history::domainName(e.domain));
      const float pillX = q.x + 62.0f;
      const float pillW = 72.0f;
      const ImU32 dCol = domainColor(e.domain, P);
      dl->AddRectFilled(ImVec2(pillX, q.y + 3.0f), ImVec2(pillX + pillW, q.y + rowH - 3.0f),
                        theme::withAlpha(dCol, e.applied ? 0.18f : 0.08f), theme::kRadiusSm);
      const float dtw = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, domTxt).x;
      dl->AddText(a.fontMono, theme::kFontLabel,
                  ImVec2(std::round(pillX + (pillW - dtw) * 0.5f), ty + 1.0f),
                  e.applied ? dCol : P.textFaint, domTxt);

      // Timestamp on the right.
      const float tsw = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, e.timestamp.c_str()).x;
      const float tsX = q.x + w - tsw - 10.0f;
      dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(tsX, ty + 1.0f), P.textFaint, e.timestamp.c_str());

      // Edit label between pill and timestamp.
      const float lblX = pillX + pillW + 12.0f;
      const float lblMaxW = std::max(40.0f, tsX - lblX - 10.0f);
      const ImU32 txtCol = e.current ? P.text : e.applied ? P.text : P.textFaint;
      theme::textEllipsis(dl, ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(lblX, ty), lblMaxW, txtCol,
                          i18n::tr(e.label.c_str()));

      if (clicked) a.doc.jumpTo(e.undoIndex);
    }
    if (editRows == 0) {
      ImGui::TextColored(theme::vec(P.textFaint), "%s", i18n::tr("No edits matching this filter."));
    }
  }
  ImGui::EndChild();

  if (!restoreId.empty()) {
    std::string err;
    a.backupBeforeRiskyEdit();  // K-472 V0: the checkpoint replaces the song
    if (history::restoreCheckpoint(a.doc, restoreId, &err)) {
      a.notify("Checkpoint restored");
    } else {
      a.notify("Could not restore checkpoint: " + err, true);
    }
  } else if (!deleteId.empty()) {
    if (history::deleteCheckpoint(a.doc, deleteId)) {
      a.notify("Checkpoint deleted");
    }
  }

  ImGui::End();
}

}  // namespace gl::historyui
