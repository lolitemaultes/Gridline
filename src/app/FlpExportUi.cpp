// Gridline — J-80: FL Studio export job, progress and report windows (see FlpExportUi.h).
#include "FlpExportUi.h"
#include "../core/ThreadJoin.h"
#include "../core/ThreadName.h"
#include "Keys.h"
#include "../core/Crash.h"
#include "../core/Platform.h"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <thread>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/I18n.h"
#include "../core/Log.h"
#include "../core/Project.h"
#include "../core/flp/Flp.h"
#include "../core/flp/FlpExport.h"
#include "../core/flp/FlpPackage.h"
#include "../core/flp/FlpOrigin.h"
#include "../core/flp/FlpWrapper.h"
#include "App.h"
#include "DialogLayout.h"
#include "HostedUi.h"
#include "ProgressUi.h"
#include "Theme.h"
#include "Widgets.h"

namespace gl::flpexport {

namespace fs = std::filesystem;

namespace {

bool startWith(App& a, const std::string& path, bool zip, std::function<void(bool)> done, flp::GridlinePlugins mode);

struct Job {
  std::thread worker;
  std::atomic<bool> running{false}, finished{false}, cancel{false};
  std::atomic<double> progress{0};
  std::mutex mu;
  // Guarded by mu.
  flp::ExportReport report;
  bool ok = false;
  std::string error;
  std::vector<std::string> missing;  // zipped package: files not packed
  // UI thread only.
  bool zip = false;
  std::string path;
  std::function<void(bool)> done;
  ~Job() {
    cancel = true;
    gl::threads::safeJoin(worker);
  }
} job;

struct Last {
  bool open = false;
  bool have = false;
  std::string file;
  flp::ExportReport report;
} last;

// K-110: the export options window (File > Export).
struct Ask {
  bool open = false, keep = false;
  std::string path;
  bool zip = false;
  bool modes = true;  // it has Gridline plugins to choose for (false: only the note for a collaborator)
  flp::GridlinePlugins mode = flp::GridlinePlugins::SuiteWithFallback;
  std::function<void(bool)> done;
} ask;

flp::GridlinePlugins modeOf(const App& a) {
  flp::GridlinePlugins m = flp::GridlinePlugins::SuiteWithFallback;
  if (!flp::parseGridlinePlugins(a.doc.song().flExportGridline, m)) flp::parseGridlinePlugins(a.settings.getString("export.flGridlinePlugins"), m);
  return m;
}

// A Gridline plugin of the song that a Suite plugin can carry (not imported from FL).
bool hasSuiteCandidates(const Song& s) {
  auto fromFl = [&](ObjectId owner, int slot) { return s.flOrigin.blobs.count(flp::pluginKey(owner, slot)) > 0; };
  for (const auto& c : s.channels)
    if (!c.plugin.empty() && !flp::suiteVst3Type(c.plugin.type).empty() && !fromFl(c.id, -1)) return true;
  for (const auto& t : s.mixer)
    for (size_t k = 0; k < t.slots.size(); ++k)
      if (!t.slots[k].plugin.empty() && !flp::suiteVst3Type(t.slots[k].plugin.type).empty() && !fromFl(t.id, static_cast<int>(k))) return true;
  return false;
}

struct ModeText {
  flp::GridlinePlugins mode;
  const char* label;
  const char* hint;
};
const ModeText kModes[] = {
    {flp::GridlinePlugins::SuiteWithFallback, i18n::N_("Gridline Suite plugins, with muted audio copies"),
     i18n::N_("Plugins open live with the Gridline Suite installed. Each instrument also gets a muted copy playing it as audio, for computers without the Suite.")},
    {flp::GridlinePlugins::Suite, i18n::N_("Gridline Suite plugins only"),
     i18n::N_("Every Gridline plugin without an exact FL Studio counterpart opens live. The other computer needs the Gridline Suite.")},
    {flp::GridlinePlugins::Render, i18n::N_("Rendered to audio"),
     i18n::N_("Instruments play rendered samples and effects become the closest FL Studio effect. Plays anywhere; the Gridline plugins are not editable.")},
};

const char* modeLabel(flp::GridlinePlugins m) {
  for (const auto& t : kModes)
    if (t.mode == m) return i18n::tr(t.label);
  return "";
}

// K-538 (K-539: no cut text anywhere): `text` whole within `width`: lines broken after a separator (space _ - . /)
// where one fits, and only where a single piece is wider than the line, between two characters (never inside one).
void wrappedName(const std::string& text, float width, ImU32 col) {
  auto isSep = [](char c) { return c == ' ' || c == '_' || c == '-' || c == '.' || c == '/' || c == '\\'; };
  auto widthOf = [](const std::string& s, size_t a, size_t b) { return ImGui::CalcTextSize(s.c_str() + a, s.c_str() + b).x; };
  auto nextChar = [&](size_t i) {  // the byte after the UTF-8 character at i
    ++i;
    while (i < text.size() && (static_cast<unsigned char>(text[i]) & 0xC0) == 0x80) ++i;
    return i;
  };
  size_t start = 0;
  while (start < text.size()) {
    size_t end = start, lastSep = std::string::npos;
    while (end < text.size()) {
      const size_t nx = nextChar(end);
      if (widthOf(text, start, nx) > width && end > start) break;
      if (isSep(text[end])) lastSep = nx;
      end = nx;
    }
    if (end < text.size() && lastSep != std::string::npos && lastSep > start) end = lastSep;
    ImGui::PushStyleColor(ImGuiCol_Text, col);
    ImGui::TextUnformatted(text.c_str() + start, text.c_str() + end);
    ImGui::PopStyleColor();
    start = end;
    while (start < text.size() && text[start] == ' ') ++start;  // (a line does not start with the space it broke at)
  }
}

void askWindow(App& a) {
  if (!ask.open) return;
  const std::string title = std::string(i18n::tr("Export FL Studio project")) + "###flpexportask";
  ImGui::OpenPopup(title.c_str());
  ui::PlaceNextDialog(ImVec2(560, 0), ImGuiCond_Always);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(theme::kS4, theme::kS3));
  const bool vis = ImGui::BeginPopupModal(title.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
  ImGui::PopStyleVar();
  if (!vis) return;
  const auto& P = theme::pal();
  const float w = 520, indent = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x;
  wrappedName(fs::path(ask.path).filename().string(), w, P.textDim);
  ImGui::Dummy(ImVec2(w, theme::kS1));
  if (a.doc.song().flOrigin.elsewhere) {  // K-566
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
    ImGui::TextUnformatted(i18n::tr("The settings that only FL Studio has stay with the person who imported this project. For an exact copy, ask them to export it."));
    ImGui::PopTextWrapPos();
    if (ask.modes) ImGui::Dummy(ImVec2(0, theme::kS1));
  }
  if (ask.modes) {
    ImGui::TextUnformatted(i18n::tr("Gridline plugins without an exact FL Studio counterpart"));
    ImGui::Dummy(ImVec2(0, theme::kS1));
    for (const auto& t : kModes) {
      ImGui::PushID(static_cast<int>(t.mode));
      if (ImGui::RadioButton(i18n::tr(t.label), ask.mode == t.mode)) ask.mode = t.mode;
      ImGui::SetCursorPosX(ImGui::GetCursorPosX() + indent);
      ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w - indent);
      ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr(t.hint));
      ImGui::PopTextWrapPos();
      ImGui::Dummy(ImVec2(0, theme::kS1));
      ImGui::PopID();
    }
    ImGui::Checkbox(i18n::tr("Use this choice for this project from now on"), &ask.keep);
    {
      std::string dflt = std::string(i18n::tr("Default for every project: ")) + modeLabel([&] {
                           flp::GridlinePlugins m = flp::GridlinePlugins::SuiteWithFallback;
                           flp::parseGridlinePlugins(a.settings.getString("export.flGridlinePlugins"), m);
                           return m;
                         }()) +
                         i18n::tr(" (Settings, Project)");
      wrappedName(dflt, w, P.textFaint);
    }
  }
  const float bw = 96;
  ui::DialogFooter(ui::ButtonRowWidth(2, bw));
  bool go = false, cancel = false;
  const bool keys = !ImGui::IsWindowAppearing();  // (the key that closed the file dialog is not ours)
  if (ui::TextButton(i18n::tr("Cancel"), false, bw) || (keys && ::gl::keys::escapePressed())) cancel = true;
  ImGui::SameLine(0, theme::kS2);
  if (ui::PrimaryButton(i18n::tr("Export"), bw) || (keys && ImGui::IsKeyPressed(ImGuiKey_Enter))) go = true;
  if (go || cancel) {
    ask.open = false;
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
  if (cancel) {
    auto done = std::move(ask.done);
    ask.done = nullptr;
    if (done) done(false);
  } else if (go) {
    const std::string key = flp::gridlinePluginsKey(ask.mode);
    if (ask.keep && a.doc.song().flExportGridline != key)
      a.doc.editSong("FL Studio export choice", [key](Song& s) { s.flExportGridline = key; });
    startWith(a, ask.path, ask.zip, std::move(ask.done), ask.mode);
    ask.done = nullptr;
  }
}

const char* actionLabel(const std::string& q) {
  if (q == "suite") return i18n::tr("Gridline Suite plugin");
  if (q == "rendered") return i18n::tr("Rendered to samples");
  if (q == "mapped") return i18n::tr("Mapped");
  if (q == "verbatim" || q == "exact") return i18n::tr("Exact");
  if (q == "approx") return i18n::tr("Approximated");
  if (q == "defaults") return i18n::tr("FL defaults");
  if (q == "placeholder") return i18n::tr("No FL counterpart");
  if (q == "unused") return i18n::tr("Not used");
  return q.c_str();
}

void finish(App& a) {
  if (!job.finished.exchange(false)) return;
  if (job.worker.joinable()) job.worker.join();
  bool ok;
  std::string err;
  std::vector<std::string> missing;
  {
    std::lock_guard<std::mutex> lk(job.mu);
    ok = job.ok, err = job.error, missing = job.missing;
    last.report = job.report;
  }
  last.have = true;
  last.file = fs::path(job.path).filename().string();
  const bool cancelled = last.report.cancelled || job.cancel.load();
  for (const auto& wv : last.report.warnings) logging::warning("FL export", wv);
  for (const auto& pl : last.report.plugins)
    if (pl.quality != "verbatim" && pl.quality != "exact")
      logging::info("FL export", pl.where + ": " + pl.glType + " -> " + pl.flName + " [" + pl.quality + "] " + pl.note);
  // J-78 cards: errors red with the path as details (a click copies them); a
  // success is one normal card whose details are the full report.
  if (cancelled) a.notify(i18n::tr("FL Studio export cancelled"));
  else if (!ok)
    a.notify((job.zip ? "Could not save the FL Studio zipped loop package: " : "Could not save the FL Studio project: ") + err, true, job.path);
  else {
    a.notify(flp::exportSummary(last.report, last.file), false, job.path + "\n" + flp::reportText(last.report));
    if (!missing.empty()) {
      std::string list;
      for (const auto& m : missing) list += (list.empty() ? "" : "\n") + m;
      a.notify("FL Studio zipped loop package written without " + std::to_string(missing.size()) +
                   " missing file(s); relink them with File > Locate missing samples",
               true, list);
    }
    a.uiSound(uisound::Event::Export);
  }
  auto done = std::move(job.done);
  job.done = nullptr;
  if (done) done(ok && !cancelled);
}

void progressWindow() {
  const progui::Fake* fk = progui::fake("flpexport");  // (tests: a stand-in export)
  if (!job.running && !fk) return;
  ui::PlaceNextDialog(ImVec2(440, 0), ImGuiCond_Always);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(theme::kS4, theme::kS3));
  const std::string title = std::string(i18n::tr("Exporting FL Studio project")) + "###flpexportjob";
  ImGui::OpenPopup(title.c_str());
  if (ImGui::BeginPopupModal(title.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
    progui::note("flpexport");
    // 0.7.8: every row exactly w wide (the file name and the step cut to it), the percent on the bar.
    const float w = 400, bw = 96;
    const double f = fk ? fk->frac : job.progress.load();
    progui::Line(fk ? (fk->text + ".flp").c_str() : fs::path(job.path).filename().string().c_str(), w, theme::pal().textDim);
    progui::Line(i18n::tr("Rendering Gridline instruments to samples"), w, ImGui::GetColorU32(ImGuiCol_Text));
    // Smooth audit (L6): the fill in the accent, as the render dialog's bar (the style's histogram colour is
    // the text colour: a near-black slab in Light)
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, theme::vec(theme::pal().accent));
    ImGui::ProgressBar(static_cast<float>(f), ImVec2(w - bw - theme::kS2, 0), progui::PercentText(f).c_str());
    ImGui::PopStyleColor();
    ImGui::SameLine(0, theme::kS2);
    if ((ui::TextButton("Cancel", false, bw, "Stop the export") || ::gl::keys::escapePressed()) && !fk) job.cancel = true;
    ImGui::EndPopup();
  }
  ImGui::PopStyleVar();
}

