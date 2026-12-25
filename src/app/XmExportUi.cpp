// Gridline - K-433 (GitHub #81): FastTracker II (.xm) export dialog and live compatibility
// check popover with jump-to-fix actions. See XmExportUi.h.
#include "XmExportUi.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../core/I18n.h"
#include "../core/MenuOps.h"
#include "../core/Params.h"
#include "../core/ProjectFiles.h"
#include "../core/TrackerGrid.h"
#include "../core/XmExport.h"
#include "../engine/Sample.h"
#include "../packs/tracker/tracker.h"
#include "App.h"
#include "ContextMenus.h"
#include "DialogLayout.h"
#include "Keys.h"
#include "LayoutPresets.h"
#include "Theme.h"
#include "TrackerLook.h"
#include "TrackerView.h"
#include "Widgets.h"

namespace gl::xmexportui {

namespace fs = std::filesystem;

namespace {

struct ReportCache {
  uint64_t rev = ~uint64_t{0};
  uint64_t epoch = ~uint64_t{0};
  xm::ValidationReport rep;
} gCache;

struct ExportDlg {
  bool open = false;
  char pathBuf[512] = {};
  int channelMode = 0;  // 0 = Auto, else 4..32 even
  bool bounceUnsupported = false;
  bool linearFreq = true;
  bool hasResult = false;
  bool lastOk = false;
  std::string lastError;
  std::string lastDir;
  xm::ExportReport lastReport;
} gExport;

bool gCompatOpen = false;

std::string sanitizeFileName(const std::string& raw) {
  std::string out;
  out.reserve(raw.size());
  for (unsigned char ch : raw) {
    if (ch < 32 || ch == '/' || ch == '\\' || ch == ':' || ch == '*' || ch == '?' || ch == '"' || ch == '<' || ch == '>' || ch == '|') {
      out.push_back('_');
    } else {
      out.push_back(static_cast<char>(ch));
    }
  }
  while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
  return out.empty() ? std::string("Untitled") : out;
}

std::string defaultExportPath(const App& a) {
  std::string dir = gExport.lastDir;
  if (dir.empty() && !a.projectPath.empty()) dir = fs::u8path(a.projectPath).parent_path().u8string();
  if (dir.empty()) dir = fs::current_path().u8string();
  const std::string base = sanitizeFileName(a.doc.song().info.title.empty() ? "Untitled" : a.doc.song().info.title);
  return (fs::u8path(dir) / fs::u8path(base + ".xm")).u8string();
}

const char* fixButtonLabel(const xm::Issue& iss, char* buf, size_t n) {
  switch (iss.fix) {
    case xm::FixKind::RaiseChannelLimit:
      std::snprintf(buf, n, "%s %d", i18n::tr("Set ch"), iss.targetValue);
      return buf;
    case xm::FixKind::ConvertSampler: return i18n::tr("Convert");
    case xm::FixKind::ClampPatternRows: return i18n::tr("Clamp 256");
    case xm::FixKind::ClearMixerFx: return i18n::tr("Clear FX");
    case xm::FixKind::ClearAutomations: return i18n::tr("Remove");
    case xm::FixKind::ResetSwing: return i18n::tr("Zero swing");
    case xm::FixKind::JumpChannel: return i18n::tr("Go to track");
    case xm::FixKind::JumpPatternRow: return i18n::tr("Go to row");
    case xm::FixKind::JumpMixer: return i18n::tr("Open Mix");
    case xm::FixKind::JumpSong: return i18n::tr("Open Song");
    default: return "";
  }
}

void drawCompatWindow(App& a) {
  if (!gCompatOpen) return;
  const auto& P = theme::pal();
  const Song& s = a.doc.song();
  const xm::ValidationReport& rep = cachedReport(a);
  ui::PlaceNextDialog(ImVec2(660, 440), ImGuiCond_Appearing, ImVec2(520, 320));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(theme::kS4, theme::kS3));
  const std::string title = std::string(i18n::tr(".xm compatibility check")) + "###xmcompatcheck";
  const bool vis = ImGui::Begin(title.c_str(), &gCompatOpen, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse);
  ImGui::PopStyleVar();
  if (!vis) {
    ImGui::End();
    return;
  }
  ui::KeepWindowInViewport();
  if (::gl::keys::escapePressed() && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
    gCompatOpen = false;
    ImGui::End();
    return;
  }

