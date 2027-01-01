// Gridline - Gridline Suite and Suite Mini plugins for other music programs in the app. See SuiteUi.h.
#include "SuiteUi.h"
#include "../core/ThreadName.h"
#include "Keys.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/I18n.h"
#include "../core/PluginSuite.h"
#include "../core/Settings.h"
#include "GridlineVersion.h"
#include "../core/Singles.h"
#include "../core/SuiteInstall.h"
#include "../host/net/Http.h"
#include "App.h"
#include "BrowserUi.h"
#include "DialogLayout.h"
#include "GuidedTourUi.h"
#include "SetupWizardUi.h"
#include "Theme.h"
#include "Widgets.h"

namespace gl::suiteui {
namespace {

using i18n::tr;

constexpr float kOfferW = 500.0f;
constexpr float kPickerW = 640.0f;
constexpr int kStartupDelayFrames = 60;  // after the update check's moment: never two questions at once

// One install, update or removal on a worker thread; shared with it.
struct Job {
  std::mutex mu;
  bool done = false, ok = false;
  enum class Kind { Install, Update, Remove } kind = Kind::Install;
  std::string err;
  std::atomic<bool> cancel{false};
  std::atomic<uint64_t> done_bytes{0}, total_bytes{0};
  std::string current;  // the plugin being downloaded (under mu)
  int installed = 0, removed = 0, kept = 0;
  std::string keptFolder;  // the folder of the first file Remove left alone
  std::vector<std::string> aside;  // the files an install or update set aside
};

// What the release offers this computer: the download size of each plugin and format.
struct Offer {
  std::mutex mu;
  bool done = false, ok = false;
  std::string err;
  std::map<std::string, uint64_t> bytes;  // "<suite>|<type>|<format>" -> bytes
};

struct State {
  bool started = false, automated = true;
  bool statusKnown = false;
  std::vector<suite::InstallStatus> status;
  bool offerPending = false, offerOpen = false;
  bool pickerWanted = false, pickerOpen = false;
  int frames = 0;
  std::shared_ptr<Job> job;
  std::shared_ptr<Offer> offer;
  std::string lastOutcome;
  std::string aside;       // ... and which files the last install set aside
  std::string leftFolder;  // the last Remove left files alone here ("" none): Settings offers to show it
  // the picker
  std::vector<suite::pick::Row> rows;
  std::set<std::string> picked;   // "<suite>|<type>"
  std::set<std::string> formats;  // "vst3", "clap", "component"
  bool devSizes = false;          // --show suite-picker: sizes made up for layout checks
  std::vector<float> rowEnds;     // the list's row bottoms (content y, last frame): its height ends on a whole row
};
State& S() {
  static State s;
  return s;
}

std::string key(const std::string& suite, const std::string& type) { return suite + "|" + type; }

using suite::pick::formatsHere;
using suite::pick::formatTitle;

void refresh() {
  State& s = S();
  s.status.clear();
  for (const suite::Suite& su : suite::suites()) s.status.push_back(suite::installStatus(su.id));
  s.statusKnown = true;
}

suite::Net net() {
  suite::Net n;
  n.fetch = http::fetcher();
  n.range = http::rangeFetcher();
  return n;
}

void startJob(Job::Kind kind, std::vector<suite::Choice> add, std::vector<suite::Choice> drop) {
  State& s = S();
  if (s.job) return;
  auto job = std::make_shared<Job>();
  job->kind = kind;
  s.job = job;
  std::thread([job, kind, add, drop] {
    gl::threads::setName("gl-suite");
    suite::download::Options opt;
    opt.cancel = &job->cancel;
    opt.progress = [job](const suite::download::Progress& p) {
      job->done_bytes = p.done;
      job->total_bytes = p.total;
      std::lock_guard<std::mutex> lk(job->mu);
      job->current = p.current;
    };
    suite::Outcome o;
    if (kind == Job::Kind::Update) {
      o = suite::update(net(), suite::places(), opt);
    } else if (kind == Job::Kind::Remove) {
      o = suite::remove(drop);
    } else {
      o = suite::change(net(), add, drop, suite::places(), opt);
    }
    std::lock_guard<std::mutex> lk(job->mu);
    job->ok = o.ok;
    job->err = job->cancel ? std::string(tr("Cancelled")) : o.error;
    job->installed = static_cast<int>(o.installed.size());
    job->removed = static_cast<int>(o.removed.size());
    job->kept = static_cast<int>(o.kept.size());
    if (!o.kept.empty()) job->keptFolder = std::filesystem::u8path(o.kept.front()).parent_path().u8string();
    job->aside = std::move(o.setAside);
    job->done = true;
  }).detach();
}

void startOffer() {
  State& s = S();
  if (s.offer) return;
  auto offer = std::make_shared<Offer>();
  s.offer = offer;
  if (s.devSizes) {  // layout checks: plausible sizes, no network
    for (const suite::pick::Row& r : s.rows)
      for (const std::string& f : formatsHere()) offer->bytes[r.suite + "|" + r.type + "|" + f] = 16800000 + 37000 * r.name.size();
    offer->ok = offer->done = true;
    return;
  }
  std::thread([offer] {
    gl::threads::setName("gl-suite-list");
    update::Release rel;
    std::string err;
    const update::Fetcher fetch = http::fetcher();
    suite::download::ListResult list;
    if (suite::findRelease(fetch, GRIDLINE_VERSION, rel, &err)) {
      list = suite::download::fetchList(fetch, rel, update::releaseKeys());
      err = list.error;
    }
    std::map<std::string, uint64_t> bytes;
    if (list.ok) {
      const suite::download::Machine m = suite::download::machineFor(update::currentTarget());
      for (const suite::Suite& su : suite::suites())
        for (const suite::Member& mem : suite::members(su.id))
          for (const std::string& f : formatsHere()) {
            const std::string root = suite::download::pluginRoot(su.name, m, f, singles::fileName(mem.name));
            const suite::download::Archive* a = suite::download::archiveFor(list.archives, suite::download::productOf(su.id), m, f, root);
            if (!a) continue;
            uint64_t n = 0;
            for (const suite::download::Member* x : suite::download::pluginMembers(*a, root, m)) n += x->size;
            bytes[std::string(su.id) + "|" + mem.type + "|" + f] = n;
          }
    }
    std::lock_guard<std::mutex> lk(offer->mu);
    offer->ok = list.ok;
    offer->err = err;
    offer->bytes = std::move(bytes);
    offer->done = true;
  }).detach();
}

void collect(App& a) {
  State& s = S();
  if (!s.job) return;
  bool ok = false;
  Job::Kind kind = Job::Kind::Install;
  std::string err;
  int installed = 0, removed = 0, kept = 0, aside = 0;
  {
    std::lock_guard<std::mutex> lk(s.job->mu);
    if (!s.job->done) return;
    ok = s.job->ok;
    kind = s.job->kind;
    err = s.job->err;
    installed = s.job->installed;
    removed = s.job->removed;
    kept = s.job->kept;
    s.leftFolder = s.job->keptFolder;
    aside = static_cast<int>(s.job->aside.size());
    s.aside = suite::pick::asideText(s.job->aside, s.leftFolder.empty() ? &s.leftFolder : nullptr);
  }
  s.job.reset();
  refresh();
  if (ok) {
    char buf[160];
    if (kind == Job::Kind::Update) {
      std::snprintf(buf, sizeof buf, "%s", tr("Your plugins for other music programs are updated to this version: restart those programs to use them"));
    } else if (installed > 0) {
      std::snprintf(buf, sizeof buf, "%s",
                    i18n::plural(installed, "%d plugin file installed: rescan plugins in your other music programs",
                                 "%d plugin files installed: rescan plugins in your other music programs").c_str());
    } else {
      std::snprintf(buf, sizeof buf, "%s",
                    i18n::plural(removed, "%d plugin file removed from your plugin folders", "%d plugin files removed from your plugin folders").c_str());
    }
    s.lastOutcome = buf;
    if (kept > 0) s.lastOutcome += std::string("  \xC2\xB7  ") + suite::pick::keptText(kept);
    a.notify(aside > 0 ? s.lastOutcome + "  \xC2\xB7  " + suite::pick::asideCount(aside) : s.lastOutcome);
  } else {
    s.lastOutcome = err;
    a.notify(std::string(tr("Plugins for other programs: ")) + err, true);
  }
}

bool goodMoment(App& a) {
  if (a.engine.playing() || a.engine.recordingOn()) return false;
  if (a.confirmDiscard || ImGui::GetTopMostPopupModal() != nullptr) return false;
  if (setupwizard::visible() || guidedtour::active()) return false;  // K-812: after the first-start windows, never over them
  return S().frames >= kStartupDelayFrames;
}

float buttonW(const char* label) { return std::max(96.0f, ImGui::CalcTextSize(tr(label)).x + 2 * theme::kS4); }

void wrapped(const std::string& t, ImU32 col, float w) {
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
  ImGui::TextColored(theme::vec(col), "%s", t.c_str());
  ImGui::PopTextWrapPos();
}


// ---------------------------------------------------------------- the picker

void loadRows() {
  State& s = S();
  if (s.rows.empty()) s.rows = suite::pick::rows();
}

void openPicker() {
  State& s = S();
  loadRows();
  refresh();
  s.picked.clear();
  s.formats.clear();
  for (const auto& st : s.status)
    for (const auto& p : st.placed) {
      s.picked.insert(key(p.suite, p.type));
      s.formats.insert(p.format);
    }
  if (s.formats.empty())
    for (const std::string& f : formatsHere()) s.formats.insert(f);
  s.offer.reset();
  startOffer();
  s.pickerWanted = true;
}

// The changes the picker asks for: ticked plugins x formats not installed (or from another version),
// installed ones no longer ticked.
void changes(std::vector<suite::Choice>& add, std::vector<suite::Choice>& drop) {
  State& s = S();
  std::set<std::string> have;
  for (const auto& st : s.status)
    for (const auto& p : st.placed)
      if (p.version == GRIDLINE_VERSION) have.insert(p.suite + "|" + p.type + "|" + p.format);
  for (const suite::pick::Row& r : s.rows)
    for (const std::string& f : formatsHere()) {
      const std::string k = r.suite + "|" + r.type + "|" + f;
      const bool want = s.picked.count(key(r.suite, r.type)) && s.formats.count(f);
      if (want && !have.count(k)) add.push_back({r.suite, r.type, f});
    }
  for (const auto& st : s.status)
    for (const auto& p : st.placed)
      if (!s.picked.count(key(p.suite, p.type)) || !s.formats.count(p.format)) drop.push_back({p.suite, p.type, p.format});
}

// The list's height for at most `want`: it ends on a whole row (the bottoms the list noted last frame), so a
// row is cut only while scrolling.
float wholeRows(float want) {
  const State& s = S();
  const float padY = ImGui::GetStyle().WindowPadding.y, inset = 2.0f;
  float best = 0;
  for (float e : s.rowEnds)
    if (e + padY + 2 * inset <= want) best = std::max(best, e);
  return best > 0 ? best + padY + 2 * inset : want;
}

void drawPickerList(float listH) {
  State& s = S();
  const auto& P = theme::pal();
  // The border is drawn here and the list sits 2 px inside it, so its scroll bar never meets the border.
  constexpr float kInset = 2.0f;
  const ImVec2 o = ImGui::GetCursorScreenPos();
  const float w = ImGui::GetContentRegionAvail().x;
  ImGui::GetWindowDrawList()->AddRect(o, ImVec2(o.x + w, o.y + listH), ImGui::GetColorU32(ImGuiCol_Border), ImGui::GetStyle().ChildRounding,
                                      0, ImGui::GetStyle().ChildBorderSize);
  ImGui::SetCursorScreenPos(ImVec2(o.x + kInset, o.y + kInset));
  ImGui::BeginChild("##suite-list", ImVec2(w - 2 * kInset, listH - 2 * kInset), ImGuiChildFlags_AlwaysUseWindowPadding);
  s.rowEnds.clear();
  const auto rowEnd = [&s] { s.rowEnds.push_back(ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y); };
  // The same groups the picker counts (suite::pick::groups): every row it counts is listed once.
  const std::vector<suite::pick::Group> groups = suite::pick::groups(s.rows);
  std::string suiteShown;
  int gi = 0;
  for (const suite::pick::Group& g : groups) {
    ImGui::PushID(gi++);
    if (g.suite != suiteShown) {  // the suite's name above its first group
      if (!suiteShown.empty()) ImGui::Dummy(ImVec2(0, theme::kS2));
      suiteShown = g.suite;
      const suite::Suite* su = suite::findSuite(g.suite);
      ImGui::PushFont(nullptr, theme::kFontTitle);
      ImGui::TextUnformatted(su ? su->name : g.suite.c_str());
      ImGui::PopFont();
    }
    // The group's header: Instruments / Effects and its category, All and None.
    ImGui::Dummy(ImVec2(0, theme::kS1));
    const std::string head = std::string(g.instrument ? tr("Instruments") : tr("Effects")) + "  \xC2\xB7  " + (g.category.empty() ? tr("Other") : g.category);
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::vec(P.textDim), "%s", head.c_str());
    const float wAll = ui::TextButtonWidth("All"), wNone = ui::TextButtonWidth("None");
    ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetContentRegionMax().x - wAll - wNone - theme::kS2));
    const bool all = ui::TextButton(tr("All"), false, wAll, tr("Tick every plugin of this group"));
    ImGui::SameLine(0, theme::kS2);  // two separate actions, 8 px apart
    const bool none = ui::TextButton(tr("None"), false, wNone, tr("Untick every plugin of this group"));
    rowEnd();
    // Its plugins, two to a row.
    const float colW = (ImGui::GetContentRegionAvail().x - theme::kS2) * 0.5f;
    int i = 0;
    for (size_t ri : g.rows) {
      const suite::pick::Row& r = s.rows[ri];
      const std::string k = key(r.suite, r.type);
      if (all) s.picked.insert(k);
      if (none) s.picked.erase(k);
      bool on = s.picked.count(k) > 0;
      if (i % 2 == 1) ImGui::SameLine(colW + theme::kS2 + ImGui::GetStyle().WindowPadding.x);
      ImGui::PushID(r.type.c_str());
      ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + colW);
      if (ImGui::Checkbox(r.name.c_str(), &on)) {
        if (on) s.picked.insert(k);
        else s.picked.erase(k);
      }
      ImGui::PopTextWrapPos();
      ImGui::PopID();
      if (i % 2 == 1) rowEnd();
      ++i;
    }
    if (i % 2 == 1) rowEnd();
    ImGui::PopID();
  }
  ImGui::Dummy(ImVec2(0, theme::kS2));
  ImGui::EndChild();
  // Continue below the border, as a bordered child would.
  ImGui::SetCursorScreenPos(o);
  ImGui::Dummy(ImVec2(w, listH));
}

