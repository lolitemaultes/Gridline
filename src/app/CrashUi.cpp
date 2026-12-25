// Gridline: the crash pop-up and the project's recovery copies (see core/Crash.h).
#include "CrashUi.h"
#include "RecordSpillUi.h"
#include "../core/RecordSpill.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <thread>
#include <utility>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../collab/Controller.h"
#include "../core/I18n.h"
#include "../core/Log.h"
#include "../core/Platform.h"
#include "../core/Project.h"
#include "../core/RemoteFs.h"
#include "../host/PluginHealth.h"
#include "App.h"
#include "CollabUi.h"
#include "DialogLayout.h"
#include "Keys.h"
#include "Theme.h"
#include "PluginSafetyUi.h"
#include "SessionViewUi.h"
#include "../core/AgeText.h"
#include "../core/TextWrap.h"
#include "../core/LiveCopyPace.h"
#include "UndoUi.h"
#include "VersionsUi.h"
#include "Widgets.h"

namespace fs = std::filesystem;

namespace gl::crashui {

using i18n::tr;
using theme::pal;

namespace {

constexpr float kWidth = 640.0f;
constexpr float kCodeHeight = 206.0f;
constexpr float kButtonGap = 8.0f;
constexpr const char* kNote = i18n::N_("Gridline sends nothing anywhere. The code holds no file paths and no project names: share it where you choose, for example in a GitHub issue.");

// ---- what the pop-up says ----
struct Content {
  std::string title, lead, work, code, id, folder;
  // K-472 V3: the other crashed sessions that have a recovery copy, one line each, with their own Recover
  // (drawBody returns kOtherBase + i for the i-th).
  std::vector<std::string> others;
  const char* buttons[4] = {nullptr, nullptr, nullptr, nullptr};  // first is the suggested one
  int dangerButton = -1;
};

std::string fieldOf(const std::string& text, const char* key) {
  const std::string k = std::string("\n") + key + ": ";
  const size_t p = text.find(k);
  if (p == std::string::npos) return {};
  const size_t b = p + k.size();
  return text.substr(b, text.find('\n', b) - b);
}

std::string formatTr(const char* fmt, const std::string& a) {
  const char* f = tr(fmt);
  char buf[512];
  std::snprintf(buf, sizeof buf, f, a.c_str());
  return buf;
}

// (ageText: core/AgeText.h, K-538: "1 minute", not "1 minutes")

// The honest state of the user's work after this report.
std::string workLine(const crash::PendingReport& r) {
  if (r.kind == "graphics" && r.recoveryRescued)
    return tr("A copy of your project was saved when this happened, with every change. Nothing was damaged: open it to carry on.");
  if (r.recoveryRescued)
    return tr("A copy of your project was saved at the moment this happened. Memory may already have been damaged by then, so check the copy before you save over the original.");
  if (!r.recoveryFile.empty() && r.recoverySaved > 0)
    return formatTr("The last recovery copy of your project is from %s before this happened. Changes made after that are lost.",
                    ageText(std::max<int64_t>(r.crashTime - r.recoverySaved, 1)));
  if (fieldOf(r.text, "unsaved work") == "yes")
    return tr("No recovery copy could be saved, so changes since your last save are lost. Automatic backups may have an older state: see Settings, Backup.");
  return tr("There were no unsaved changes, so nothing was lost.");
}

// K-472 V3 (plan issue 3): the session had a shared project open. It is not recovered from a copy: its folder keeps every
// change this computer made, sent or not, so reopening it is the recovery.
bool sharedCrash(const crash::PendingReport& r) { return r.collab && !r.originalProject.empty(); }

std::string sharedName(const std::string& projectFile) {
  const std::string name = fs::u8path(projectFile).parent_path().filename().u8string();
  return name.empty() ? std::string(tr("(shared project)")) : name;
}
std::string sharedWork(const std::string& projectFile) {
  return formatTr("Your shared project %s is safe: everything sent to it is in its shared history. Reopen it to go on.", sharedName(projectFile)) + " " +
         tr("Changes the others don't have yet are kept on this computer and sent when you are connected again.");
}

// "%1 ... %2": the translated sentence with its parts.
std::string subst(const char* fmt, const std::string& a, const std::string& b = {}, const std::string& c = {}) {
  std::string out;
  for (const char* p = fmt; *p; ++p) {
    if (p[0] == '%' && p[1] >= '1' && p[1] <= '3') {
      out += p[1] == '1' ? a : p[1] == '2' ? b : c;
      ++p;
    } else {
      out += *p;
    }
  }
  return out;
}

std::string memoryText(double mb) {
  char buf[32];
  if (mb >= 1024.0) std::snprintf(buf, sizeof buf, "%.1f GB", mb / 1024.0);
  else std::snprintf(buf, sizeof buf, "%.0f MB", mb);
  return buf;
}

std::string lengthText(double seconds) {
  char buf[32];
  if (seconds < 120.0) std::snprintf(buf, sizeof buf, tr("%d s"), static_cast<int>(std::lround(std::max(1.0, seconds))));
  else std::snprintf(buf, sizeof buf, tr("%d min"), static_cast<int>(std::lround(seconds / 60.0)));
  return buf;
}

// K-495: a session that ended without a report. What it was doing (an export) and how much memory it
// had say more than "it ended": a process killed by the system for want of memory leaves no report.
std::string endedLead(const crash::PendingReport& r) {
  const crash::EndContext c = crash::readEndContext(r.text);
  const bool oom = c.likelyOutOfMemory();
  std::string lead;
  if (c.stage != crash::Stage::None) {
    const bool writing = c.stage == crash::Stage::ExportWrite;
    const std::string file = c.file.empty() ? std::string() : " (" + c.file + ")";
    if (c.audioSeconds > 0)
      lead = subst(writing ? tr("Gridline was writing the file of a %1 export%2 when it stopped.") : tr("Gridline was rendering a %1 export%2 when it stopped."),
                   lengthText(c.audioSeconds), file);
    else
      lead = subst(writing ? tr("Gridline was writing the file of an export%1 when it stopped.") : tr("Gridline was rendering an export%1 when it stopped."), file);
    lead += " ";
  }
  if (c.kernel == "out of memory") {
    lead += tr("The system ended it because the computer ran out of memory.");
  } else if (oom) {
    lead += lead.empty() ? tr("Gridline ended without saying why. It most likely ran out of memory.") : tr("It most likely ran out of memory.");
  } else if (!lead.empty()) {
    lead += tr("It may have run out of memory, or it was closed from outside.");
  } else {
    lead = tr("Gridline ended without saying why. It may have been closed from outside, or the computer may have run out of memory.");
  }
  if (c.peakMb > 0 && c.totalMb > 0)
    lead += " " + subst(tr("It was using %1 of the computer's %2 of memory."), memoryText(c.peakMb), memoryText(c.totalMb));
  if (oom)
    lead += " " + std::string(tr("Closing other programs first, or exporting in shorter parts or at a lower sample rate, may help."));
  return lead;
}

std::string leadForKind(const crash::PendingReport& r);
// K-473: the lead names the plugin Gridline was inside, when the report says so.
std::string leadFor(const crash::PendingReport& r) {
  std::string lead = leadForKind(r);
  if (r.kind != "ended" && r.kind != "graphics") {
    const std::string who = host::health::blameSentence(r.text);
    if (!who.empty()) lead += " " + who;
  }
  return lead;
}

std::string leadForKind(const crash::PendingReport& r) {
  if (r.kind == "freeze")
    return tr("The interface has not answered for a while. It may still be working on something long: if it comes back, this window closes by itself.");
  if (r.kind == "ended") return endedLead(r);  // K-495
  if (r.kind == "graphics")
    return tr("The graphics driver stopped working and did not come back for Gridline, so it had to close. A driver update or a driver timeout can do this. Restarting Gridline usually puts it right; if not, restart the computer.");
  return tr("Gridline hit a serious error and had to close. After a fault like this its memory can no longer be trusted, so it cannot safely keep running.");
}

std::string titleFor(const std::string& kind) {
  if (kind == "freeze") return tr("Gridline is not responding");
  if (kind == "ended") return tr("Gridline ended unexpectedly");
  if (kind == "graphics") return tr("Gridline lost the graphics driver");
  return tr("Gridline stopped after an error");
}

// ---- drawing ----
// One pop-up body. Returns the clicked button (0, 1, 2) or -1.
constexpr int kOtherBase = 100;
int gDevPick = -1;  // (dev) a button to press
float gBoxRoom = 0, gBoxWidest = 0;  // (dev "crashbox") the code box's room for text and its widest line, last drawn

int drawBody(const Content& c, ImFont* bold, ImFont* mono, double& copiedAt, float codeHeight, float width) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  // Title with the mark of something wrong.
  {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(p.x + 18, p.y));
    if (bold) ImGui::PushFont(bold, theme::kFontTitle);
    const float titleH = ImGui::GetTextLineHeight();
    dl->AddCircleFilled(ImVec2(p.x + 5, p.y + titleH * 0.5f), 4.5f, P.danger);
    ImGui::PushStyleColor(ImGuiCol_Text, P.text);
    ImGui::TextUnformatted(c.title.c_str());
    ImGui::PopStyleColor();
    if (bold) ImGui::PopFont();
  }
  ImGui::Dummy(ImVec2(0, 2));
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
  ImGui::PushStyleColor(ImGuiCol_Text, P.textDim);
  ImGui::TextUnformatted(c.lead.c_str());
  ImGui::PopStyleColor();
  ImGui::PopTextWrapPos();
  ImGui::Dummy(ImVec2(0, theme::kS1));
  // What became of the user's work: a card of its own.
  if (!c.work.empty()) {
    const float pad = theme::kS3;
    const float textW = width - 2 * pad;
    const float textH = ImGui::CalcTextSize(c.work.c_str(), nullptr, false, textW).y;
    const ImVec2 a = ImGui::GetCursorScreenPos();
    const ImVec2 b(a.x + width, a.y + textH + 2 * pad);
    dl->AddRectFilled(a, b, P.surface800, theme::radius());
    dl->AddRect(a, b, P.line, theme::radius());
    dl->AddRectFilled(a, ImVec2(a.x + 3, b.y), P.accent, theme::radius(), ImDrawFlags_RoundCornersLeft);
    ImGui::SetCursorScreenPos(ImVec2(a.x + pad, a.y + pad));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + textW);
    ImGui::PushStyleColor(ImGuiCol_Text, P.text);
    ImGui::TextUnformatted(c.work.c_str());
    ImGui::PopStyleColor();
    ImGui::PopTextWrapPos();
    ImGui::SetCursorScreenPos(ImVec2(a.x, b.y));
    ImGui::Dummy(ImVec2(width, theme::kS1));
  }
  // K-472 V3: every other crashed session with a copy (more than one instance crashed, or an earlier crash not
  // recovered yet): one line each, its own Recover on the right.
  int otherHit = -1;
  if (!c.others.empty()) {
    if (bold) ImGui::PushFont(bold, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, P.textDim);
    ImGui::TextUnformatted(tr("Other sessions that crashed, with a recovery copy"));
    ImGui::PopStyleColor();
    if (bold) ImGui::PopFont();
    const float recoverW = ui::TextButtonWidth("Recover");
    for (size_t i = 0; i < c.others.size(); ++i) {
      ImGui::PushID(static_cast<int>(kOtherBase + i));
      const float rowX = ImGui::GetCursorPosX(), rowY = ImGui::GetCursorPosY();
      const float textW = width - recoverW - theme::kS3;
      const float textOff = (ImGui::GetFrameHeight() - ImGui::GetTextLineHeight()) * 0.5f;
      ImGui::SetCursorPosY(rowY + textOff);
      ImGui::PushTextWrapPos(rowX + textW);
      ImGui::PushStyleColor(ImGuiCol_Text, P.text);
      ImGui::TextUnformatted(c.others[i].c_str());
      ImGui::PopStyleColor();
      ImGui::PopTextWrapPos();
      const float textEnd = ImGui::GetCursorPosY();
      ImGui::SetCursorPos(ImVec2(rowX + width - recoverW, rowY));
      if (ui::TextButton("Recover", false, recoverW)) otherHit = kOtherBase + static_cast<int>(i);
      ImGui::SetCursorPos(ImVec2(rowX, std::max(textEnd, rowY + ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y)));
      ImGui::PopID();
    }
    ImGui::Dummy(ImVec2(width, theme::kS1));
  }
  // The code.
  {
    const float copyW = ui::TextButtonWidth("Copy code");
    const float rowY = ImGui::GetCursorPosY();
    const float rowX = ImGui::GetCursorPosX();
    const float textOff = (ImGui::GetFrameHeight() - ImGui::GetTextLineHeight()) * 0.5f;
    ImGui::SetCursorPosY(rowY + textOff);
    if (bold) ImGui::PushFont(bold, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, P.textDim);
    ImGui::TextUnformatted(tr("Crash code"));
    ImGui::PopStyleColor();
    if (bold) ImGui::PopFont();
    if (!c.id.empty()) {
      ImGui::SameLine(0, theme::kS2);
      if (mono) ImGui::PushFont(mono, 0.0f);
      ImGui::PushStyleColor(ImGuiCol_Text, P.textFaint);
      ImGui::TextUnformatted(c.id.c_str());
      ImGui::PopStyleColor();
      if (mono) ImGui::PopFont();
    }
    const bool justCopied = ImGui::GetTime() - copiedAt < 1.6;
    ImGui::SetCursorPos(ImVec2(rowX + width - copyW, rowY));
    if (ui::TextButton(justCopied ? "Copied" : "Copy code", justCopied, copyW)) {
      ImGui::SetClipboardText(c.code.c_str());
      copiedAt = ImGui::GetTime();
    }
    ImGui::SetCursorPosX(rowX);
    if (codeHeight <= 0) {  // fills the window: what comes after it is the note and the buttons
      const float note = ImGui::CalcTextSize(tr(kNote), nullptr, false, width).y;
      const float spacing = ImGui::GetStyle().ItemSpacing.y;
      codeHeight = std::max(90.0f, ImGui::GetContentRegionAvail().y - note - ImGui::GetFrameHeight() - theme::kS1 - 1 - 4 * spacing);
    }
    if (mono) ImGui::PushFont(mono, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, P.surface950);
    ImGui::PushStyleColor(ImGuiCol_Text, P.textDim);
    // Read only, and selectable: part of it can be copied by hand too. K-538: long lines wrap inside the box
    // (continuations indented) so nothing is cut at its right edge; Copy code still copies the code as it is.
    const ImGuiStyle& st = ImGui::GetStyle();
    const float inner = width - 2 * st.FramePadding.x - st.ScrollbarSize - 2;
    const float charW = std::max(1.0f, ImGui::CalcTextSize("M").x);
    const size_t cols = static_cast<size_t>(std::max(8.0f, std::floor(inner / charW)));
    static std::string shownFor, shown;
    static size_t shownCols = 0;
    if (shownCols != cols || shownFor != c.code) shownFor = c.code, shownCols = cols, shown = textwrap::wrapMono(c.code, cols);
    // A whole number of lines tall: the line at the box's foot is never cut through (the rest scrolls).
    const float lineH = ImGui::GetTextLineHeight();
    // (Text also draws into the bottom padding, so the box ends where the next line would begin.)
    const float boxH = std::floor(std::max(lineH, codeHeight - 2 * st.FramePadding.y) / lineH) * lineH + st.FramePadding.y;
    ImGui::InputTextMultiline("##crashcode", const_cast<char*>(shown.c_str()), shown.size() + 1, ImVec2(width, boxH), ImGuiInputTextFlags_ReadOnly);
    {  // (dev "crashbox": the widest line drawn against the room in the box)
      float widest = 0;
      size_t s0 = 0;
      while (s0 <= shown.size()) {
        size_t e = shown.find('\n', s0);
        if (e == std::string::npos) e = shown.size();
        widest = std::max(widest, ImGui::CalcTextSize(shown.c_str() + s0, shown.c_str() + e).x);
        if (e >= shown.size()) break;
        s0 = e + 1;
      }
      gBoxRoom = inner, gBoxWidest = widest;
    }
    ImGui::PopStyleColor(2);
    if (mono) ImGui::PopFont();
  }
  ImGui::Dummy(ImVec2(0, 1));
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
  ImGui::PushStyleColor(ImGuiCol_Text, P.textFaint);
  ImGui::TextUnformatted(tr(kNote));
  ImGui::PopStyleColor();
  ImGui::PopTextWrapPos();
  // Footer: the suggested action on the right.
  float total = 0;
  int count = 0;
  for (const char* b : c.buttons)
    if (b) {
      total += ui::TextButtonWidth(b);
      ++count;
    }
  total += kButtonGap * static_cast<float>(std::max(0, count - 1));
  ImGui::Dummy(ImVec2(0, theme::kS1));
  const float x0 = ImGui::GetCursorPosX() + width - total;
  ImGui::SetCursorPosX(x0);
  int clicked = -1;
  bool first = true;
  for (int i = count - 1; i >= 0; --i) {
    if (!first) ImGui::SameLine(0, kButtonGap);
    first = false;
    ImGui::PushID(i);
    const float w = ui::TextButtonWidth(c.buttons[i]);
    const bool hit = i == c.dangerButton ? ui::DangerButton(c.buttons[i], false, w) : (i == 0 ? ui::PrimaryButton(c.buttons[i], w) : ui::TextButton(c.buttons[i], false, w));
    if (hit) clicked = i;
    if (static const bool report = std::getenv("GRIDLINE_CRASH_DIALOG_REPORT") != nullptr; report) {  // K-475: tests see where it is and its state
      static std::map<int, std::string> last;
      const ImVec2 k = ImGui::GetIO().DisplayFramebufferScale, a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
      char line[160];
      std::snprintf(line, sizeof line, "CRASHDIALOG %d %.0f %.0f %.0f %.0f %s%s%s", i, a.x * k.x, a.y * k.y, b.x * k.x, b.y * k.y, ImGui::IsItemHovered() ? "h" : "",
                    ImGui::IsItemActive() ? "p" : "", ImGui::IsItemFocused() ? "f" : "");
      if (last[i] != line) std::fprintf(stderr, "%s\n", line), last[i] = line;
    }
    ImGui::PopID();
  }
  return clicked >= 0 ? clicked : otherHit;
}

