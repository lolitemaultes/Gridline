// Gridline - the Performance window's Plugins tab (K-473 S4): every plugin of the project with where
// it runs, its CPU (average over the last half second, peak over the last five seconds), the delay it
// adds and its crash history; copied as text, saved as JSON; the same report for the MCP tool.
#include "PluginReportUi.h"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
#include "../../third_party/imgui/imgui.h"
#include "../core/I18n.h"
#include "../host/HostedPlugins.h"
#include "../host/PluginReport.h"
#include "App.h"
#include "ContextMenus.h"
#include "HostedUi.h"
#include "HostedUiPages.h"
#include "PluginUI.h"
#include "Theme.h"
#include "Widgets.h"

namespace gl::pluginreportui {

namespace {

constexpr double kPeakSpan = 5.0;  // seconds a peak is held
struct Peak {
  float v = 0;
  double at = -1;
};
std::map<uint64_t, Peak> gPeaks;
int gSortCol = 3;  // CPU, highest first
bool gSortUp = false;

uint64_t rowKey(const host::report::Row& r) {
  return r.mixer >= 0 ? (static_cast<uint64_t>(r.mixer) << 8 | static_cast<uint64_t>(r.slot + 1)) | (1ull << 63) : static_cast<uint64_t>(r.channel);
}

void holdPeak(App& a, host::report::Row& r, float sample) {
  Peak& p = gPeaks[rowKey(r)];
  if (p.at < 0 || a.now - p.at > kPeakSpan || sample >= p.v) p = {sample, a.now};
  r.cpuPeak = std::max(p.v, r.cpuAvg);
}

}  // namespace

host::report::Report live(App& a) {
  host::report::Report rep;
  const auto& prog = a.engine.program();
  if (!prog) return rep;
  rep = host::report::collect(a.doc.song(), *prog, a.engine.sampleRate());
  const bool measuring = a.engine.profiling();
  for (auto& r : rep.rows) {
    r.counter = nullptr;
    if (r.runs == host::report::Row::NotLoaded) continue;
    PluginTarget t;
    if (r.mixer >= 0) {
      const auto& mixer = a.doc.song().mixer;
      if (static_cast<size_t>(r.mixer) >= mixer.size()) continue;
      t.owner = mixer[static_cast<size_t>(r.mixer)].id;
      t.slot = r.slot;
    } else {
      t.owner = r.channel;
    }
    if (r.hosted) {
      if (host::HostedInstance* hi = hostedInstanceFor(a, t)) {
        float avg = 0, pk = 0;
        hostedui::cpuLoad(a, t, hi, avg, pk);  // the plugin's own timing (shared with its window)
        r.cpuAvg = avg;
        holdPeak(a, r, pk);
        continue;
      }
    }
    if (!measuring) continue;
    const float l = r.mixer >= 0 ? a.perf.get(App::PerfStats::Slot, t.owner, t.slot) : a.perf.get(App::PerfStats::Channel, t.owner);
    r.cpuAvg = l;
    holdPeak(a, r, l);
  }
  return rep;
}

Json liveJson(App& a) {
  Json j = host::report::toJson(live(a));
  if (!a.engine.profiling())
    j.object["cpuNote"] = Json::makeString("built-in plugins are measured while the Performance window or the mixer is open; hosted plugins always");
  return j;
}

void drawTab(App& a, bool compact) {
  const auto& P = theme::pal();
  host::report::Report rep = live(a);
  const double sr = std::max(1.0, rep.sampleRate);
  if (rep.rows.empty()) {
    ImGui::Dummy(ImVec2(0, theme::kS2));
    ImGui::TextColored(theme::vec(P.textFaint), "%s", i18n::tr("No plugins in this project."));
    return;
  }
  // Footer first measured: the table takes the rest of the height.
  const float footerH = ImGui::GetFrameHeightWithSpacing() * (compact ? 2.2f : 1.2f) + theme::kS2;
  const int cols = compact ? 4 : 7;
  // A narrow window scrolls the table sideways instead of clipping its columns (every column keeps the
  // room its words need); a wide one stretches them.
  // (The Tracker's narrow panel shows four columns that fit it without scrolling.)
  const float minW = compact ? 0.0f : 760.0f * ImGui::GetFontSize() / theme::kFontBody;
  const ImGuiTableFlags flags = ImGuiTableFlags_Sortable | ImGuiTableFlags_ScrollY | (compact ? 0 : ImGuiTableFlags_ScrollX) |
                                ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_Resizable;
  const ImVec2 size(0, std::max(ImGui::GetFrameHeight() * 3, ImGui::GetContentRegionAvail().y - footerH));
  if (ui::BeginRowTable("##pluginreport", cols, flags, size, std::max(ImGui::GetContentRegionAvail().x, minW))) {
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn(i18n::tr("Plugin"), ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_NoHide, compact ? 1.7f : 3.0f, 0);
    if (!compact) {
      ImGui::TableSetupColumn(i18n::tr("Format"), ImGuiTableColumnFlags_WidthStretch, 0.9f, 1);
      ImGui::TableSetupColumn(i18n::tr("Runs in"), ImGuiTableColumnFlags_WidthStretch, 1.3f, 2);
    }
    ImGui::TableSetupColumn(i18n::tr("CPU"), ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_PreferSortDescending | ImGuiTableColumnFlags_DefaultSort,
                            0.8f, 3);
    ImGui::TableSetupColumn(i18n::tr("Peak"), ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_PreferSortDescending, 0.8f, 4);
    ImGui::TableSetupColumn(i18n::tr("Latency"), ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_PreferSortDescending, 1.2f, 5);
    if (!compact) ImGui::TableSetupColumn(i18n::tr("Health"), ImGuiTableColumnFlags_WidthStretch, 1.6f, 6);
    ImGui::TableHeadersRow();
    if (ImGuiTableSortSpecs* ss = ImGui::TableGetSortSpecs(); ss && ss->SpecsCount > 0) {
      gSortCol = static_cast<int>(ss->Specs[0].ColumnUserID);
      gSortUp = ss->Specs[0].SortDirection == ImGuiSortDirection_Ascending;
      ss->SpecsDirty = false;
    }
    std::stable_sort(rep.rows.begin(), rep.rows.end(), [](const host::report::Row& x, const host::report::Row& y) {
      auto less = [](const host::report::Row& p, const host::report::Row& q) {
        switch (gSortCol) {
          case 0: return p.name < q.name;
          case 1: return p.format < q.format;
          case 2: return p.runs < q.runs;
          case 4: return p.cpuPeak < q.cpuPeak;
          case 5: return p.latency < q.latency;
          case 6: return host::report::healthText(p) < host::report::healthText(q);
          default: return p.cpuAvg < q.cpuAvg;
        }
      };
      return gSortUp ? less(x, y) : less(y, x);
    });
    char b[96];
    int n = 0;
    for (const auto& r : rep.rows) {
      ImGui::TableNextRow();
      ImGui::PushID(n++);
      ImGui::TableNextColumn();
      // K-595: a name wider than its column (the Tracker's narrow panel) wraps, as the place under it does.
      const ImVec2 at = ImGui::GetCursorPos();
      const float room = ImGui::GetContentRegionAvail().x + ImGui::GetStyle().CellPadding.x - 2.0f;  // up to the column's edge
      const bool wraps = ImGui::CalcTextSize(r.name.c_str()).x > room;
      const bool picked = wraps ? ImGui::Selectable("##row", false, ImGuiSelectableFlags_SpanAllColumns, ImVec2(0, ImGui::CalcTextSize(r.name.c_str(), nullptr, false, room).y))
                                : ImGui::Selectable(r.name.c_str(), false, ImGuiSelectableFlags_SpanAllColumns);
      ImGui::PushTextWrapPos(at.x + room);
      if (wraps) {
        ImGui::SetCursorPos(at);
        ImGui::TextUnformatted(r.name.c_str());
      }
      if (picked) {
        if (r.mixer >= 0) {
          a.selMixer = a.doc.song().mixer[static_cast<size_t>(r.mixer)].id;
          a.showMixer = true;
          a.fxEditor = {a.selMixer, r.slot};
        } else {
          a.selChannel = r.channel;
        }
      }
      ImGui::PopID();
      ImGui::TextColored(theme::vec(P.textFaint), "%s", r.where.c_str());
      ImGui::PopTextWrapPos();
      if (!compact) {
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(r.format.c_str());
        ImGui::TableNextColumn();
        ImGui::TextColored(theme::vec(r.runs == host::report::Row::Inside ? P.text : r.runs == host::report::Row::NotLoaded ? P.textFaint : P.accent), "%s", i18n::tr(host::report::runsWord(r.runs)));
      }
      ImGui::PushFont(a.fontMono, theme::kFontNumber);
      ImGui::TableNextColumn();
      if (r.cpuAvg < 0) ImGui::TextColored(theme::vec(P.textFaint), "--");
      else ImGui::TextColored(theme::vec(r.cpuAvg > 0.25f ? P.danger : P.text), "%.1f%%", static_cast<double>(r.cpuAvg) * 100.0);
      ImGui::TableNextColumn();
      if (r.cpuPeak < 0) ImGui::TextColored(theme::vec(P.textFaint), "--");
      else ImGui::TextColored(theme::vec(r.cpuPeak > 0.5f ? P.danger : P.text), "%.1f%%", static_cast<double>(r.cpuPeak) * 100.0);
      ImGui::TableNextColumn();
      std::snprintf(b, sizeof b, "%d", r.latency);
      ImGui::TextUnformatted(b);
      std::snprintf(b, sizeof b, "%.1f ms", 1000.0 * r.latency / sr);
      ImGui::TextColored(theme::vec(P.textFaint), "%s", b);
      ImGui::PopFont();
      if (!compact) {
        ImGui::TableNextColumn();
        const std::string h = host::report::healthText(r);
        ImGui::PushTextWrapPos(0);
        ImGui::TextColored(theme::vec(r.crashed ? P.danger : P.textDim), "%s", h.c_str());
        ImGui::PopTextWrapPos();
      }
    }
    ImGui::EndTable();
  }
  // ---- footer: the whole delay, copy, save ----
  char line[200];
  std::snprintf(line, sizeof line, "%s", i18n::pluralf(rep.totalLatency, "Delay to the output: %d sample (%.1f ms)", "Delay to the output: %d samples (%.1f ms)", rep.totalLatency, 1000.0 * rep.totalLatency / sr).c_str());
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(theme::vec(P.textDim), "%s", line);
  // The buttons at the right of the same line when they fit there, else on the next line.
  const float bw = ui::TextButtonWidth("Copy as text") + ui::TextButtonWidth("Save as JSON...") + ImGui::GetStyle().ItemSpacing.x;
  const float lineW = ImGui::CalcTextSize(line).x + ImGui::GetStyle().ItemSpacing.x * 2;
  if (!compact && lineW + bw <= ImGui::GetContentRegionAvail().x) {
    ImGui::SameLine();
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowContentRegionMax().x - bw));
  }
  if (ui::TextButton("Copy as text", false, 0, "Copies the table, to paste in a message or a bug report")) {
    ImGui::SetClipboardText(host::report::toText(rep).c_str());
    a.notify(i18n::tr("Plugin report copied"));
  }
  ImGui::SameLine();
  if (ui::TextButton("Save as JSON...", false, 0, "Saves the report as a JSON file")) {
    const std::string js = jsonStringify(host::report::toJson(rep));
    menus::fileDialog(a, "Save plugin report", true, {".json"}, "plugin-report.json", [&a, js](const std::string& p) {
      std::ofstream f(p, std::ios::binary);
      f << js << "\n";
      a.notify(f ? i18n::tr("Plugin report saved") : i18n::tr("Could not save the plugin report"), !f);
    });
  }
}

void devReport(App& a, int frame) {
  const host::report::Report rep = live(a);
  std::printf("pluginreport frame %d: rows %zu total %d\n", frame, rep.rows.size(), rep.totalLatency);
  for (const auto& r : rep.rows)
    std::printf("  %s | %s | %s | %s | cpu %.4f peak %.4f | lat %d | %s\n", r.type.c_str(), r.where.c_str(), r.format.c_str(),
                host::report::runsWord(r.runs), static_cast<double>(r.cpuAvg), static_cast<double>(r.cpuPeak), r.latency,
                host::report::healthText(r).c_str());
  std::fflush(stdout);
}

}  // namespace gl::pluginreportui