void drawPicker(App& a) {
  State& s = S();
  const auto& P = theme::pal();
  ImGui::PushFont(a.fontBold, theme::kFontTitle);
  ImGui::TextUnformatted(tr("Plugins for other music programs"));
  ImGui::PopFont();
  ImGui::Dummy(ImVec2(0, theme::kS1));
  wrapped(tr("Tick the plugins and formats you want in your other music programs. Each plugin is its own file: Gridline downloads "
             "only the ones you tick, from this version's release, and keeps them up to date."),
          P.text, kPickerW);
  ImGui::Dummy(ImVec2(0, theme::kS1));
  // Formats: any of them (check boxes, not a one-of choice).
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(theme::vec(P.textDim), "%s", tr("Formats"));
  for (const std::string& f : formatsHere()) {
    ImGui::SameLine(0, theme::kS4);
    bool on = s.formats.count(f) > 0;
    if (ImGui::Checkbox(tr(formatTitle(f)), &on)) {
      if (on) s.formats.insert(f);
      else s.formats.erase(f);
    }
  }
  ImGui::Dummy(ImVec2(0, theme::kS1));
  const float listH = wholeRows(ui::DialogListHeight(420.0f, 2 * ImGui::GetFrameHeightWithSpacing(), 1, 160.0f));
  drawPickerList(listH);
  // The running count and size.
  int n = 0;
  uint64_t bytes = 0;
  bool sized = false, offerFailed = false;
  std::string offerErr;
  if (s.offer) {
    std::lock_guard<std::mutex> lk(s.offer->mu);
    sized = s.offer->done && s.offer->ok;
    offerFailed = s.offer->done && !s.offer->ok;
    offerErr = s.offer->err;
    for (const suite::pick::Row& r : s.rows)
      if (s.picked.count(key(r.suite, r.type))) {
        ++n;
        for (const std::string& f : s.formats) {
          auto it = s.offer->bytes.find(r.suite + "|" + r.type + "|" + f);
          if (it != s.offer->bytes.end()) bytes += it->second;
        }
      }
  }
  // "4 of 160 plugins · 137 MB": plugins of both suites (as listed), the size of the ticked formats (worked out every frame).
  const std::string line = suite::pick::countLine(n, static_cast<int>(s.rows.size()), bytes, sized && !s.formats.empty());
  ImGui::Dummy(ImVec2(0, theme::kS1));
  if (s.job) {  // downloading: progress and Cancel
    const uint64_t done = s.job->done_bytes.load(), total = s.job->total_bytes.load();
    std::string cur;
    {
      std::lock_guard<std::mutex> lk(s.job->mu);
      cur = s.job->current;
    }
    ImGui::ProgressBar(total > 0 ? static_cast<float>(static_cast<double>(done) / static_cast<double>(total)) : 0.0f, ImVec2(-1, 0),
                       (cur.empty() ? std::string(tr("Starting...")) : cur).c_str());
    const float wc = buttonW("Cancel");
    ui::DialogFooter(wc);
    if (ui::TextButton(tr("Cancel"), false, wc, tr("Stop the download; nothing half-downloaded is kept"))) s.job->cancel = true;
    return;
  }
  ImGui::TextColored(theme::vec(P.text), "%s", line.c_str());
  if (offerFailed) {
    ImGui::SameLine(0, theme::kS4);
    ui::TextFit(offerErr.c_str(), std::max(80.0f, ImGui::GetContentRegionAvail().x), P.textFaint);
  }
  std::vector<suite::Choice> add, drop;
  changes(add, drop);
  const float wc = buttonW("Cancel"), wi = buttonW("Apply");
  ui::DialogFooter(ui::ButtonRowWidth(2, std::max(wc, wi)));
  const bool cancel = ui::TextButton(tr("Cancel"), false, std::max(wc, wi)) || ::gl::keys::escapePressed();
  ImGui::SameLine(0, theme::kS2);
  const bool changed = !add.empty() || !drop.empty();
  const bool apply = ui::PrimaryButton(tr("Apply"), std::max(wc, wi),
                                       changed ? tr("Download the ticked plugins and remove the unticked ones") : tr("Nothing changed"),
                                       (!offerFailed || add.empty()) && changed);  // (removing needs no network)
  if (apply) {
    a.settings.set("suite.install", "yes");
    a.settings.save(Settings::defaultPath());
    startJob(Job::Kind::Install, add, drop);
  }
  if (cancel) {
    s.pickerOpen = false;
    ImGui::CloseCurrentPopup();
  }
}