// ---- the recovery copy ----
// K-472 V2: written by the versions worker (VersionsUi.h) from a copy of the song: 2 s after the last
// edit of a burst, at least every 5 s while edits go on, never mid-drag for more than 10 s, and never
// more than half a percent of the interface's time (the song copy is measured).
// (the pace: core/LiveCopyPace.h)
struct CopyState {
  std::atomic<bool> lastOk{false};
  uint64_t copiedRev = 0, seenRev = 0;
  bool haveCopy = false;
  bool wasDirty = false;
  double lastEdit = 0, burstStart = 0, notBefore = 0;
  std::string dir, sid;
  std::string localCopy;  // K-472 V2: the copy's path when the settings folder is on a network drive
  std::string recoveredSid;
  std::string recordingDir;  // K-472 V7: that session's spilled recording ("" none)
  int recordingTakes = 0;
  std::string recoveredOriginal;
  int64_t recoveredCrashAt = 0;  // K-472 V9: when the recovered session crashed (unix time; 0 unknown)
  std::string recoveredFile;  // K-472 V3: the copy opened (its time, when it has no sidecar)
  crash::PendingReport reopening;  // K-672: the shared project being reopened after a crash (path "" none)
  std::string instead;             // K-672: why the local copy opens in place of the shared project ("" it was asked for)
  std::string answered;            // K-672: the report of the shared project this start brings back: no pop-up about it
  std::string recoveredReport;  // K-592: its report: seen once the copy is open, not before
  bool recovering = false;
  App* app = nullptr;
  double testSeconds = 0;  // tests: seconds between copies
  // K-472 V3: the view sidecar. lastView: the last one captured on the interface (the fork rescue starts from it);
  // pendingView: a recovered one, applied once the recovered project's layout is on screen.
  sessionview::SessionView lastView;
  std::string lastViewKey;  // the last sidecar written, its time left out (the view alone is rewritten when it changes)
  double lastViewCheck = 0;
  std::thread viewWriter;  // a sidecar-only write (the view changed with no edit): one at a time
  std::atomic<bool> viewBusy{false};
  bool havePending = false;
  int pendingFrames = 0;
  sessionview::SessionView pendingView;
};
CopyState gCopy;