namespace {
// K-538 (K-539: no cut text anywhere): a report cell's text whole, wrapped at the cell's (or the window's) width; the
// table row grows with it (it was fitted with an ellipsis: "no audio copy: the channel play...").
void wrapped(const char* text, ImU32 col) {
  // in a table cell: as much room on the right as the cell padding gives on the left, from the cell's visible right
  // edge (a stretched last column runs past the table's edge, and ImGui wraps at the column's own end)
  float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
  if (const ImGuiTable* tb = ImGui::GetCurrentTable())
    right = std::min(right, std::min(tb->Columns[tb->CurrentColumn].MaxX, tb->InnerClipRect.Max.x) - ImGui::GetStyle().CellPadding.x);
  ImGui::PushStyleColor(ImGuiCol_Text, col);
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::max(1.0f, right - ImGui::GetCursorScreenPos().x));
  ImGui::TextUnformatted(text);
  ImGui::PopTextWrapPos();
  ImGui::PopStyleColor();
}
}  // namespace

void reportWindow() {
  if (!last.open) return;
  ui::PlaceNextDialog(ImVec2(760, 460));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(theme::kS4, theme::kS3));
  const std::string title = std::string(i18n::tr("FL Studio export report")) + "###flpexportreport";
  const bool vis = ImGui::Begin(title.c_str(), &last.open, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse);
  ImGui::PopStyleVar();
  if (!vis) {
    ImGui::End();
    return;
  }
  ui::KeepWindowInViewport();
  const auto& P = theme::pal();
  if (!last.have) {
    ImGui::TextUnformatted(i18n::tr("No FL Studio export yet"));
    ImGui::End();
    return;
  }
  wrapped(flp::exportSummary(last.report, last.file).c_str(), P.text);  // (K-539: a long file name ran past the window)
  if (!last.report.files.empty()) {
    char b[160];
    std::snprintf(b, sizeof b, "%s", i18n::plural(static_cast<long>(last.report.files.size()), "%d sample file rendered next to the project",
                                                  "%d sample files rendered next to the project").c_str());
    wrapped(b, P.textDim);
  }
  ImGui::Spacing();
  const ImGuiTableFlags tf = ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable;
  const float listH = ImGui::GetContentRegionAvail().y - ui::DialogFooterHeight(1);
  if (ui::BeginRowTable("##flprep", 4, tf, ImVec2(0, std::max(80.0f, listH)))) {
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn(i18n::tr("Where"), ImGuiTableColumnFlags_WidthFixed, 150);
    ImGui::TableSetupColumn(i18n::tr("Gridline plugin"), ImGuiTableColumnFlags_WidthFixed, 130);
    ImGui::TableSetupColumn(i18n::tr("Written as"), ImGuiTableColumnFlags_WidthFixed, 210);
    ImGui::TableSetupColumn(i18n::tr("Details"), ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableHeadersRow();
    static const bool devGeo = std::getenv("GRIDLINE_DEV_FLPREPORT") != nullptr;  // K-538: tests read the cells' frame
    if (devGeo)
      if (const ImGuiTable* tb = ImGui::GetCurrentTable()) {
        for (int i = 0; i < tb->ColumnsCount; ++i)
          std::fprintf(stderr, "flpreportcol %d %.1f %.1f %.1f\n", i, tb->Columns[i].MinX, std::min(tb->Columns[i].MaxX, tb->InnerClipRect.Max.x),
                       ImGui::GetStyle().CellPadding.x);  // (a stretched last column runs past the table's visible edge)
        std::fprintf(stderr, "flpreporttable %.1f %.1f %.1f %.1f\n", tb->OuterRect.Min.y, tb->OuterRect.Max.y, tb->InnerClipRect.Min.x, tb->InnerClipRect.Max.x);
      }
    for (const auto& p : last.report.plugins) {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      wrapped(p.where.c_str(), P.text);
      ImGui::TableNextColumn();
      const PluginInfo* pi = findPlugin(p.glType);
      wrapped(pi ? pi->name.c_str() : p.glType.c_str(), P.text);
      ImGui::TableNextColumn();
      const std::string as = std::string(actionLabel(p.quality)) + (p.flName.empty() ? "" : ": " + p.flName);
      wrapped(as.c_str(), p.quality == "placeholder" ? P.textDim : P.text);
      ImGui::TableNextColumn();
      wrapped(p.note.c_str(), P.textDim);
    }
    for (const auto& wv : last.report.warnings) {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      wrapped(i18n::tr(C_("remarks", "Note")), P.textDim);
      ImGui::TableNextColumn();
      ImGui::TableNextColumn();
      ImGui::TableNextColumn();
      const int follow = last.report.songFollow;
      const unsigned names = last.report.songFollowNames;
      wrapped((follow > 0 && wv == flp::songFollowLine(follow, names) ? flp::songFollowLine(follow, names, true) : wv).c_str(), P.textDim);
    }
    ImGui::EndTable();
  }
  ui::DialogFooter(ui::ButtonRowWidth(1, 96));
  if (ui::TextButton("Close", false, 96)) last.open = false;
  ImGui::End();
}

}  // namespace