  // Header status banner + mode toggle.
  const ImU32 statusCol = rep.clean() ? P.led : (rep.errors > 0 ? P.danger : P.hot);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 b0 = ImGui::GetCursorScreenPos();
  const float availW = ImGui::GetContentRegionAvail().x;
  const float bannerH = ImGui::GetTextLineHeight() + theme::kS3 * 2;
  dl->AddRectFilled(b0, ImVec2(b0.x + availW, b0.y + bannerH), theme::withAlpha(statusCol, 0.14f), theme::radiusSm());
  dl->AddRect(b0, ImVec2(b0.x + availW, b0.y + bannerH), theme::withAlpha(statusCol, 0.55f), theme::radiusSm());
  const float dotR = 4.5f;
  dl->AddCircleFilled(ImVec2(b0.x + theme::kS3 + dotR, b0.y + bannerH * 0.5f), dotR, statusCol);
  char summary[160];
  if (rep.clean()) {
    std::snprintf(summary, sizeof summary, "%s", i18n::tr("Ready for .xm: no issues found"));
  } else {
    std::snprintf(summary, sizeof summary, "%s, %s", i18n::plural(rep.errors, "%d error", "%d errors").c_str(),
                  i18n::plural(rep.warnings, "%d warning", "%d warnings").c_str());
  }
  dl->AddText(a.fontBold ? a.fontBold : a.fontRegular, ImGui::GetFontSize(),
              ImVec2(b0.x + theme::kS3 + dotR * 2 + theme::kS2, b0.y + theme::kS3), P.text, summary);
  ImGui::Dummy(ImVec2(availW, bannerH));
  ImGui::Spacing();

  // Capacity strip.
  char stats[192];
  std::snprintf(stats, sizeof stats, "%s %d / %d   |   %s %d / 128   |   %s %d / 256   |   %s %d / 256",
                i18n::tr("Channels:"), rep.usedChannels, rep.channelLimit,
                i18n::tr("Instruments:"), rep.instruments,
                i18n::tr("Patterns:"), rep.patterns,
                i18n::tr("Orders:"), rep.orders);
  ImGui::TextColored(theme::vec(P.textDim), "%s", stats);

  bool strict = s.strictXm;
  if (ImGui::Checkbox(i18n::tr("Strict .xm mode (keep to .xm limits while editing)"), &strict)) {
    xm::setStrictXm(a.doc, strict);
  }
  if (s.strictXm) {
    ImGui::SameLine(0, theme::kS3);
    const int curLim = xm::channelLimit(s);
    ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Channel limit:"));
    ImGui::SameLine(0, theme::kS1);
    if (curLim <= xm::kMinChannels) ImGui::BeginDisabled();
    if (ImGui::SmallButton("-##xmchdn")) xm::setStrictXmChannels(a.doc, curLim - 2);
    if (curLim <= xm::kMinChannels) ImGui::EndDisabled();
    ImGui::SameLine(0, theme::kS1);
    ImGui::Text("%d", curLim);
    ImGui::SameLine(0, theme::kS1);
    if (curLim >= xm::kMaxChannels) ImGui::BeginDisabled();
    if (ImGui::SmallButton("+##xmchup")) xm::setStrictXmChannels(a.doc, curLim + 2);
    if (curLim >= xm::kMaxChannels) ImGui::EndDisabled();
  }
  ImGui::Spacing();