double monoNow() {
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

int64_t unixNow() {
  return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

// K-472 V3: a sidecar's text without its written time (what tells a changed view from the same one).
std::string viewKey(sessionview::SessionView v) {
  v.written = 0;
  return sessionview::toJson(v);
}

std::string copyPath() { return (fs::u8path(gCopy.dir) / (gCopy.sid + ".gridline")).u8string(); }  // K-121: the new name

// Where the periodic copy goes: beside the reports, or on this computer when the settings folder is on
// a network drive (user answer 2026-12-06); the meta's copy= line then names it.
std::string liveCopyPath() { return gCopy.localCopy.empty() ? copyPath() : gCopy.localCopy; }

void writeMeta(const std::string& original, int64_t saved, const std::string& copy = {}, bool shared = false) {
  // K-472 V0: replaced whole (a temp file and a rename), never left cut short.
  writeFileAtomic((fs::u8path(gCopy.dir) / (gCopy.sid + ".meta")).u8string(),
                  "original=" + original + "\nsaved=" + std::to_string(saved) + "\n" + (copy.empty() ? std::string() : "copy=" + copy + "\n") +
                      (shared ? "collab=1\n" : ""));  // K-472 V3: a shared project (reopened after a crash, not recovered)
}

// Forked child after a crash, a copy of this process's memory: the song as it was.
bool rescueSave(const char* path) {
  App* a = gCopy.app;
  if (!a) return false;
  if (!gl::saveProject(path, a->doc.song(), nullptr)) return false;
  Song check;  // what cannot be read back is no copy at all
  if (!gl::loadProject(path, check, nullptr)) return false;
  // K-472 V3: the view sidecar from the same memory copy (no Dear ImGui here: those parts come from the last
  // capture), with the same rules as the copy: written, read back, then renamed into place.
  if (!gCopy.dir.empty() && !gCopy.sid.empty())
    sessionview::writeChecked(sessionview::sidecarPath(gCopy.dir, gCopy.sid), sessionviewui::capture(*a, unixNow(), &gCopy.lastView, true));
  return true;
}


// ---- pop-ups in the app ----
struct Shown {
  bool active = false;
  bool recoverable = false;  // the app keeps running
  Content content;
  crash::PendingReport report;
  std::vector<crash::PendingReport> others;  // K-472 V3: the other crashed sessions with a copy (Content::others)
  double copiedAt = -100;
  float fullHeight = 0;  // the pop-up's height with the whole code panel (kCodeHeight), once measured
};
Shown gShown;
std::vector<crash::PendingReport> gPending;
constexpr const char* kPopup = "##crashreport";

void showPending() {
  if (gShown.active || gPending.empty()) return;
  crash::PendingReport r = std::move(gPending.back());
  gPending.pop_back();
  const std::string shown = crash::shownId(r.id, r.incidentTime);  // the bug's id and when this incident happened
  std::fprintf(stderr, "crash report shown: %s %s\n", r.kind.c_str(), shown.c_str());
  Shown s;
  s.active = true;
  s.report = r;
  s.content.title = titleFor(r.kind == "freeze" ? "crash" : r.kind);
  if (r.kind == "freeze") s.content.lead = tr("The interface stopped answering last time, and Gridline did not come back from it.");
  else if (r.kind == "ended") s.content.lead = leadFor(r);
  else s.content.lead = leadFor(r);
  std::fprintf(stderr, "crash report lead: %s\n", s.content.lead.c_str());  // (tests read it)
  s.content.work = workLine(r);
  s.content.code = r.text;
  s.content.id = shown;
  if (sharedCrash(r)) {
    s.content.work = sharedWork(r.originalProject);
    s.content.buttons[0] = "Reopen shared project";
    if (!r.recoveryFile.empty()) {
      s.content.buttons[1] = "Open my last local copy";
      s.content.buttons[2] = "Not now";
    } else {
      s.content.buttons[1] = "Not now";
    }
    std::fprintf(stderr, "crash report shared project: %s, local copy %s\n", r.originalProject.c_str(), r.recoveryFile.empty() ? "no" : "yes");
  } else if (!r.recoveryFile.empty()) {
    s.content.buttons[0] = "Recover project";
    s.content.buttons[1] = "Not now";
    // K-472 V3: every other crashed session with a copy is listed too, newest first.
    for (auto it = gPending.rbegin(); it != gPending.rend(); ++it)
      if (!it->recoveryFile.empty() && !it->collab) {  // (a shared project's crash has a pop-up of its own)
        const std::string name = it->originalProject.empty() ? std::string(tr("Untitled project"))
                                                             : fs::u8path(it->originalProject).filename().u8string();
        const std::string copy = it->recoveryRescued ? std::string(tr("saved at the crash"))
                                                     : formatTr("copy from %s", crash::incidentLabel(it->recoverySaved));
        s.others.push_back(*it);
        s.content.others.push_back(name + "  \xC2\xB7  " + formatTr("crashed %s", crash::incidentLabel(it->incidentTime)) + ", " + copy);
      }
    if (!s.others.empty() && !s.content.work.empty()) {  // several: this card says which project it is about
      const std::string name = r.originalProject.empty() ? std::string(tr("Untitled project")) : fs::u8path(r.originalProject).filename().u8string();
      s.content.work = name + ": " + s.content.work;
    }
    std::fprintf(stderr, "crash report sessions: %zu with a copy\n", 1 + s.others.size());  // (tests read it)
  } else {
    s.content.buttons[0] = "Close";
  }
  gShown = std::move(s);
}

void showRecoverable(const crash::Recoverable& r) {
  Shown s;
  s.active = true;
  s.recoverable = true;
  s.content.title = tr("Something went wrong");
  s.content.lead = formatTr("%s failed with an internal error. Gridline kept running and your project is still open. If anything looks wrong, save a copy under a new name.",
                            r.where.empty() ? std::string(tr("An operation")) : std::string(tr(r.where.c_str())));
  s.content.code = r.code;
  s.content.id = crash::shownId(r.id, static_cast<int64_t>(std::time(nullptr)));  // (it happened just now)
  s.content.buttons[0] = "Continue";
  gShown = std::move(s);
}

}  // namespace

namespace {
// K-672: the crash whose shared project comes back in this start gets no pop-up in it.
void dropAnswered() {
  const std::string& path = gCopy.answered;
  if (path.empty()) return;
  gPending.erase(std::remove_if(gPending.begin(), gPending.end(), [&](const crash::PendingReport& p) { return p.path == path; }), gPending.end());
}
void openLocalCopy(App& a, const crash::PendingReport& r);

// The shared project cannot come back here: its last local copy, and a sentence that says what it is.
void localInstead(App& a, const crash::PendingReport& r, const char* withCopy, const char* without) {
  std::fprintf(stderr, "crash report shared project not found: %s\n", r.originalProject.c_str());  // (tests read it)
  if (!r.recoveryFile.empty()) {  // (the card that comes with the loaded copy says it: a message now would be gone by then)
    gCopy.instead = formatTr(withCopy, sharedName(r.originalProject));
    openLocalCopy(a, r);
    return;
  }
  crash::markSeen(r.path);
  a.notify(formatTr(without, sharedName(r.originalProject)), true);
}

// K-472 V3, K-672: the shared project itself, with its session: the same folder, never a second copy beside it. The
// report counts as answered once the session is open (sharedReopened); until then the next start offers it again.
void reopenShared(App& a, const crash::PendingReport& r) {
  gCopy.answered = r.path;
  dropAnswered();
  if (collabui::projectFileIn(fs::u8path(r.originalProject).parent_path().u8string()).empty()) {
    localInstead(a, r, i18n::N_("The folder of your shared project %s was not found. This is your last local copy; it is not connected to the shared project."),
                 i18n::N_("The folder of your shared project %s was not found, and there is no local copy of it."));
    return;
  }
  crash::crumb("reopen shared project");
  gCopy.reopening = r;
  if (!a.openProject(r.originalProject)) gCopy.reopening = {};  // (an update or a name is needed first: it says so itself)
}
}  // namespace

void sharedReopened(App& a, bool opened) {
  if (gCopy.reopening.path.empty()) return;
  const crash::PendingReport r = std::move(gCopy.reopening);
  gCopy.reopening = {};
  if (opened) crash::markSeen(r.path);
  else if (a.collab && a.collab->duplicateOf().empty())  // (a question about two folders is up otherwise: the report waits)
    localInstead(a, r, i18n::N_("Your shared project %s could not be opened. This is your last local copy; it is not connected to the shared project."),
                 i18n::N_("Your shared project %s could not be opened, and there is no local copy of it."));
}

// ---- the app's side ----
void startup(App& a) {
  gCopy.app = &a;
  if (!crash::installed() || a.embedded) return;
  gCopy.dir = crash::recoveryDir(a.configDir());
  gCopy.sid = crash::sessionId();
  if (!std::getenv("GRIDLINE_CRASH_TEST_NO_RESCUE")) crash::setRescue(rescueSave);
  if (const char* t = std::getenv("GRIDLINE_CRASH_TEST_COPY_SECONDS")) gCopy.testSeconds = std::atof(t);
  if (remotefs::isRemote(gCopy.dir))
    gCopy.localCopy = (fs::u8path(platform::cacheRoot()) / "gridline" / "recovery" / fs::u8path(gCopy.sid + ".gridline")).u8string();
  // Oldest first in the list; shown newest first (one after the other).
  gPending = crash::collectPending(a.configDir());
  dropAnswered();
  // A pile of old ones: the newest three are enough to look at. K-472 V3: never one with a recovery copy (every
  // crashed session with a copy is offered until it is recovered).
  {
    size_t withoutCopy = 0;
    for (const crash::PendingReport& r : gPending) withoutCopy += r.recoveryFile.empty() ? 1 : 0;
    std::vector<crash::PendingReport> kept;
    for (crash::PendingReport& r : gPending) {
      if (r.recoveryFile.empty() && withoutCopy > 3) {
        crash::markSeen(r.path);
        --withoutCopy;
        continue;
      }
      kept.push_back(std::move(r));
    }
    gPending = std::move(kept);
  }
  pluginsafetyui::startup(a);  // K-473: which plugin a report names; moved to its own process, or asked
  crash::sweep(a.configDir());
  recspillui::refreshPending(a);  // K-472 V7 follow-up: recordings kept from earlier sessions (Record menu, File > Versions)
}

void frame(App& a) {
  if (gCopy.havePending && ++gCopy.pendingFrames >= 3) {  // K-472 V3: the recovered view, once its layout is built
    gCopy.havePending = false;
    sessionviewui::apply(a, gCopy.pendingView);
    // The crashed session's edit list, under "Before the crash"; a step a version kept before the crash (its meta's
    // undo position, written between the first step and the crash) can be restored.
    // V9: up to the crash, not the copy's time (a version kept after the last edit is not followed by a new copy).
    std::vector<sessionview::KeptVersion> kept;
    for (const versions::Version& v : versionsui::list(a))  // oldest first: a later one wins
      if (v.good && v.reason != versions::kRecovered) kept.push_back({v.id, v.time, v.undoPos});
    const std::vector<std::string> covers = sessionview::coveredSteps(gCopy.pendingView.steps, gCopy.pendingView.written, gCopy.recoveredCrashAt, kept);
    std::vector<undoui::CrashStep> steps;
    for (size_t i = 0; i < gCopy.pendingView.steps.size(); ++i)
      steps.push_back({gCopy.pendingView.steps[i].label, gCopy.pendingView.steps[i].time, covers[i]});
    undoui::setBeforeCrash(std::move(steps), gCopy.pendingView.undoPos, gCopy.pendingView.written);
    std::fprintf(stderr, "recovered view applied: layout %s, %zu windows, %zu steps, %zu clips selected\n", gCopy.pendingView.layout.c_str(),
                 gCopy.pendingView.windows.size(), gCopy.pendingView.steps.size(), a.playlist.selected.size());  // (tests read it)
  }
  if (gCopy.dir.empty()) return;
  // K-472 V3: a shared project is marked saved every frame (its op log keeps it). Its copy is kept all the same, as
  // the local fallback the crash pop-up offers when the log cannot be reopened ("Open my last local copy").
  const bool shared = collabui::active(a);
  // K-472 V7: a recording in progress is unsaved work too: the copy its "Recover recording" goes with is kept.
  const bool dirty = a.doc.modified() || shared || recspillui::active();
  crash::setUnsavedWork(a.doc.modified());
  const double now = monoNow();
  if (!dirty) {
    if (gCopy.haveCopy && !versionsui::liveBusy() && !gCopy.viewBusy.load()) {
      if (gCopy.viewWriter.joinable()) gCopy.viewWriter.join();  // (finished: it never comes back after the discard)
      crash::discardRecovery(a.configDir(), gCopy.sid);
      if (!gCopy.localCopy.empty()) std::remove(gCopy.localCopy.c_str());
      gCopy.haveCopy = false;
    }
    // K-592: the recovered project was saved: its old copy has served. Not while it is still loading: until the
    // swap the open project is another, saved one, and the copy is all there is of the crashed work.
    if (!gCopy.recoveredSid.empty() && !gCopy.recovering) {
      crash::discardRecovery(a.configDir(), gCopy.recoveredSid);
      gCopy.recoveredSid.clear();
    }
    gCopy.wasDirty = false;
    return;
  }
  const uint64_t rev = a.doc.revision();
  if (!gCopy.wasDirty) {  // the first change: where this project belongs, for a rescue before the first copy
    gCopy.wasDirty = true;
    gCopy.copiedRev = rev - 1;
    gCopy.seenRev = rev - 1;
    gCopy.burstStart = 0;
    writeMeta(!a.projectPath.empty() ? a.projectPath : a.openedFrom, 0, {}, shared);
  }
  if (rev != gCopy.seenRev) {  // an edit: the burst goes on
    gCopy.seenRev = rev;
    gCopy.lastEdit = now;
    if (gCopy.burstStart == 0) gCopy.burstStart = now;
  }
  // K-472 V3: the view moved with no edit (the playhead, a selection, a scroll): the sidecar alone is written
  // again, at the copies' pace, off the interface thread (the written time aside, only when something differs).
  if (rev == gCopy.copiedRev && gCopy.haveCopy && !gCopy.viewBusy.load() &&
      now - gCopy.lastViewCheck >= (gCopy.testSeconds > 0 ? gCopy.testSeconds : livecopy::Pace{}.most)) {
    gCopy.lastViewCheck = now;
    const sessionview::SessionView v = sessionviewui::capture(a, unixNow());
    if (std::string key = viewKey(v); key != gCopy.lastViewKey) {
      gCopy.lastView = v;
      gCopy.lastViewKey = std::move(key);
      if (gCopy.viewWriter.joinable()) gCopy.viewWriter.join();
      gCopy.viewBusy.store(true);
      gCopy.viewWriter = std::thread([path = sessionview::sidecarPath(gCopy.dir, gCopy.sid), v] {
        sessionview::writeChecked(path, v);
        gCopy.viewBusy.store(false);
      });
    }
  }
  if (rev == gCopy.copiedRev || versionsui::liveBusy()) return;
  // The pace (core/LiveCopyPace.h): quiet after a burst, at most every 5 s during one, not mid-gesture, cost-guarded.
  livecopy::Pace pace;
  if (gCopy.testSeconds > 0) pace.quiet = pace.most = gCopy.testSeconds;
  const livecopy::Burst burst{gCopy.lastEdit, gCopy.burstStart, gCopy.notBefore};
  if (!livecopy::due(pace, burst, now, ImGui::GetCurrentContext() && ImGui::IsAnyItemActive())) return;
  const double t0 = monoNow();
  const std::string original = !a.projectPath.empty() ? a.projectPath : a.openedFrom, local = gCopy.localCopy;
  // K-472 V3: the view sidecar, captured here (small: names, ids, scroll, the edit list) and written on the
  // worker in the same pass, after the copy it goes with.
  gCopy.lastView = sessionviewui::capture(a, unixNow());
  gCopy.lastViewKey = viewKey(gCopy.lastView);
  gCopy.lastViewCheck = now;
  const std::string sidecar = sessionview::sidecarPath(gCopy.dir, gCopy.sid);
  // The interface only copies the song; the text and the checked, synced write happen on the worker. A
  // full disk or a failing drive never replaces the last good copy with a cut-short one.
  const bool posted = versionsui::postLive(a, liveCopyPath(), [original, local, sidecar, shared, view = gCopy.lastView](bool ok) {
    gCopy.lastOk.store(ok);
    if (ok) {
      writeMeta(original, unixNow(), local, shared);
      sessionview::writeChecked(sidecar, view);
    }
  });
  if (!posted) return;
  gCopy.notBefore = livecopy::nextAllowed(pace, now, monoNow() - t0);  // at most half a percent of the interface's time
  gCopy.copiedRev = rev;
  gCopy.burstStart = 0;
  gCopy.haveCopy = true;
}

void shutdown(App& a) {
  crash::setRescue(nullptr);
  if (gCopy.viewWriter.joinable()) gCopy.viewWriter.join();  // K-472 V3: a sidecar write under way
  versionsui::drain(5000);
  // Unsaved work on a clean end: the user answered the "save changes?" question; the copy goes too.
  if (!gCopy.dir.empty()) {
    crash::discardRecovery(a.configDir(), gCopy.sid);
    if (!gCopy.localCopy.empty()) std::remove(gCopy.localCopy.c_str());
  }
}

void recoverFrom(App& a, const std::string& reportPath) {
  const crash::PendingReport r = crash::readReport(a.configDir(), reportPath);
  if (sharedCrash(r)) {
    reopenShared(a, r);
    return;
  }
  if (r.recoveryFile.empty()) {
    crash::markSeen(reportPath);
    a.notify("There is no recovery copy for this report", true);
    return;
  }
  gCopy.recoveredSid = r.sessionId;
  gCopy.recoveredOriginal = r.originalProject;
  gCopy.recoveredFile = r.recoveryFile;
  gCopy.recoveredReport = r.path;
  gCopy.recoveredCrashAt = r.incidentTime;  // (the report's time line, else its file time)
  gCopy.recordingDir = r.recordingDir;
  gCopy.recordingTakes = r.recordingTakes;
  gCopy.recovering = true;
  crash::crumb("recover project");
  if (!a.openProject(r.recoveryFile)) recoveryNotOpened(r.recoveryFile);
}

bool isRecovering() { return gCopy.recovering; }

void recoveryNotOpened(const std::string& file) {
  if (file == gCopy.reopening.originalProject) gCopy.reopening = {};  // K-672: unanswered, so the next start offers it again
  if (!gCopy.recovering || file != gCopy.recoveredFile) return;  // (another project's load)
  gCopy.instead.clear();
  gCopy.recovering = false;
  gCopy.recoveredSid.clear();  // (nothing of it is deleted: the report is unseen, so the next start offers it again)
  gCopy.recoveredOriginal.clear();
  gCopy.recoveredFile.clear();
  gCopy.recoveredReport.clear();
  gCopy.recordingDir.clear();
  gCopy.recordingTakes = 0;
}

namespace {
std::string clockOf(int64_t utc) {
  const std::time_t t = static_cast<std::time_t>(utc);
  std::tm tm{};
#ifdef _WIN32
  localtime_s(&tm, &t);
#else
  localtime_r(&t, &tm);
#endif
  char buf[16];
  std::strftime(buf, sizeof buf, "%H:%M:%S", &tm);
  return buf;
}
std::string hhmmOf(int64_t utc) { return clockOf(utc).substr(0, 5); }

// K-472 V3: "Compare with the saved file": what differs between the recovered project and the file it came from,
// in a few lines (the recovered state is kept as a version, so nothing is lost by looking).
std::string compareSummary(const Song& now, const Song& saved) {
  auto notes = [](const Song& s) {
    size_t n = 0;
    for (const Pattern& p : s.patterns)
      for (const auto& [ch, v] : p.notes) n += v.size();
    return n;
  };
  auto steps = [](const Song& s) {
    size_t n = 0;
    for (const Pattern& p : s.patterns)
      for (const auto& [ch, v] : p.steps)
        for (uint8_t x : v) n += x ? 1 : 0;
    return n;
  };
  auto effects = [](const Song& s) {
    size_t n = 0;
    for (const MixerTrack& m : s.mixer)
      for (const EffectSlot& e : m.slots) n += e.plugin.type.empty() ? 0 : 1;
    return n;
  };
  std::string out;
  auto line = [&](const char* what, double a, double b, const char* fmt) {
    if (a == b) return;
    char buf[160];
    std::snprintf(buf, sizeof buf, fmt, a, b);
    out += std::string(i18n::tr(what)) + ": " + buf + "\n";
  };
  line("Tempo", now.tempo, saved.tempo, "%.3g (saved: %.3g)");
  line("Channels", static_cast<double>(now.channels.size()), static_cast<double>(saved.channels.size()), "%.0f (saved: %.0f)");
  line("Patterns", static_cast<double>(now.patterns.size()), static_cast<double>(saved.patterns.size()), "%.0f (saved: %.0f)");
  line("Playlist clips", static_cast<double>(now.playlist.size()), static_cast<double>(saved.playlist.size()), "%.0f (saved: %.0f)");
  line(C_("musical notes", "Notes"), static_cast<double>(notes(now)), static_cast<double>(notes(saved)), "%.0f (saved: %.0f)");
  line("Steps on", static_cast<double>(steps(now)), static_cast<double>(steps(saved)), "%.0f (saved: %.0f)");
  line("Mixer effects", static_cast<double>(effects(now)), static_cast<double>(effects(saved)), "%.0f (saved: %.0f)");
  return out;
}

// The recovery's card: from when, which plugins come back with an older state, and the two ways to look further.
void recoveredBanner(App& a, int64_t from, const std::vector<sessionview::Stale>& stale) {
  std::string text = from > 0 ? formatTr("Recovered from %s.", clockOf(from)) : std::string(i18n::tr("Recovered project."));
  const bool instead = !gCopy.instead.empty();
  if (instead) text = std::exchange(gCopy.instead, {}) + " " + text;
  if (!stale.empty()) {
    std::string names;
    constexpr size_t kNamed = 4;  // the oldest few by name, the rest counted
    for (size_t i = 0; i < stale.size() && i < kNamed; ++i)
      names += (names.empty() ? "" : ", ") + stale[i].name.substr(0, 60) + " (" + formatTr("from %s", hhmmOf(stale[i].since)) + ")";
    if (stale.size() > kNamed) names += " " + formatTr("and %s more", std::to_string(stale.size() - kNamed));
    text += " " + formatTr("Plugins with older states: %s.", names);
  }
  // K-472 V7: a recording was in progress: its takes were kept up to the crash, named as the playlist names them
  // ("<insert> rec", or "<insert> take N" for a loop's passes: Stop's names), the first two and a count past three.
  if (!gCopy.recordingDir.empty()) {
    const std::string names = recspillui::takeList(recspill::takeNames(gCopy.recordingDir));
    char b[1024];
    std::snprintf(b, sizeof b,
                  i18n::tr(gCopy.recordingTakes == 1 ? "A recording was in progress: %d take was kept up to the crash (%s). Check it, then save to keep it."
                                                     : "A recording was in progress: %d takes were kept up to the crash (%s). Check them, then save to keep them."),
                  gCopy.recordingTakes, names.c_str());
    text += std::string(" ") + b;
  } else {
    text += " " + std::string(i18n::tr("Check it, then save to keep it."));
  }
  std::vector<Toast::Action> actions;
  if (const std::string dir = gCopy.recordingDir; !dir.empty())
    actions.push_back({"Recover recording", [&a, dir] { recspillui::recover(a, dir); }});
  const std::string original = gCopy.recoveredOriginal;
  std::error_code ec;
  if (!original.empty() && fs::exists(fs::u8path(original), ec))
    actions.push_back({"Compare with the saved file", [&a, original] {
                         Song saved;
                         std::string err;
                         if (!gl::loadProject(original, saved, &err)) return a.notify(err.empty() ? "The saved file could not be read" : err, true);
                         const std::string diff = compareSummary(a.doc.song(), saved);
                         a.notify(diff.empty() ? i18n::tr("The recovered project and the saved file hold the same counts (tempo, channels, patterns, clips, notes, steps, effects).")
                                               : std::string(i18n::tr("Recovered, compared with the saved file:")) + "\n" + diff,
                                  false, original);
                         if (!a.toasts.empty()) a.toasts.back().fullText = true;  // (up to eight lines)
                       }});
  actions.push_back({"Open versions", [&a] {
                       a.showSettings = true;
                       a.settingsTab = 3;  // Versions and recovery
                       a.focusWindow = "Settings";
                     }});
  a.notifyAction(text, std::move(actions), 30.0);
  if (!a.toasts.empty()) a.toasts.back().lead = true, a.toasts.back().fullText = a.toasts.back().warning = instead;  // "Recovered from ..." on a line of its own
  std::fprintf(stderr, "recovery banner: %s\n", text.c_str());  // (tests read it)
}
}  // namespace

void recoveredLoaded(App& a) {
  gCopy.recovering = false;
  crash::markSeen(gCopy.recoveredReport);  // K-592: only now: a crash or a Cancel while it loaded offers it again
  // The copy lives in Gridline's own folder: Save goes to the project's real home, and asks when
  // that was not a Gridline file.
  const std::string& o = gCopy.recoveredOriginal;
  const bool ownFormat = o.size() > 5 && (o.rfind(".json") == o.size() - 5 || o.rfind(".gridline") == o.size() - 9);
  a.projectPath = ownFormat ? o : std::string();
  a.openedFrom = ownFormat ? std::string() : o;
  a.doc.markUnsaved();
  // K-472 V3: undo steps are closures and die with the crash: the history starts with one step, and the crashed
  // session's steps show under "Before the crash" once its sidecar is read (below).
  a.doc.restoreHistory({"Recovered after a crash"}, 1, {});
  undoui::clearBeforeCrash();
  versionsui::recovered(a);  // K-472 V2: the state as found, kept as a version before anything changes it
  int64_t from = 0;
  std::vector<sessionview::Stale> stale;
  // K-472 V3: the crashed session's view (none for a copy from before V3, or a damaged one: the view stays as opened).
  if (!gCopy.dir.empty() && !gCopy.recoveredSid.empty()) {
    std::ifstream in(fs::u8path(sessionview::sidecarPath(gCopy.dir, gCopy.recoveredSid)), std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    sessionview::SessionView v;
    if (sessionview::fromJson(ss.str(), v)) {
      from = v.written;
      stale = v.stalePlugins;
      gCopy.pendingView = std::move(v);
      gCopy.havePending = true;
      gCopy.pendingFrames = 0;
    }
  }
  if (from == 0 && !gCopy.recoveredFile.empty()) {  // a copy from before V3: when the copy itself was written
    std::error_code ec;
    const auto mt = fs::last_write_time(fs::u8path(gCopy.recoveredFile), ec);
    if (!ec)
      from = std::chrono::duration_cast<std::chrono::seconds>(
                 (mt - fs::file_time_type::clock::now() + std::chrono::system_clock::now()).time_since_epoch())
                 .count();
  }
  recoveredBanner(a, from, stale);
}

void devPick(int n) { gDevPick = n; }
void devBox(int frame) {
  std::printf("crashbox frame %d: room %.1f widest %.1f\n", frame, static_cast<double>(gBoxRoom), static_cast<double>(gBoxWidest));
  std::fflush(stdout);
}

// K-472 V3: a shared project's last local copy, opened as a project of its own (unsaved, no home: Save asks where),
// never as the shared project.
namespace {
void openLocalCopy(App& a, const crash::PendingReport& r) {
  gCopy.recoveredSid = r.sessionId;
  gCopy.recoveredOriginal.clear();
  gCopy.recoveredFile = r.recoveryFile;
  gCopy.recoveredReport = r.path;
  gCopy.recoveredCrashAt = r.incidentTime;  // (the report's time line, else its file time)
  gCopy.recordingDir = r.recordingDir;
  gCopy.recordingTakes = r.recordingTakes;
  gCopy.recovering = true;
  crash::crumb("open local copy of a shared project");
  if (!a.openProject(r.recoveryFile)) recoveryNotOpened(r.recoveryFile);
}
}  // namespace

void draw(App& a) {
  crash::Recoverable rec;
  if (!gShown.active && crash::takeRecoverable(rec)) showRecoverable(rec);
  showPending();
  if (!gShown.active) {
    pluginsafetyui::draw(a);  // K-473: plugins that closed Gridline last time (after the report itself)
    return;
  }
  if (!ImGui::IsPopupOpen(kPopup)) ImGui::OpenPopup(kPopup);
  // The pop-up is modal: it stays in the main window and whole inside it, whatever that window does after it
  // appeared (made smaller by a tiling window manager, a smaller screen). Outside it, or in an OS window of its
  // own that the window manager put out of sight, its buttons could not be reached and nothing else took a click.
  ImVec2 a0, a1;
  ui::WorkArea(a0, a1);
  const float padX = theme::kS6, padY = theme::kS6 - 4, margin = theme::kS2;
  const float areaW = std::max(0.0f, a1.x - a0.x - 2 * margin), areaH = std::max(0.0f, a1.y - a0.y - 2 * margin);
  const float width = std::clamp(areaW - 2 * padX, 240.0f, kWidth);
  // The code panel gives up what the area lacks (it scrolls); the rest of the pop-up stays as it is.
  const float codeHeight = gShown.fullHeight > 0 ? std::clamp(kCodeHeight - (gShown.fullHeight - areaH), 60.0f, kCodeHeight) : kCodeHeight;
  ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);
  ui::PlaceNextDialog(ImVec2(width + 2 * padX, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(padX, padY));
  const bool open = ImGui::BeginPopupModal(kPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar);
  ImGui::PopStyleVar();
  if (!open) return;
  int hit = drawBody(gShown.content, a.fontBold, a.fontMono, gShown.copiedAt, codeHeight, width);
  if (gDevPick >= 0 && !ImGui::GetCurrentWindow()->Appearing) hit = gDevPick, gDevPick = -1;
  {
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (!w->Appearing && w->Size.y > 0) gShown.fullHeight = w->Size.y + (kCodeHeight - codeHeight);
    // Back inside the area when any part of it is out (centred, as it first appeared).
    if (!w->Appearing && (w->Pos.x < a0.x || w->Pos.y < a0.y || w->Pos.x + w->Size.x > a1.x || w->Pos.y + w->Size.y > a1.y))
      ImGui::SetWindowPos(ImVec2(std::round(std::max(a0.x, (a0.x + a1.x - w->Size.x) * 0.5f)), std::round(std::max(a0.y, (a0.y + a1.y - w->Size.y) * 0.5f))));
  }
  // Keys: Escape takes the last button (Not now, Close, Continue); Enter takes the only one (Close, Continue),
  // never Recover project, which opens a project.
  if (hit < 0) {
    int count = 0;
    while (count < 3 && gShown.content.buttons[count]) ++count;
    if (count == 1 && ::gl::keys::defaultPressed()) hit = 0;
    else if (count > 0 && ::gl::keys::escapePressed(false)) hit = count - 1;
  }
  if (hit >= 0) {
    const crash::PendingReport r = gShown.report;
    const std::vector<crash::PendingReport> others = gShown.others;
    const bool recoverable = gShown.recoverable, hadCopy = !gShown.report.recoveryFile.empty();
    gShown.active = false;
    ImGui::CloseCurrentPopup();
    if (!recoverable && sharedCrash(r)) {
      // K-472 V3: Reopen (the session replays its log), or open the local copy as a project of its own.
      const bool withCopy = !r.recoveryFile.empty();
      if (hit == 0) {
        reopenShared(a, r);
      } else if (hit == 1 && withCopy) {
        openLocalCopy(a, r);
      }  // Not now: kept for the next start
    } else if (!recoverable) {
      if (!hadCopy) {
        crash::markSeen(r.path);
      } else {
        // K-472 V3: one session is recovered at a time; the sessions not chosen (and all of them on "Not now") stay
        // unseen, so the next start offers them again. They leave this run's queue.
        gPending.erase(std::remove_if(gPending.begin(), gPending.end(),
                                      [](const crash::PendingReport& p) { return !p.recoveryFile.empty() && !p.collab; }),
                       gPending.end());
        if (hit == 0) {
          recoverFrom(a, r.path);
        } else if (hit >= kOtherBase && hit - kOtherBase < static_cast<int>(others.size())) {
          const crash::PendingReport& o = others[static_cast<size_t>(hit - kOtherBase)];
          recoverFrom(a, o.path);
        }
      }
    }
  }
  ImGui::EndPopup();
}

namespace {
// GRIDLINE_CRASH_TEST_PRESS (tests: the button to press) writes the start down instead of making it: to stderr, and to
// restart.txt in the sentinel's test folder (a window the sentinel opens has no stderr of ours).
void startAgain(const std::vector<std::string>& args, const std::string& report = {}) {
  if (!std::getenv("GRIDLINE_CRASH_TEST_PRESS")) {
    crash::startSelf(args);
    return;
  }
  std::error_code ec;
  std::string line = "crash window restart:";
  for (const std::string& v : args) line += " [" + v + "]";
  if (!report.empty()) line += fs::exists(fs::u8path(report + ".showing"), ec) ? ", mark there" : ", mark gone";
  std::fprintf(stderr, "%s\n", line.c_str());
  if (const char* dir = std::getenv("GRIDLINE_CRASH_TEST_SENTINEL"); dir && *dir) std::ofstream(fs::u8path(dir) / "restart.txt") << line << "\n";
}
}  // namespace

KeepsFailingResult drawKeepsFailing(App& a) {
  KeepsFailingResult out;
  static double copiedAt = -100;
  static Content c;
  static bool loaded = false, shared = false;
  if (!loaded) {
    loaded = true;
    crash::Recoverable r;
    while (crash::takeRecoverable(r)) c.code = r.code, c.id = crash::shownId(r.id, static_cast<int64_t>(std::time(nullptr)));
    c.title = tr("The interface keeps failing");
    c.lead = tr("Drawing the interface failed several times in a row, so Gridline stopped trying. Your project is still in memory. You can save a copy and restart, or try again.");
    shared = collabui::active(a) && !a.projectPath.empty();
    c.work = shared ? sharedWork(a.projectPath) : std::string();
    if (shared) c.lead = tr("Drawing the interface failed several times in a row, so Gridline stopped trying. You can restart and open your shared project again, or try again.");
    c.buttons[0] = shared ? "Reopen shared project" : "Save a copy and restart";
    c.buttons[1] = "Try again";
    gShown.active = false;
  }
  const ImVec2 display = ImGui::GetIO().DisplaySize;
  ImGui::SetNextWindowPos(ImVec2(0, 0));
  ImGui::SetNextWindowSize(display);
  // Centred, about as tall as the same text is in a dialog.
  const float padX = std::max<float>(theme::kS6, (display.x - kWidth) * 0.5f), padY = std::max<float>(theme::kS6, (display.y - 440.0f) * 0.5f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(padX, padY));
  ImGui::Begin("##crashfail", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
  ImGui::PopStyleVar();
  const float w = std::min(kWidth, ImGui::GetContentRegionAvail().x);
  int hit = drawBody(c, a.fontBold, a.fontMono, copiedAt, kCodeHeight, w);
  ImGui::End();
  if (const char* press = std::getenv("GRIDLINE_CRASH_TEST_PRESS")) hit = std::atoi(press);
  if (hit == 1) {
    out.done = true;
    out.retry = true;
    loaded = false;
  } else if (hit == 0) {
    out.done = true;
    if (!gCopy.dir.empty()) {
      versionsui::drain(5000);  // a periodic copy still on its way never lands over this newer one
      if (gl::saveProject(copyPath(), a.doc.song(), nullptr)) {
        writeMeta(!a.projectPath.empty() ? a.projectPath : a.openedFrom, unixNow(), {}, shared);
        // The report the restart recovers from says which session the copy belongs to.
        std::string report = (fs::u8path(crash::reportsDir(a.configDir())) / ("failed-" + gCopy.sid + ".txt")).u8string();
        std::ofstream(fs::u8path(report)) << c.code;
        // K-672: the session writes its last changes and lets its folder go before the new Gridline opens it.
        if (shared) collabui::closeSession(a);
        startAgain({"--crash-recover", report});
      } else {
        startAgain({});
      }
    } else {
      startAgain({});
    }
  }
  return out;
}

// ---- the dialog process ----
struct DialogState {
  std::string configDir, reportPath, sessionFile;
  crash::SessionView* session = nullptr;
  crash::PendingReport report;
  Content content;
  double copiedAt = -100;
  bool frozenMode = false;
  bool finished = false;
};

namespace {

void markShowing(const std::string& report, bool on) {
  std::error_code ec;
  const fs::path mark = fs::u8path(report + ".showing");
  if (!on) {
    fs::remove(mark, ec);
    return;
  }
  std::ofstream(mark) << crash::ownPid() << "\n";
}

void setCrashContent(DialogState* s) {
  const crash::PendingReport& r = s->report;
  Content c;
  c.title = titleFor(r.kind);
  c.lead = leadFor(r);
  c.work = workLine(r);
  c.code = r.text;
  c.id = r.id;
  if (sharedCrash(r)) {  // K-672: back into the shared session, as the pop-up's first button does
    c.work = sharedWork(r.originalProject);
    std::fprintf(stderr, "crash window shared project: %s\n", r.originalProject.c_str());  // (tests read it)
  }
  if (!r.recoveryFile.empty() || sharedCrash(r)) {
    c.buttons[0] = sharedCrash(r) ? "Reopen shared project" : "Restart and recover project";
    c.buttons[1] = "Restart";
    c.buttons[2] = "Restart in safe mode";  // K-473: third-party plugins off
    c.buttons[3] = "Close";
  } else {
    c.buttons[0] = "Restart";
    c.buttons[1] = "Restart in safe mode";
    c.buttons[2] = "Close";
  }
  s->content = std::move(c);
  s->frozenMode = false;
}

void setFrozenContent(DialogState* s) {
  const crash::PendingReport& r = s->report;
  Content c;
  c.title = titleFor("freeze");
  c.lead = leadFor(r);
#if defined(_WIN32)  // no copy can be taken from outside here: the last automatic one is what there is
  c.work = r.recoveryFile.empty() ? tr("Force restart ends the frozen window. Changes since your last save are lost.")
                                  : tr("Force restart ends the frozen window. You can open the last automatic recovery copy of your project after the restart.");
#else
  c.work = r.recoveryFile.empty() ? tr("Force restart ends the frozen window. Gridline first tries to save a recovery copy of your project.")
                                  : tr("Force restart ends the frozen window. Gridline first tries to save a fresh recovery copy of your project, and you can open it after the restart.");
#endif
  if (sharedCrash(r)) c.work = std::string(tr("Force restart ends the frozen window and opens your shared project again.")) + " " +
                               tr("Changes the others don't have yet are kept on this computer and sent when you are connected again.");
  c.code = r.text;
  c.id = r.id;
  c.buttons[0] = "Keep waiting";
  c.buttons[1] = "Force restart";
  c.dangerButton = 1;
  s->content = std::move(c);
  s->frozenMode = true;
}

}  // namespace

DialogState* dialogOpen(const std::string& configDir, const std::string& reportPath, const std::string& sessionFile) {
  auto* s = new DialogState;
  s->configDir = configDir;
  s->reportPath = reportPath;
  s->sessionFile = sessionFile;
  s->report = crash::readReport(configDir, reportPath);
  if (!sessionFile.empty()) s->session = crash::openSession(sessionFile);
  markShowing(reportPath, true);
  const bool live = s->session && crash::processAlive(crash::sessionPid(s->session));
  if (s->report.kind == "freeze" && live) setFrozenContent(s);
  else setCrashContent(s);
  return s;
}

void dialogClose(DialogState* s) {
  if (!s) return;
  markShowing(s->reportPath, false);
  // Ask whether the watched process lives before the view is closed: closeSession frees it.
  const bool alive = s->session && crash::processAlive(crash::sessionPid(s->session));
  crash::closeSession(s->session);
  s->session = nullptr;
  std::error_code ec;
  if (!s->sessionFile.empty() && !alive) fs::remove(fs::u8path(s->sessionFile), ec);
  delete s;
}

void dialogSize(int& w, int& h) {
  w = static_cast<int>(kWidth + 2 * theme::kS6);
  h = 530;
}

namespace {
// Starts Gridline again from the crash window. K-672: the window's mark says "this report is on screen", and the new
// Gridline leaves a marked report out of its own pop-up: so the mark goes before the start, not after it.
void restart(DialogState* s, const std::vector<std::string>& args) {
  markShowing(s->reportPath, false);
  startAgain(args, s->reportPath);
}
}  // namespace

bool dialogFrame(DialogState* s, const DialogFonts& fonts) {
  if (s->frozenMode) {
    // The frozen process is watched from here: it came back, or it went.
    const bool alive = crash::processAlive(crash::sessionPid(s->session));
    if (alive && !crash::sessionFrozen(s->session)) return false;
    if (!alive) {
      // Its report may have changed (a crash on top of the freeze).
      std::vector<crash::PendingReport> reports = crash::collectPending(s->configDir);
      for (const auto& r : reports)
        if (r.sessionId == s->report.sessionId) {
          markShowing(s->reportPath, false);
          s->reportPath = r.path;
          s->report = r;
          markShowing(s->reportPath, true);
        }
      setCrashContent(s);
    }
  }
  ImGuiIO& io = ImGui::GetIO();
  ImGui::SetNextWindowPos(ImVec2(0, 0));
  ImGui::SetNextWindowSize(io.DisplaySize);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(theme::kS6, theme::kS6 - 4));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
  ImGui::Begin("##crashdialog", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
  ImGui::PopStyleVar(2);
  const float width = ImGui::GetContentRegionAvail().x;
  int hit = drawBody(s->content, fonts.bold, fonts.mono, s->copiedAt, 0.0f, width);
  // K-475: Esc as in the report inside the main window: the last button (Close), which starts nothing; while the program is
  // frozen, Keep waiting. Not while text is being selected.
  if (hit < 0 && ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::IsAnyItemActive())
    for (int i = s->frozenMode ? 1 : 4; i-- > 0 && hit < 0;)
      if (s->content.buttons[i]) hit = i;
  ImGui::End();
  if (const char* press = std::getenv("GRIDLINE_CRASH_TEST_PRESS"); press && ImGui::GetFrameCount() >= 3) hit = std::atoi(press);
  if (hit < 0) return true;
  if (s->frozenMode) {
    if (hit == 0) {
      crash::sessionSnooze(s->session);
      return false;
    }
    crash::sessionForceEnd(s->session, 8000);
    s->report = crash::readReport(s->configDir, s->reportPath);
    const bool shared = sharedCrash(s->report);
    if (!shared) crash::markSeen(s->reportPath);  // (a shared project's report is answered once it is open again)
    restart(s, s->report.recoveryFile.empty() && !shared ? std::vector<std::string>{} : std::vector<std::string>{"--crash-recover", s->reportPath});
    return false;
  }
  const bool shared = sharedCrash(s->report), hasCopy = !s->report.recoveryFile.empty() || shared;
  if (hasCopy ? hit == 0 : false) {
    if (!shared) crash::markSeen(s->reportPath);  // (a shared project's report is answered once it is open again)
    restart(s, {"--crash-recover", s->reportPath});
    return false;
  }
  const int again = hasCopy ? 1 : 0;
  if (hit == again + 1) {  // K-473: safe mode (a recovery copy stays: the next start offers it)
    if (!hasCopy) crash::markSeen(s->reportPath);
    restart(s, {"--safe-mode"});
    return false;
  }
  if (hit == again) {
    // The copy stays until the user decides: the next start's pop-up offers it again.
    if (!hasCopy) crash::markSeen(s->reportPath);
    restart(s, {});
    return false;
  }
  if (!hasCopy) crash::markSeen(s->reportPath);
  return false;
}

}  // namespace gl::crashui