// ---------------------------------------------------------------- the question

void drawOffer(App& a) {
  State& s = S();
  const auto& P = theme::pal();
  const bool older = std::any_of(s.status.begin(), s.status.end(), [](const suite::InstallStatus& st) { return !st.oldBundles.empty(); });
  ImGui::PushFont(a.fontBold, theme::kFontTitle);
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + kOfferW);
  ImGui::TextUnformatted(tr("Install Gridline's plugins for your other music programs?"));
  ImGui::PopTextWrapPos();
  ImGui::PopFont();
  ImGui::Dummy(ImVec2(0, theme::kS1));
  wrapped(tr("Gridline's instruments and effects also work as plugins in other music programs (VST3, CLAP and, on macOS, Audio Unit). "
             "Pick the ones you want: Gridline downloads only those and keeps them up to date."),
          P.text, kOfferW);
  if (older) {
    ImGui::Dummy(ImVec2(0, theme::kS1));
    wrapped(tr("An older Gridline put every plugin in one file in your plugin folders. Installing plugins one by one sets that file "
               "aside (renamed to end in .gridline-old), so plugins do not show twice."),
            P.textDim, kOfferW);
  }
  ImGui::Dummy(ImVec2(0, theme::kS1));
  wrapped(tr("You can change this later in Settings > Files > Plugins for other programs."), P.textFaint, kOfferW);
  ImGui::Dummy(ImVec2(kOfferW, theme::kS1 + theme::kS2));
  // Never alone on the left, away from Not now; the main action last on the right.
  const float wn = buttonW("Never"), wl = buttonW("Not now"), wi = buttonW("Choose plugins...");
  const float x0 = ImGui::GetCursorPosX();
  const bool never = ui::TextButton(tr("Never"), false, wn, tr("Don't ask again; Settings can still install plugins"));
  ImGui::SameLine(std::max(x0 + wn + theme::kS6, x0 + kOfferW - (wl + wi + theme::kS2)));
  const bool later = ui::TextButton(tr("Not now"), false, wl, tr("Ask again the next time Gridline starts")) || ::gl::keys::escapePressed();
  ImGui::SameLine(0, theme::kS2);
  const bool choose = ui::PrimaryButton(tr("Choose plugins..."), wi);
  if (never) {
    a.settings.set("suite.install", "no");
    a.settings.save(Settings::defaultPath());
  }
  if (never || later || choose) {
    s.offerOpen = false;
    ImGui::CloseCurrentPopup();
  }
  if (choose) openPicker();
}

}  // namespace