  // Issues list.
  const float listH = std::max(120.0f, ImGui::GetContentRegionAvail().y - ui::DialogFooterHeight(1));
  if (rep.issues.empty()) {
    ImGui::BeginChild("##xmcompatok", ImVec2(0, listH), ImGuiChildFlags_Borders);
    ImGui::Spacing();
    ImGui::TextColored(theme::vec(P.led), "%s", i18n::tr("Ready to export as a standard .xm module (version 1.04)."));
    ImGui::TextWrapped("%s", i18n::tr("All channels, instruments, samples, pattern lengths, orders, and effects fit the .xm limits."));
    ImGui::EndChild();
  } else {
    const ImGuiTableFlags tf = ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp;
    if (ui::BeginRowTable("##xmissues", 3, tf, ImVec2(0, listH))) {
      ImGui::TableSetupScrollFreeze(0, 1);
      ImGui::TableSetupColumn(i18n::tr("Level"), ImGuiTableColumnFlags_WidthFixed, 60.0f);
      ImGui::TableSetupColumn(i18n::tr("Issue"), ImGuiTableColumnFlags_WidthStretch);
      ImGui::TableSetupColumn(i18n::tr("Action"), ImGuiTableColumnFlags_WidthFixed, 96.0f);  // its buttons' width: the cell padding on both sides
      ImGui::TableHeadersRow();
      for (size_t i = 0; i < rep.issues.size(); ++i) {
        const xm::Issue& iss = rep.issues[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        const ImU32 badgeCol = iss.severity == xm::Severity::Error ? P.danger : P.hot;
        ImGui::TextColored(theme::vec(badgeCol), "%s", iss.severity == xm::Severity::Error ? i18n::tr("ERROR") : i18n::tr("WARN"));
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(iss.title.c_str());
        if (!iss.detail.empty()) {
          ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x);
          ImGui::TextColored(theme::vec(P.textDim), "%s", iss.detail.c_str());
          ImGui::PopTextWrapPos();
        }
        ImGui::TableNextColumn();
        if (iss.fix != xm::FixKind::None) {
          char fbuf[48];
          const char* fl = fixButtonLabel(iss, fbuf, sizeof fbuf);
          if (ui::TextButton(fl, false, 96.0f)) {
            const xm::Issue copy = iss;
            a.later([&a, copy] { applyFix(a, copy); });
          }
        }
        ImGui::PopID();
      }
      ImGui::EndTable();
    }
  }