bool running() { return job.running.load(); }
bool hasReport() { return last.have; }
void openReport() { last.open = true; }

std::string modeKey(const App& a) { return flp::gridlinePluginsKey(modeOf(a)); }

bool start(App& a, const std::string& path, bool zip, std::function<void(bool)> done) { return startWith(a, path, zip, std::move(done), modeOf(a)); }

void askAndStart(App& a, const std::string& path, bool zip, std::function<void(bool)> done) {
  ask.modes = hasSuiteCandidates(a.doc.song());
  if (!ask.modes && !a.doc.song().flOrigin.elsewhere) {
    startWith(a, path, zip, std::move(done), modeOf(a));
    return;
  }
  ask.open = true;
  ask.keep = false;
  ask.path = path;
  ask.zip = zip;
  ask.mode = modeOf(a);
  ask.done = std::move(done);
}

namespace {

bool startWith(App& a, const std::string& path, bool zip, std::function<void(bool)> done, flp::GridlinePlugins mode) {
  if (job.running) {
    a.notify(i18n::tr("An FL Studio export is already running"), true);
    return false;
  }
  if (job.worker.joinable()) job.worker.join();
  {  // J-78: a folder or read-only file is refused before anything is rendered
    std::string why;
    const fs::path dir = fs::path(path).parent_path().empty() ? fs::path(".") : fs::path(path).parent_path();
    if (checkWritableTarget(path, &why) && !platform::writable(dir.string())) why = fileWriteError(path, errno);
    if (!why.empty()) {
      a.notify((zip ? "Could not save the FL Studio zipped loop package: " : "Could not save the FL Studio project: ") + why, true, path);
      return false;
    }
  }
  captureHostedStates(a);
  job.cancel = false, job.finished = false, job.progress = 0;
  job.path = path;
  job.zip = zip;
  job.done = std::move(done);
  job.running = true;
  Song song = a.doc.song();
  auto work = [song = std::move(song), path, zip, mode]() {
    flp::ExportOptions opt;
    opt.gridlinePlugins = mode;  // K-110
    opt.factoryData = flp::defaultFactoryData();
    opt.projectDir = fs::path(path).parent_path().string();
    opt.progress = [](double p) { job.progress = p; };
    opt.cancel = &job.cancel;
    flp::ExportReport rep;
    std::string err;
    std::vector<std::string> missing;
    bool ok = false;
    try {  // J-78: an unexpected failure is reported, never a crash
      if (zip) {
        flp::PackageOptions po;
        po.flp = opt;
        flp::PackageReport pr;
        ok = flp::exportFlpZip(song, path, fs::path(path).stem().string(), po, pr, &err);
        for (const auto& m : pr.missing) pr.flp.warn("missing file, not packed: " + m);
        missing = pr.missing;
        rep = std::move(pr.flp);
      } else {
        ok = flp::exportFlpFile(song, path, rep, opt, &err);
      }
    } catch (const std::exception& e) {
      ok = false;
      err = std::string("internal error (") + e.what() + "). Please report it; try another format meanwhile.";
      crash::reportCurrentException("Exporting an FL project");
    }
    {
      std::lock_guard<std::mutex> lk(job.mu);
      job.report = std::move(rep);
      job.ok = ok;
      job.error = err;
      job.missing = std::move(missing);
    }
    job.finished = true;
    job.running = false;
  };
  job.worker = std::thread([work = std::move(work)]() mutable {
    gl::threads::setName("gl-flp-export");
    work();
  });
  return true;
}

}  // namespace

void draw(App& a) {
  finish(a);
  askWindow(a);
  progressWindow();
  reportWindow();
}

void wait() {
  if (job.worker.joinable()) job.worker.join();
}

void shutdown() {
  job.cancel = true;
  if (job.worker.joinable()) job.worker.join();
}

}  // namespace gl::flpexport