void start(App& a, bool automated) {
  State& s = S();
  if (s.started) return;
  s.started = true;
  s.automated = automated || std::getenv("GRIDLINE_NO_SUITE_INSTALL") || std::getenv("GRIDLINE_NO_PLUGIN_SCAN");
  if (s.automated) return;
  suite::tidy();
  refresh();
  switch (suite::startupAction(s.status, a.settings.getString("suite.install"))) {
    case suite::StartupAction::Update: startJob(Job::Kind::Update, {}, {}); break;  // what was installed follows this version
    case suite::StartupAction::Ask: s.offerPending = true; break;
    case suite::StartupAction::None: break;
  }
}

void devShow(App& a, int what) {
  State& s = S();
  s.started = true;
  s.frames = kStartupDelayFrames;
  (void)a;
  refresh();
  if (what == 2) {  // Settings after an install that set files aside
    const std::string at = suite::places().clap + "/Gridline Suite/";
    s.aside = suite::pick::asideText({at + "Plasma.clap.gridline-old", at + "Reverb.clap.gridline-old-2", at + "Tracer.clap.gridline-old",
                                      at + "Kerf.clap.gridline-old", at + "Spectra Morph.clap.gridline-old"}, &s.leftFolder);
    s.lastOutcome = i18n::plural(5, "%d plugin file installed: rescan plugins in your other music programs",
                                 "%d plugin files installed: rescan plugins in your other music programs");
    for (suite::InstallStatus& st : s.status) {
      if (st.suite != "gridline") continue;
      st.placed.clear();
      for (const char* type : {"gl.plasma", "gl.reverb", "gl.delay", "gl.slicer", "gl.spectramorph"}) st.placed.push_back({"", st.suite, type, "clap", "", ""});
      st.state = suite::InstallState::Installed;
    }
    a.showSettings = true, a.settingsTab = 6;
  } else if (what == 0) {
    s.offerPending = true;
  } else {
    s.devSizes = true;
    loadRows();
    openPicker();
    // A sensible example pick for the layout: a few plugins ticked, in view at the top of the list.
    for (const suite::pick::Row& r : s.rows)
      if (r.type == "gl.synth" || r.type == "gl.keys" || r.type == "gl.analog" || r.type == "gl.twinva") s.picked.insert(key(r.suite, r.type));
  }
}