  // Footer.
  ui::DialogFooter(ui::ButtonRowWidth(2, 112.0f));
  if (ui::PrimaryButton(i18n::tr("Export .xm..."), 112.0f)) {
    gCompatOpen = false;
    openExportDialog(a);
  }
  ImGui::SameLine(0, theme::kS2);
  if (ui::TextButton(i18n::tr("Close"), false, 112.0f)) {
    gCompatOpen = false;
  }
  ImGui::End();
}

void drawExportModal(App& a) {
  if (!gExport.open) return;
  const std::string title = std::string(i18n::tr("Export tracker module (.xm)")) + "###xmexportdlg";
  ImGui::OpenPopup(title.c_str());
  ui::PlaceNextDialog(ImVec2(580, 0), ImGuiCond_Always);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(theme::kS4, theme::kS3));
  const bool vis = ImGui::BeginPopupModal(title.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
  ImGui::PopStyleVar();
  if (!vis) return;

  const auto& P = theme::pal();
  const Song& s = a.doc.song();
  const xm::ValidationReport& rep = cachedReport(a);
  const float w = 540.0f;

  // Compatibility status strip inside dialog.
  {
    const ImU32 col = rep.clean() ? P.led : (rep.errors > 0 ? P.danger : P.hot);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float bh = ImGui::GetTextLineHeight() + theme::kS2 * 2;
    dl->AddRectFilled(p0, ImVec2(p0.x + w, p0.y + bh), theme::withAlpha(col, 0.14f), theme::radiusSm());
    dl->AddRect(p0, ImVec2(p0.x + w, p0.y + bh), theme::withAlpha(col, 0.55f), theme::radiusSm());
    dl->AddCircleFilled(ImVec2(p0.x + theme::kS3 + 4.0f, p0.y + bh * 0.5f), 4.0f, col);
    char txt[192];
    if (rep.clean()) {
      std::snprintf(txt, sizeof txt, "%s (%d ch, %s, %s)",
                    i18n::tr(".xm compatible"), rep.usedChannels,
                    i18n::plural(rep.instruments, "%d instrument", "%d instruments").c_str(),
                    i18n::plural(rep.patterns, "%d pattern", "%d patterns").c_str());
    } else {
      std::snprintf(txt, sizeof txt, "%s: %s, %s", i18n::tr("Compatibility check"), i18n::plural(rep.errors, "%d error", "%d errors").c_str(),
                    i18n::plural(rep.warnings, "%d warning", "%d warnings").c_str());
    }
    dl->AddText(a.fontRegular, ImGui::GetFontSize(), ImVec2(p0.x + theme::kS3 + 14.0f, p0.y + theme::kS2), P.text, txt);
    ImGui::Dummy(ImVec2(w, bh));
  }
  ImGui::Spacing();

  // Output file path + Browse.
  ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Output file (.xm)"));
  const float browseW = 92.0f;
  ImGui::SetNextItemWidth(w - browseW - theme::kS2);
  ImGui::InputText("##xmpath", gExport.pathBuf, sizeof gExport.pathBuf);
  ImGui::SameLine(0, theme::kS2);
  if (ui::TextButton(i18n::tr("Browse..."), false, browseW)) {
    const std::string curName = fs::u8path(gExport.pathBuf).filename().u8string();
    menus::fileDialog(a, "Export tracker module (.xm)", true, {".xm"}, curName.empty() ? "Untitled.xm" : curName,
                      [](const std::string& chosen) {
                        std::string p = chosen;
                        if (fs::u8path(p).extension() != ".xm" && fs::u8path(p).extension() != ".XM") p += ".xm";
                        std::snprintf(gExport.pathBuf, sizeof gExport.pathBuf, "%s", p.c_str());
                      });
  }
  ImGui::Spacing();

  // Channel count selector.
  {
    ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Channels"));
    ImGui::SameLine(130.0f);
    char chLabel[64];
    if (gExport.channelMode == 0) {
      const int autoCh = s.strictXm && s.xmChannels >= 4 ? xm::channelLimit(s)
                                                         : std::clamp(std::max(2, rep.usedChannels + (rep.usedChannels & 1)), 2, xm::kMaxChannels);
      std::snprintf(chLabel, sizeof chLabel, "%s (%d ch)", i18n::tr("Auto"), autoCh);
    } else {
      std::snprintf(chLabel, sizeof chLabel, "%d ch", gExport.channelMode);
    }
    ImGui::SetNextItemWidth(160.0f);
    if (ui::FitBeginCombo("##xmchcombo", chLabel)) {
      if (ImGui::Selectable(i18n::tr("Auto"), gExport.channelMode == 0)) gExport.channelMode = 0;
      for (int c : {4, 6, 8, 10, 12, 16, 20, 24, 28, 32}) {
        char optLbl[24];
        std::snprintf(optLbl, sizeof optLbl, "%d ch", c);
        if (ImGui::Selectable(optLbl, gExport.channelMode == c)) gExport.channelMode = c;
      }
      ImGui::EndCombo();
    }
  }

  ImGui::Checkbox(i18n::tr("Bounce unsupported built-in synths to 16-bit samples"), &gExport.bounceUnsupported);
  ui::Hint("Renders non-XM built-in synth channels at C-4 so they remain playable in any .xm player");
  // A Tracker Sampler plays with its own pitch table, and the export keeps that table (so the module
  // sounds as the song does): the choice is shown, not offered, when the song has one.
  int songTable = -1;
  for (const Channel& ch : s.channels)
    if (ch.plugin.type == tracker::kInstrumentType && ch.plugin.params.size() > static_cast<size_t>(tracker::PAmiga)) {
      songTable = ch.plugin.params[tracker::PAmiga] < 0.5f ? 1 : 0;
      break;
    }
  bool linearShown = songTable >= 0 ? songTable == 1 : gExport.linearFreq;
  if (songTable >= 0) ImGui::BeginDisabled();
  if (ImGui::Checkbox(i18n::tr("Linear frequency table (the .xm standard)"), &linearShown) && songTable < 0) gExport.linearFreq = linearShown;
  if (songTable >= 0) ImGui::EndDisabled();
  ui::Hint(songTable >= 0 ? "Set by the Tracker Sampler's pitch table, so the module plays as the song does"
                          : "Linear pitch slides; uncheck for classic Amiga period table");

  // Compact preview of issues or last export report.
  if (gExport.hasResult) {
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    if (gExport.lastOk) {
      const std::string sum = xm::exportSummary(gExport.lastReport, fs::u8path(gExport.pathBuf).filename().u8string());
      ImGui::TextColored(theme::vec(P.led), "%s", sum.c_str());
    } else {
      ImGui::TextColored(theme::vec(P.danger), "%s: %s", i18n::tr("Export failed"), gExport.lastError.c_str());
    }
    if (!gExport.lastReport.warnings.empty() || !gExport.lastReport.notes.empty()) {
      ImGui::BeginChild("##xmexprep", ImVec2(w, 100.0f), ImGuiChildFlags_Borders);
      for (const std::string& wv : gExport.lastReport.warnings)
        ImGui::TextColored(theme::vec(P.hot), "! %s", wv.c_str());
      for (const std::string& nv : gExport.lastReport.notes)
        ImGui::TextColored(theme::vec(P.textDim), "- %s", nv.c_str());
      ImGui::EndChild();
    }
  } else if (!rep.issues.empty()) {
    ImGui::Spacing();
    ImGui::BeginChild("##xmexpwarn", ImVec2(w, std::min(110.0f, static_cast<float>(rep.issues.size()) * 22.0f + 16.0f)), ImGuiChildFlags_Borders);
    for (const xm::Issue& iss : rep.issues) {
      const ImU32 ic = iss.severity == xm::Severity::Error ? P.danger : P.hot;
      ImGui::TextColored(theme::vec(ic), "%s: %s", iss.severity == xm::Severity::Error ? i18n::tr("ERR") : i18n::tr("WARN"), iss.title.c_str());
    }
    ImGui::EndChild();
  }

  // Footer buttons.
  const bool keysOk = !ImGui::IsWindowAppearing();
  const bool showCheck = !rep.clean();
  const int btnCount = showCheck ? 3 : 2;
  const float bw = 108.0f;
  ui::DialogFooter(ui::ButtonRowWidth(btnCount, bw));
  bool closeNow = false;
  if (showCheck) {
    if (ui::TextButton(i18n::tr("Check .xm..."), false, bw)) {
      closeNow = true;
      gCompatOpen = true;
    }
    ImGui::SameLine(0, theme::kS2);
  }
  if (ui::TextButton(i18n::tr("Cancel"), false, bw) || (keysOk && ::gl::keys::escapePressed())) {
    closeNow = true;
  }
  ImGui::SameLine(0, theme::kS2);
  if (ui::PrimaryButton(i18n::tr("Export .xm"), bw) || (keysOk && ImGui::IsKeyPressed(ImGuiKey_Enter))) {
    std::string outPath = gExport.pathBuf;
    if (outPath.empty()) outPath = defaultExportPath(a);
    if (fs::u8path(outPath).extension() != ".xm" && fs::u8path(outPath).extension() != ".XM") outPath += ".xm";
    std::snprintf(gExport.pathBuf, sizeof gExport.pathBuf, "%s", outPath.c_str());

    xm::ExportOptions opt;
    opt.forceChannels = gExport.channelMode;
    opt.bounceUnsupported = gExport.bounceUnsupported;
    opt.linearFreq = gExport.linearFreq;
    std::string err;
    xm::ExportReport exRep;
    const bool ok = xm::exportXmFile(s, outPath, exRep, opt, &err);
    gExport.hasResult = true;
    gExport.lastOk = ok;
    gExport.lastError = err;
    gExport.lastReport = exRep;
    if (ok) {
      const std::string parent = fs::u8path(outPath).parent_path().u8string();
      if (!parent.empty()) gExport.lastDir = parent;
      const std::string fn = fs::u8path(outPath).filename().u8string();
      std::string details = outPath;
      for (const auto& wv : exRep.warnings) details += "\n! " + wv;
      for (const auto& nv : exRep.notes) details += "\n- " + nv;
      a.notify(xm::exportSummary(exRep, fn), false, details);
      a.uiSound(uisound::Event::Export);
      if (exRep.warnings.empty()) closeNow = true;
    } else {
      a.notify(std::string(i18n::tr("Could not export .xm: ")) + err, true, outPath);
    }
  }
  if (closeNow) {
    gExport.open = false;
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

}  // namespace

const xm::ValidationReport& cachedReport(const App& a) {
  const uint64_t rev = a.doc.revision();
  const uint64_t ep = a.doc.projectEpoch();
  if (gCache.rev != rev || gCache.epoch != ep) {
    gCache.rep = xm::validateSong(a.doc.song());
    gCache.rev = rev;
    gCache.epoch = ep;
  }
  return gCache.rep;
}

void openExportDialog(App& a) {
  const Song& s = a.doc.song();
  gExport.open = true;
  gExport.hasResult = false;
  gExport.lastOk = false;
  gExport.lastError.clear();
  if (gExport.pathBuf[0] == '\0') {
    std::snprintf(gExport.pathBuf, sizeof gExport.pathBuf, "%s", defaultExportPath(a).c_str());
  }
  gExport.channelMode = s.strictXm && s.xmChannels >= xm::kMinChannels ? xm::channelLimit(s) : 0;
}

void closeExportDialog() { gExport.open = false; }
bool exportDialogOpen() { return gExport.open; }

void openCompatCheck(App&) { gCompatOpen = true; }
void closeCompatCheck() { gCompatOpen = false; }
bool compatCheckOpen() { return gCompatOpen; }

void devSetExportPath(const std::string& path) {
  std::snprintf(gExport.pathBuf, sizeof gExport.pathBuf, "%s", path.c_str());
}

void applyFix(App& a, const xm::Issue& iss) {
  const Song& s = a.doc.song();
  const bool inTracker = layoutui::active() == layout::Preset::Tracker;
  switch (iss.fix) {
    case xm::FixKind::RaiseChannelLimit:
      xm::setStrictXmChannels(a.doc, iss.targetValue);
      a.notify(std::string(i18n::tr("Strict .xm channel limit raised to ")) + std::to_string(xm::clampChannelLimit(iss.targetValue)));
      break;
    case xm::FixKind::ConvertSampler: {
      const Channel* ch = s.channel(iss.channelId);
      if (!ch || ch->plugin.type != "gl.sampler") break;
      const std::string path = ch->plugin.data.substr(0, ch->plugin.data.find('\n'));
      SamplePtr sp = sampleCache().get(path);
      if (!sp || sp->frames() == 0) {
        a.notify(i18n::tr("Cannot convert Sampler: sample file is missing"), true);
        break;
      }
      const PluginState next = packs::trackerpack::fromSamplerState(
          ch->plugin, static_cast<int32_t>(std::min<size_t>(sp->frames(), 0x3FFFFFFF)), sp->sampleRate, ch->name);
      a.doc.editChannel(ch->id, "convert to Tracker Sampler", [next](Channel& c) { c.plugin = next; });
      a.notify(std::string(i18n::tr("Converted to Tracker Sampler: ")) + ch->name);
      break;
    }
    case xm::FixKind::ClampPatternRows: {
      const Pattern* p = s.pattern(iss.patternId);
      if (!p) break;
      const int spb = std::max(1, p->stepsPerBar);
      const int maxBars = std::max(1, xm::kMaxRows / spb);
      trk::setPatternLengthInSong(a.doc, p->id, maxBars, spb);
      a.notify(std::string(i18n::tr("Clamped pattern to 256 rows: ")) + p->name);
      break;
    }
    case xm::FixKind::ClearMixerFx: {
      if (const MixerTrack* mt = s.mixerTrack(iss.mixerId)) {
        a.doc.beginGroup("clear mixer effects for .xm");
        for (int k = 0; k < static_cast<int>(mt->slots.size()); ++k) {
          if (!mt->slots[static_cast<size_t>(k)].plugin.empty()) a.doc.setSlotPlugin(mt->id, k, "");
        }
        a.doc.endGroup(false);
        a.notify(i18n::tr("Cleared mixer effects on track"));
      }
      break;
    }
    case xm::FixKind::ClearAutomations: {
      if (iss.patternId != kNoId) {
        a.doc.editPattern(iss.patternId, "clear pattern automation", [](Pattern& p) { p.automation.clear(); });
      } else {
        a.doc.editSong("clear automation clips", [](Song& song) {
          song.automations.clear();
          song.playlist.erase(std::remove_if(song.playlist.begin(), song.playlist.end(),
                                             [](const Clip& c) { return c.kind == ClipKind::Automation; }),
                              song.playlist.end());
        });
      }
      a.notify(i18n::tr("Removed DAW automation clips"));
      break;
    }
    case xm::FixKind::ResetSwing:
      a.doc.setParam(songParam(SongParam::Swing), 0.0, false);
      a.notify(i18n::tr("Reset song swing to 0%"));
      break;
    case xm::FixKind::JumpChannel:
      if (iss.channelId != kNoId) {
        a.selectChannel(iss.channelId);
        if (inTracker) {
          trackerview::showPage(a, "Pattern editor");
          trackerview::cursorToChannel(a, iss.channelId);
        }
        gCompatOpen = false;
      }
      break;
    case xm::FixKind::JumpPatternRow:
      if (iss.patternId != kNoId) a.selectPattern(iss.patternId);
      if (iss.channelId != kNoId) a.selectChannel(iss.channelId);
      if (inTracker) {
        trackerview::showPage(a, "Pattern editor");
        trackerview::cursorToRow(a, iss.patternId, iss.channelId, std::max(0, iss.row));
      }
      gCompatOpen = false;
      break;
    case xm::FixKind::JumpMixer:
      if (iss.mixerId != kNoId) a.selMixer = iss.mixerId;
      if (inTracker) trackerview::showPage(a, "Mixer");
      else a.showMixer = true;
      gCompatOpen = false;
      break;
    case xm::FixKind::JumpSong:
      if (inTracker) trackerview::showPage(a, "Playlist");
      else a.showPlaylist = true;
      gCompatOpen = false;
      break;
    default: break;
  }
}

void draw(App& a) {
  drawCompatWindow(a);
  drawExportModal(a);
}

}  // namespace gl::xmexportui