void draw(App& a) {
  State& s = S();
  if (!s.started) return;
  ++s.frames;
  collect(a);
  if (s.offerPending && !s.offerOpen && goodMoment(a)) {
    s.offerPending = false;
    s.offerOpen = true;
    ImGui::OpenPopup("##suite-offer");
  }
  if (s.pickerWanted && !s.pickerOpen && !s.offerOpen && ImGui::GetTopMostPopupModal() == nullptr) {
    s.pickerWanted = false;
    s.pickerOpen = true;
    ImGui::OpenPopup("##suite-picker");
  }
  if (s.offerOpen) {
    ui::PlaceNextDialog(ImVec2(kOfferW + 2 * theme::kS6, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(theme::kS6, theme::kS6 - 4));
    const bool open = ImGui::BeginPopupModal("##suite-offer", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar);
    ImGui::PopStyleVar();
    if (!open) {
      s.offerOpen = false;
    } else {
      drawOffer(a);
      ImGui::EndPopup();
    }
  }
  if (s.pickerOpen) {
    ui::PlaceNextDialog(ImVec2(kPickerW + 2 * theme::kS6, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(theme::kS6, theme::kS6 - 4));
    const bool open = ImGui::BeginPopupModal("##suite-picker", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar);
    ImGui::PopStyleVar();
    if (!open) {
      s.pickerOpen = false;
    } else {
      ImGui::Dummy(ImVec2(kPickerW, 0));
      drawPicker(a);
      ImGui::EndPopup();
    }
  }
}

void settingsSection(App& a) {
  State& s = S();
  if (!s.statusKnown) refresh();
  const auto& P = theme::pal();
  ui::BeginSection(tr("PLUGINS FOR OTHER PROGRAMS"));
  ImGui::PushTextWrapPos(0);
  ImGui::TextColored(theme::vec(P.textDim), "%s",
                     tr("Gridline's instruments and effects as plugins for other music programs (VST3, CLAP and, on macOS, Audio Unit), "
                        "downloaded one by one."));
  ImGui::PopTextWrapPos();
  bool any = false, outdated = false, older = false;
  for (const auto& is : s.status) {
    const std::string line = is.name + ": " + suite::pick::statusText(is);
    ui::TextFit(line.c_str(), std::max(80.0f, ImGui::GetContentRegionAvail().x), P.text);
    any = any || !is.placed.empty();
    outdated = outdated || is.state == suite::InstallState::Outdated;
    older = older || !is.oldBundles.empty();
  }
  if (older) {
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(theme::vec(P.textFaint), "%s",
                       tr("An older Gridline put every plugin in one file in your plugin folders: installing plugins sets it aside."));
    ImGui::PopTextWrapPos();
  }
  std::string leftFolder;
  if (const std::string left = suite::pick::leftText(s.status, suite::places(), &leftFolder); !left.empty()) {
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(theme::vec(P.textFaint), "%s", left.c_str());
    ImGui::PopTextWrapPos();
  } else {
    leftFolder = s.leftFolder;
  }
  if (s.job) {
    ImGui::TextColored(theme::vec(P.textFaint), "%s", tr("Downloading..."));
  } else {
    // A settings page's buttons use the normal face: the primary face is for a dialog's main action.
    if (ui::TextButton(tr("Choose plugins..."), false, 0, tr("Pick the plugins and formats to install for other music programs"))) openPicker();
    if (outdated) {
      ImGui::SameLine();
      if (ui::TextButton(tr("Update"), false, 0, tr("Bring the installed plugins to this Gridline version"))) startJob(Job::Kind::Update, {}, {});
    }
    if (any) {
      ImGui::SameLine();
      if (ui::TextButton(tr("Remove all"), false, 0, tr("Delete the plugin files Gridline put in your plugin folders"))) {
        a.settings.set("suite.install", "no");  // removed on purpose: the next start does not ask
        startJob(Job::Kind::Remove, {}, {});
      }
    }
    if (!leftFolder.empty()) {  // files Gridline leaves to the person: where they are
      ImGui::SameLine();
      if (ui::TextButton(tr(browserui::revealText()), false, 0, tr("Open the folder with the files Gridline left alone or set aside"))) browserui::revealInFileManager(a, leftFolder);
    }
  }
  if (!s.lastOutcome.empty()) {
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(theme::vec(P.textFaint), "%s", s.lastOutcome.c_str());
    ImGui::PopTextWrapPos();
  }
  if (!s.aside.empty()) {
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(theme::vec(P.textFaint), "%s", s.aside.c_str());
    ImGui::PopTextWrapPos();
  }
  ui::EndSection();
}

}  // namespace gl::suiteui
