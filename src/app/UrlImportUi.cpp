// Gridline - J-192: Import from URL popup, settings and hooks (see UrlImportUi.h).
#include "UrlImportUi.h"
#include "GridlineVersion.h"
#include "../core/HeldFeatures.h"
#include "../core/ThreadName.h"
#include "Keys.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <memory>
#include <mutex>
#include <thread>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/I18n.h"
#include "../core/MediaTools.h"
#include "../core/Platform.h"
#include "../core/PluginInfo.h"
#include "../core/PluginParams.h"
#include "../core/Settings.h"
#include "../core/Update.h"
#include "../core/UrlImport.h"
#include "../engine/ClipOps.h"
#include "../engine/Sample.h"
#include "../engine/Slicing.h"
#include "../host/net/Http.h"
#include "../packs/PacksUi.h"
#include "App.h"
#include "BrowserUi.h"
#include "CollabUi.h"
#include "DevSignal.h"
#include "DialogLayout.h"
#include "ProgressUi.h"
#include "Theme.h"
#include "Widgets.h"

namespace fs = std::filesystem;

namespace gl::urlimportui {

using i18n::tr;
using theme::pal;
namespace mt = gl::mediatools;
namespace ul = gl::urlimport;

namespace {

constexpr float kW = 520.0f;  // content width
constexpr int kMaxListRows = 6;

enum class Screen { Closed, Entry, Setup, Fetching, Preview, Importing, Error };

// Installing the missing tools on a worker thread.
struct SetupJob {
  std::atomic<int64_t> got{0}, total{-1};
  std::atomic<int> step{0};  // 0 yt-dlp, 1 ffmpeg
  std::atomic<bool> cancel{false}, done{false};
  std::mutex mu;
  std::string error;
};

// A browser folder's "Paste a link to download audio...": its own job, apart from the pop-up.
struct FolderDownload {
  std::shared_ptr<ul::Job> job;
  std::string folder, workDir;
  uint64_t toast = 0;  // the progress card's serial
};


struct State {
  Screen screen = Screen::Closed;
  bool openPopup = false;
  double shownAt = 0;
  char url[4096] = {};
  bool focusUrl = false;
  bool reloadUrl = false;  // the field shows `url` again (set from code while it is being edited)
  bool clipboardChecked = false;
  std::string urlHint;  // why the link is not accepted
  // tools
  mt::Tool yt, ff;
  std::shared_ptr<SetupJob> setup;
  bool fetchAfterSetup = false;
  // jobs
  std::shared_ptr<ul::Job> job;
  std::string workDir;
  // a browser folder's link download (independent of the pop-up's job)
  std::shared_ptr<FolderDownload> folderDl;
  std::string folderState;  // dev output: running / done <file> / cancelled / error <text>
  ul::Info info;
  std::vector<char> picked;  // playlist items to import
  int playlistMode = 0;      // 0 first item, 1 the items picked
  bool trimOn = false;
  char from[16] = "0:00", to[16] = "";
  std::string error, lead;
  std::string errorLog;  // the failed command and its error output (Copy details)
  double copiedAt = -10;
  Screen errorBack = Screen::Entry;
  std::string unblockError;    // macOS: a flagged tool that could not be made startable
  std::vector<std::string> js;  // "--js-runtimes deno:<path>" (YouTube), found with the tools
  // update: yt-dlp and ffmpeg (the start-up check behind the splash, on first use of the day,
  // Settings > Update now), in the background
  std::unique_ptr<mt::ToolsUpdater> upd;
  std::string updStatus;
  bool updChecked = false;
  // Settings: Reinstall the tools
  std::shared_ptr<SetupJob> reinstall;
  std::string reinstallStatus;
  // K-408: optional plugin target ("Load into <plugin>" vs clip / browser)
  Target target;
  int targetPlace = 0;  // 0 = Load into plugin, 1 = Clip on a new track, 2 = Browser only
  // K-408: last focused audio-loading plugin (for Ctrl+Shift+U while plugin window has focus)
  PluginTarget focusedPlugin;
  int focusedFrame = -10;
  // dev
  std::string fakeTool;  // GRIDLINE_URLIMPORT_FAKE_NET: offline tool setup (screenshots, tests)
  int fakeStepMs = 0;
  bool automated = false;
  bool allowNet = false;  // GRIDLINE_URLIMPORT_ALLOW_NET=1: a scripted run may download (end-to-end checks)
  std::string devClipboard;
  bool devClipboardSet = false;
};

State& S() {
  static State s;
  return s;
}

int64_t wallNow() { return static_cast<int64_t>(std::time(nullptr)); }

std::string mb(int64_t bytes) {
  char b[32];
  const double v = static_cast<double>(std::max<int64_t>(0, bytes));
  if (v < 1024.0 * 1024.0) std::snprintf(b, sizeof b, "%.0f KB", v / 1024.0);
  else std::snprintf(b, sizeof b, "%.1f MB", v / (1024.0 * 1024.0));
  return b;
}

bool usingFake() { return !S().fakeTool.empty(); }

mt::Search search() {
  if (usingFake()) return mt::Search{mt::installDir(), "", false};  // offline set-up: nothing else counts
  return mt::Search{mt::installDir(), mt::bundledDir(), true};
}

mt::Net net() {
  State& s = S();
  if (usingFake()) return mt::fakeNet(s.fakeTool, s.fakeStepMs);
  return mt::Net{http::fetcher(), http::downloader()};
}

std::string clipboardText() {
  State& s = S();
  if (s.devClipboardSet) return s.devClipboard;
  if (s.automated) return "";  // scripted runs never read the computer's clipboard
  const char* c = ImGui::GetClipboardText();
  return c ? std::string(c) : std::string();
}

void setUrl(const std::string& u) {
  State& s = S();
  std::snprintf(s.url, sizeof s.url, "%s", u.c_str());
  s.urlHint.clear();
  s.reloadUrl = true;
}

std::string workRoot() {
  std::error_code ec;
  fs::path t = fs::temp_directory_path(ec);
  if (ec) t = fs::u8path(platform::homeDir());
  return (t / ("gridline-url-import-" + std::to_string(platform::processId()))).u8string();
}

void showError(const std::string& error, const std::string& lead, Screen back, const std::string& log = "") {
  State& s = S();
  s.error = error;
  s.lead = lead;
  s.errorLog = log;
  s.errorBack = back;
  s.screen = Screen::Error;
  devsig::reach("urlimport-error");
  devsig::reach("urlimport-settled");  // (dev checks: a fetch or an import has ended, either way)
}

// Everything a report about a failed import needs, for the clipboard: the link, the programs used
// and the failed command with its error output.
std::string errorDetails() {
  const State& s = S();
  std::string d = "Gridline: Import from URL failed\n";
  d += "Link: " + std::string(s.url) + "\n";
  d += "yt-dlp: " + (s.yt.found() ? s.yt.path + " (" + mt::fromName(s.yt.from) + ")" : std::string("not found")) + "\n";
  d += "ffmpeg: " + (s.ff.found() ? s.ff.path + " (" + mt::fromName(s.ff.from) + ")" : std::string("not found")) + "\n";
  d += "JavaScript runtime: " + (s.js.size() == 2 ? s.js[1] : std::string("none found")) + "\n";
  d += "Error: " + s.error + "\n";
  if (!s.errorLog.empty()) d += "\n" + s.errorLog + "\n";
  return d;
}

void stopJobs() {
  State& s = S();
  if (s.job && !s.job->done) s.job->cancel = true;
  if (s.setup && !s.setup->done) s.setup->cancel = true;
}

void close() {
  State& s = S();
  stopJobs();
  s.job.reset();
  s.screen = Screen::Closed;
  ImGui::CloseCurrentPopup();
}

// ---- tools ----------------------------------------------------------------

void locate() {
  State& s = S();
  const mt::Search se = search();
  s.yt = mt::locateYtdlp(se);
  s.ff = mt::locateFfmpeg(se);
  if (usingFake()) {
    s.js.clear();
    return;
  }
  // macOS: the copies inside a downloaded app carry the quarantine flag, and the system stops
  // them when they start. Clear it (or use a copy without it).
  std::string e1, e2;
  s.yt = mt::unblock(s.yt, mt::installDir(), &e1);
  s.ff = mt::unblock(s.ff, mt::installDir(), &e2);
  s.unblockError = !e1.empty() ? e1 : e2;
  s.js = mt::jsRuntimeArgs();
}

// yt-dlp's command: the program, then the JavaScript runtime it should use.
std::vector<std::string> ytdlpArgv() {
  State& s = S();
  std::vector<std::string> a = s.yt.argv();
  a.insert(a.end(), s.js.begin(), s.js.end());
  return a;
}

// Installs yt-dlp and / or ffmpeg into Gridline's tools folder on a worker thread.
std::shared_ptr<SetupJob> launchInstall(bool needYt, bool needFf) {
  auto job = std::make_shared<SetupJob>();
  const mt::Net n = net();
  const std::string dir = mt::installDir();
  std::thread([job, needYt, needFf, n, dir] { gl::threads::setName("gl-urlimport");
    auto progress = [job](int64_t got, int64_t total) {
      job->got = got;
      job->total = total;
    };
    std::string err;
    if (needYt) {
      job->step = 0;
      const mt::InstallResult r = mt::installYtdlp(n, dir, progress, &job->cancel);
      if (!r.ok) err = "yt-dlp: " + r.error;
    }
    if (err.empty() && needFf && !job->cancel) {
      job->step = 1;
      job->got = 0;
      job->total = -1;
      const mt::InstallResult r = mt::installFfmpeg(n, dir, progress, &job->cancel, update::currentTarget());
      if (!r.ok) err = "ffmpeg: " + r.error;
    }
    {
      std::lock_guard<std::mutex> lk(job->mu);
      job->error = err;
    }
    job->done = true;
  }).detach();
  return job;
}

void startSetup() {
  State& s = S();
  s.setup = launchInstall(!s.yt.found(), !s.ff.found());
  s.screen = Screen::Setup;
  devsig::reach("urlimport-setup");
}

bool mayDownload() {
  const State& s = S();
  return !s.automated || usingFake() || s.allowNet;
}

// The tools are there (true), or are being set up / cannot be (false; the popup shows which).
bool toolsReady(App& a) {
  State& s = S();
  locate();
  if (s.yt.found() && s.ff.found()) return true;
  const bool overridden = std::getenv("GRIDLINE_YTDLP") || std::getenv("GRIDLINE_FFMPEG");
  if (overridden) {
    showError(std::string("GRIDLINE_YTDLP / GRIDLINE_FFMPEG do not point at a program: ") + (s.yt.found() ? "ffmpeg" : "yt-dlp"),
              tr("The downloader is not available. Point the variable at the program, or remove it to use Gridline's own copy."),
              Screen::Entry);
    return false;
  }
  if (!mayDownload()) {  // scripted runs never touch the network
    showError("yt-dlp or ffmpeg is missing and this run does not download" + (s.unblockError.empty() ? std::string() : ": " + s.unblockError),
              tr("The downloader is not available."), Screen::Entry);
    return false;
  }
  (void)a;
  startSetup();
  return false;
}

// The whole job's time limit: the start-up check and the daily one stop after it (nothing replaced).
constexpr double kToolsTimeout = 15 * 60.0;

// The copies Gridline keeps current, from where the tools are found (no macOS unblock copies here:
// that waits for an import).
mt::ToolsPlan toolsPlan() {
  const mt::Search se = search();
  return mt::planToolsUpdate(mt::locateYtdlp(se), mt::locateFfmpeg(se), mt::installDir(), GRIDLINE_VERSION, update::currentTarget());
}

// Starts updating yt-dlp and ffmpeg in the background. False when nothing is Gridline's to update
// or a job is running.
bool launchToolsUpdate(double timeout) {
  State& s = S();
  if (s.upd || s.reinstall) return false;
  const mt::ToolsPlan plan = toolsPlan();
  if (!plan.ytdlp && !plan.ffmpeg) return false;
  s.upd = std::make_unique<mt::ToolsUpdater>();
  s.upd->start(net(), plan, timeout);
  s.updChecked = true;  // one check a session is enough (the start-up one or the first import's)
  return true;
}

void maybeUpdate(App& a) {
  State& s = S();
  if (s.updChecked || s.upd || s.automated) return;
  s.updChecked = true;
  if (usingFake()) return;
  const int64_t last = static_cast<int64_t>(a.settings.getNumber("import.urlLastUpdateCheck"));
  if (!mt::updateDue(a.settings.getBool("import.urlAutoUpdate"), last, wallNow())) return;
  launchToolsUpdate(kToolsTimeout);
}

void collectUpdate(App& a) {
  State& s = S();
  if (!s.upd || !s.upd->finished()) return;
  const mt::ToolsResult r = s.upd->result();
  s.upd.reset();
  // A complete check is the day's; one that failed or stopped is tried again at the next start.
  if (r.complete()) a.settings.set("import.urlLastUpdateCheck", static_cast<double>(wallNow()));
  std::string lead;
  for (const mt::UpdateResult* u : {&r.ytdlp, &r.ffmpeg})
    if (!u->error.empty() && lead.empty()) lead = mt::setupLead(u->error);
  s.updStatus = r.summary() + (lead.empty() || r.timedOut ? std::string() : " " + lead);
  if ((r.ytdlp.updated || r.ffmpeg.updated) && s.screen != Screen::Importing && s.screen != Screen::Fetching) locate();
  if (s.automated) std::printf("media tools: %s\n", r.summary().c_str());
  devsig::reach("urlimport-updated");
}

// Settings: Update now. yt-dlp's newest release (checked against its SHA2-256SUMS) and the newest
// Gridline release's ffmpeg (checked against Gridline's SHA256SUMS), each run once before it is
// used, into Gridline's own tools folder (the copy inside the app is never changed).
void startUpdateNow(App& a) {
  State& s = S();
  if (s.upd || s.reinstall || !mayDownload()) return;
  s.updStatus.clear();
  s.reinstallStatus.clear();
  if (!launchToolsUpdate(0)) {
    s.updStatus = tr("Nothing to update: Gridline updates only its own copies of yt-dlp and FFmpeg.");
    devsig::reach("urlimport-updated");
  }
  (void)a;
}

// Settings: Set up now (what is missing) / Reinstall the tools (yt-dlp, and ffmpeg unless the
// app's own copy is used) into Gridline's tools folder.
void startReinstall(App& a, bool all) {
  State& s = S();
  if (s.reinstall || s.upd || !mayDownload()) return;
  locate();
  const bool needYt = all || !s.yt.found();
  const bool needFf = all ? s.ff.from != mt::From::Bundled && s.ff.from != mt::From::Override : !s.ff.found();
  s.reinstallStatus.clear();
  s.updStatus.clear();
  a.settings.set("import.urlLastUpdateCheck", static_cast<double>(wallNow()));
  s.reinstall = launchInstall(needYt, needFf);
}

void collectReinstall() {
  State& s = S();
  if (!s.reinstall || !s.reinstall->done) return;
  std::string err;
  {
    std::lock_guard<std::mutex> lk(s.reinstall->mu);
    err = s.reinstall->error;
  }
  s.reinstall.reset();
  if (s.screen == Screen::Closed) locate();
  if (err.empty()) s.reinstallStatus = tr("The tools are installed and checked");
  else s.reinstallStatus = std::string(tr("Could not install the tools: ")) + err + ". " + mt::setupLead(err);
  devsig::reach("urlimport-reinstalled");
}

// ---- actions ----------------------------------------------------------------

void fetch(App& a) {
  State& s = S();
  std::string why;
  std::string u = s.url;
  while (!u.empty() && (u.back() == ' ' || u.back() == '\n')) u.pop_back();
  while (!u.empty() && u.front() == ' ') u.erase(u.begin());
  setUrl(u);
  if (!ul::validUrl(u, &why)) {
    s.urlHint = tr(why.c_str());
    return;
  }
  if (!toolsReady(a)) {
    s.fetchAfterSetup = s.screen == Screen::Setup;
    return;
  }
  maybeUpdate(a);
  s.workDir = workRoot();
  std::error_code ec;
  fs::remove_all(fs::u8path(s.workDir) / "info", ec);
  devsig::forget("urlimport-settled");
  s.job = ul::startFetch(ul::Tools{ytdlpArgv(), s.ff.path}, u, (fs::u8path(s.workDir) / "info").u8string());
  s.screen = Screen::Fetching;
}

void paste() {
  State& s = S();
  const std::string t = clipboardText();
  const std::string l = ul::linkInText(t);
  if (!l.empty()) setUrl(l);
  else s.urlHint = tr("The clipboard holds no link");
  s.focusUrl = true;
}

std::vector<ul::Request> requests() {
  State& s = S();
  std::vector<ul::Request> out;
  ul::Trim trim;
  if (s.trimOn && !s.info.playlist) {
    trim.start = std::max(0.0, ul::parseTime(s.from));
    const double e = ul::parseTime(s.to);
    trim.end = e > trim.start ? e : -1;
  }
  if (!s.info.playlist) {
    ul::Request r;
    r.item.title = s.info.title;
    r.item.uploader = s.info.uploader;
    r.item.url = s.info.url;
    r.item.duration = s.info.duration;
    r.site = s.info.site;
    r.trim = trim;
    out.push_back(r);
    return out;
  }
  for (size_t i = 0; i < s.info.entries.size(); ++i) {
    if (s.playlistMode == 0 ? i != 0 : !(i < s.picked.size() && s.picked[i])) continue;
    ul::Request r;
    r.item = s.info.entries[i];
    if (r.item.uploader.empty()) r.item.uploader = s.info.uploader;
    r.site = s.info.site;
    out.push_back(r);
  }
  return out;
}

void startImport(App& a) {
  State& s = S();
  const auto reqs = requests();
  if (reqs.empty()) return;
  if (!toolsReady(a)) return;
  devsig::forget("urlimport-settled");
  s.job = ul::startImport(ul::Tools{ytdlpArgv(), s.ff.path}, reqs, (fs::u8path(s.workDir) / "items").u8string());
  s.screen = Screen::Importing;
  devsig::reach("urlimport-importing");
}

int freeTrack(const Song& x, const std::vector<int>& taken) {
  for (int t = 0; t < kMaxPlaylistTracks; ++t) {
    bool used = std::find(taken.begin(), taken.end(), t) != taken.end();
    for (const auto& c : x.playlist) used = used || c.track == t;
    if (!used) return t;
  }
  return 0;
}

bool moveFile(const fs::path& from, const fs::path& to) {
  std::error_code ec;
  fs::rename(from, to, ec);
  if (!ec) return true;
  fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);  // another volume
  if (ec) return false;
  fs::remove(from, ec);
  return true;
}

// Results into the project: the files into Imported/, one undo step for the clips.
void finishImport(App& a, const std::vector<ul::Result>& results) {
  const std::string dir = importedDir(a);
  std::error_code ec;
  fs::create_directories(fs::u8path(dir), ec);
  struct Placed {
    std::string path, name;
  };
  std::vector<Placed> placed;
  for (const auto& r : results) {
    const std::string title = r.request.item.title.empty() ? std::string("Imported audio") : r.request.item.title;
    const std::string dest = ul::uniquePath(dir, ul::safeFileName(title), ".wav");
    if (!moveFile(fs::u8path(r.wav), fs::u8path(dest))) {
      a.notify("Could not save " + fs::u8path(dest).filename().u8string(), true, dest);
      continue;
    }
    ul::Source src;
    src.title = title;
    src.uploader = r.request.item.uploader;
    src.site = r.request.site.empty() ? ul::hostOf(r.request.item.url) : r.request.site;
    src.url = r.request.item.url;
    src.duration = r.request.item.duration;
    ul::writeSource(dest, src);
    placed.push_back({dest, title});
  }
  fs::remove_all(fs::u8path(S().workDir) / "items", ec);
  if (placed.empty()) return;
  State& st = S();
  // K-408: when targeted at a plugin and "Load into <plugin>" is chosen, pass the imported WAV
  // straight into that plugin's native load path (preserving auto-chop, deck selection, undo,
  // collab file sharing via Imported/ and the sidecar .source.json metadata).
  if (st.target.load && st.targetPlace == 0) {
    for (const auto& p : placed) sampleCache().get(p.path);
    // The plugin's own load path, as its Load button and a dropped file use it; everything it
    // changes (several files, a renamed channel) is one undo step.
    const std::string what = std::string(tr("Import from URL")) + (st.target.label.empty() ? "" : ": " + st.target.label);
    a.doc.beginGroup(what);
    if (st.target.multiFile) {
      for (const auto& p : placed) st.target.load(a, p.path, p.name);
    } else {
      st.target.load(a, placed.front().path, placed.front().name);
    }
    a.doc.endGroup();
    a.syncEngine();
    const std::string first = fs::u8path(placed.front().path).filename().u8string();
    const std::string tgt = st.target.label.empty() ? std::string(tr("plugin")) : st.target.label;
    if (placed.size() == 1 || !st.target.multiFile)
      a.notify("Imported " + first + " into " + tgt, false, placed.front().path);
    else
      a.notify("Imported " + std::to_string(placed.size()) + " files into " + tgt, false, dir);
    a.uiSound(uisound::Event::Import);
    return;
  }
  const bool clips = st.target.load ? (st.targetPlace == 1) : (static_cast<int>(a.settings.getNumber("import.urlPlacement")) == 0);
  // A collaborative project shares only the files the project refers to: "browser only" still
  // adds a channel for each file (no clip), so the file joins the project audio for everyone.
  const bool channels = clips || collabui::active(a);
  if (channels) {
    for (const auto& p : placed) sampleCache().get(p.path);  // decoded before the edit (clip lengths)
    const Tick at = static_cast<Tick>(std::max(0.0, a.engine.mode() == PlayMode::Song ? a.engine.position() : 0.0));
    a.doc.editSong(placed.size() == 1 ? "import from URL" : "import from URL (" + std::to_string(placed.size()) + " items)", [&](Song& x) {
      std::vector<int> taken;
      for (const auto& p : placed) {
        Channel c;
        c.id = x.allocateId();
        c.name = p.name;
        c.color = 0x8A9BA8;
        c.plugin = defaultPluginState("gl.sampler");
        c.plugin.data = p.path;
        c.mixerTrack = x.masterId();
        x.channels.push_back(c);
        if (!clips) continue;
        Clip k;
        k.id = x.allocateId();
        k.kind = ClipKind::Audio;
        k.source = c.id;
        k.track = freeTrack(x, taken);
        taken.push_back(k.track);
        k.start = at;
        if (static_cast<int>(x.tracks.size()) <= k.track) x.tracks.resize(static_cast<size_t>(k.track) + 1);
        x.playlist.push_back(k);
        x.playlist.back().length = audioClipNaturalLength(x, x.playlist.back());
      }
    });
    if (clips) a.showPlaylist = true;
    a.syncEngine();
  }
  a.showBrowser = true;
  const std::string first = fs::u8path(placed.front().path).filename().u8string();
  const char* where = clips ? " as an audio clip" : channels ? " into the project audio (a channel, no clip)" : " into the browser (Imported)";
  const char* wheres = clips ? " as audio clips" : channels ? " into the project audio (channels, no clips)" : " into the browser (Imported)";
  if (placed.size() == 1)
    a.notify("Imported " + first + where, false, placed.front().path);
  else
    a.notify("Imported " + std::to_string(placed.size()) + " files" + wheres, false, dir);
  a.uiSound(uisound::Event::Import);
}

// YouTube gives its full list of formats only to a downloader with a JavaScript runtime: a failure
// there without one says so.
std::string withRuntimeHint(const std::string& lead) {
  const State& s = S();
  const std::string h = ul::hostOf(s.url);
  const bool youtube = h == "youtube.com" || h == "youtu.be" || h == "m.youtube.com" || h == "music.youtube.com";
  if (!youtube || !s.js.empty() || usingFake()) return lead;
  return lead + " " + tr("No JavaScript runtime was found: installing deno or Node.js helps the downloader with YouTube.");
}

// A browser folder's link download: its progress card, then its outcome. Runs every frame, also
// while the Import from URL pop-up is closed.
void pollFolderDownload(App& a) {
  State& s = S();
  if (!s.folderDl) return;
  FolderDownload& fd = *s.folderDl;
  Toast* card = nullptr;
  for (Toast& t : a.toasts)
    if (t.serial == fd.toast) card = &t;
  if (!fd.job->done) {
    if (card) {
      const ul::Phase ph = fd.job->get();
      std::string line = ph == ul::Phase::Converting ? tr("Converting to MP3") : tr("Downloading audio from the link");
      const double f = fd.job->fraction.load();
      if (f >= 0) {
        char b[32];
        std::snprintf(b, sizeof b, "  %d%%", static_cast<int>(std::lround(f * 100)));
        line += b;
      }
      card->text = line;
      card->until = a.now + 30;  // stays while the download runs (the actions offer Cancel)
    }
    return;
  }
  ul::Phase end = fd.job->get();
  std::string error, lead, log;
  std::vector<ul::Result> results;
  {
    std::lock_guard<std::mutex> lk(fd.job->mu);
    results = fd.job->results;
    error = fd.job->error;
    lead = fd.job->lead;
    log = fd.job->log;
  }
  const std::string folder = fd.folder;
  const std::string workDir = fd.workDir;
  const uint64_t toastSerial = fd.toast;
  s.folderDl.reset();
  std::error_code ec;
  fs::remove_all(fs::u8path(workDir), ec);
  if (card) {  // the progress card goes: the outcome is a plain notification
    a.toasts.erase(std::remove_if(a.toasts.begin(), a.toasts.end(), [&](const Toast& t) { return t.serial == toastSerial; }), a.toasts.end());
  }
  if (end == ul::Phase::Done) {
    const std::string path = results.empty() ? std::string() : results[0].wav;
    const std::string name = path.empty() ? std::string() : fs::u8path(path).filename().u8string();
    s.folderState = "done " + path;
    if (name.empty()) a.notify("Downloaded the audio into the folder", false, path);
    else a.notify("Downloaded into the folder: " + name, false, path);
    a.uiSound(uisound::Event::Import);
    browserui::refreshFolderListings(a);
    devsig::reach("urlimport-folder-done");
  } else if (end == ul::Phase::Cancelled) {
    s.folderState = "cancelled";
    a.notify("Download cancelled");
    devsig::reach("urlimport-folder-cancelled");
  } else {
    s.folderState = "error " + error;
    a.notify(lead.empty() ? error : lead, true, log.empty() ? folder : error + "\n" + log);
    devsig::reach("urlimport-folder-error");
  }
}

void poll(App& a) {
  State& s = S();
  collectUpdate(a);
  collectReinstall();
  pollFolderDownload(a);
  if (s.setup && s.setup->done) {
    std::string err;
    {
      std::lock_guard<std::mutex> lk(s.setup->mu);
      err = s.setup->error;
    }
    const bool cancelled = s.setup->cancel.load();
    s.setup.reset();
    locate();
    if (cancelled) {
      s.screen = Screen::Entry;
    } else if (!err.empty() || !s.yt.found() || !s.ff.found()) {
      const std::string e = err.empty() ? (s.unblockError.empty() ? std::string("the tools could not be set up") : s.unblockError) : err;
      showError(e, std::string(tr("The downloader could not be set up.")) + " " + mt::setupLead(e), Screen::Entry);
    } else {
      s.screen = Screen::Entry;
      if (s.fetchAfterSetup) {
        s.fetchAfterSetup = false;
        fetch(a);
      }
    }
  }
  if (!s.job || !s.job->done) return;
  const ul::Phase ph = s.job->get();
  std::vector<ul::Result> results;
  std::string error, lead, log;
  ul::Info info;
  {
    std::lock_guard<std::mutex> lk(s.job->mu);
    results = s.job->results;
    error = s.job->error;
    lead = s.job->lead;
    log = s.job->log;
    info = s.job->info;
  }
  const bool fetching = s.screen == Screen::Fetching;
  s.job.reset();
  if (fetching) {
    if (ph == ul::Phase::Done) {
      s.info = info;
      s.picked.assign(s.info.entries.size(), 1);
      s.playlistMode = 0;
      s.trimOn = false;
      std::snprintf(s.from, sizeof s.from, "0:00");
      std::snprintf(s.to, sizeof s.to, "%s", s.info.duration > 0 ? ul::formatTime(s.info.duration).c_str() : "");
      s.screen = Screen::Preview;
      devsig::reach("urlimport-preview");
      devsig::reach("urlimport-settled");
    } else if (ph == ul::Phase::Cancelled) {
      s.screen = Screen::Entry;
      devsig::reach("urlimport-settled");
    } else {
      showError(error, withRuntimeHint(lead), Screen::Entry, log);
    }
    return;
  }
  if (!results.empty()) finishImport(a, results);
  if (ph == ul::Phase::Done) {
    devsig::reach("urlimport-done");
    devsig::reach("urlimport-settled");
    close();
  } else if (ph == ul::Phase::Cancelled) {
    s.screen = Screen::Preview;
    devsig::reach("urlimport-cancelled");
    devsig::reach("urlimport-settled");
  } else {
    showError(error, withRuntimeHint(lead), Screen::Preview, log);
  }
}

// ---- drawing ----------------------------------------------------------------

void title(App& a, const char* t) {
  ImGui::PushFont(a.fontBold, theme::kFontTitle);
  ImGui::TextUnformatted(t);
  ImGui::PopFont();
}

void wrapped(const std::string& t, ImU32 col) {
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + kW);
  ImGui::TextColored(theme::vec(col), "%s", t.c_str());
  ImGui::PopTextWrapPos();
}

float buttonW(const char* label) { return std::max(88.0f, ImGui::CalcTextSize(tr(label)).x + 2 * theme::kS4); }

void rightAlign(float width) { ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), ImGui::GetCursorPosX() + kW - width)); }

void bar(float f, bool indeterminate) {
  const auto& P = pal();
  const ImVec2 q = ImGui::GetCursorScreenPos();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(q, ImVec2(q.x + kW, q.y + 4), P.surface950, 2);
  if (indeterminate) {  // a moving segment
    const float t = static_cast<float>(std::fmod(ImGui::GetTime() * 0.6, 1.0));
    const float x0 = q.x + (kW + 120) * t - 120;
    dl->AddRectFilled(ImVec2(std::max(q.x, x0), q.y), ImVec2(std::min(q.x + kW, x0 + 120), q.y + 4), P.accent, 2);
  } else {
    dl->AddRectFilled(q, ImVec2(q.x + kW * std::clamp(f, 0.0f, 1.0f), q.y + 4), P.accent, 2);
  }
  ImGui::Dummy(ImVec2(kW, 4));
}

void rightsNote() {
  ImGui::Dummy(ImVec2(0, theme::kS1));
  wrapped(tr("Import only media you have the rights to use. Gridline does not sign in to sites or get around copy protection."), pal().textFaint);
}

void urlRow(App& a, bool enabled) {
  State& s = S();
  const float pasteW = buttonW("Paste"), fetchW = buttonW("Fetch");
  ImGui::BeginDisabled(!enabled);
  ImGui::SetNextItemWidth(kW - pasteW - fetchW - 2 * theme::kS2);
  if (s.focusUrl) {
    ImGui::SetKeyboardFocusHere();
    s.focusUrl = false;
  }
  if (s.reloadUrl) {  // an active field keeps its own copy of the text: hand it the new one
    s.reloadUrl = false;
    if (ImGuiInputTextState* st = ImGui::GetInputTextState(ImGui::GetID("##url"))) st->ReloadUserBufAndMoveToEnd();
  }
  const bool enter = ImGui::InputTextWithHint("##url", "https://...", s.url, sizeof s.url, ImGuiInputTextFlags_EnterReturnsTrue);
  if (ImGui::IsItemEdited()) s.urlHint.clear();
  ui::FocusRing();
  ImGui::SameLine(0, theme::kS2);
  if (ui::TextButton("Paste", false, pasteW, "Paste a link from the clipboard")) paste();
  ImGui::SameLine(0, theme::kS2);
  const bool go = ui::PrimaryButton("Fetch", fetchW, "Read the link: title, length, playlist items");
  ImGui::EndDisabled();
  if (enabled && (enter || go)) fetch(a);
}

void drawEntry(App& a) {
  State& s = S();
  const auto& P = pal();
  const std::string heading = s.target.load && !s.target.label.empty()
                                  ? std::string(tr("Import from URL")) + "  \xC2\xB7  " + s.target.label
                                  : std::string(tr("Import from URL"));
  title(a, heading.c_str());
  wrapped(s.target.load ? tr("A link to a video or audio page. Its best audio is imported as a lossless WAV and loaded directly into this plugin.")
                        : tr("A link to a video or audio page (most video and music sites). Its best audio is imported as a lossless WAV."),
          P.textDim);
  ImGui::Dummy(ImVec2(0, theme::kS2));
  urlRow(a, true);
  if (!s.urlHint.empty()) wrapped(s.urlHint, P.danger);
  rightsNote();
  ImGui::Dummy(ImVec2(kW, theme::kS2));
  const float w = buttonW("Close");
  rightAlign(w);
  if (ui::TextButton("Close", false, w) || ::gl::keys::escapePressed()) close();
}

void drawSetup(App& a) {
  State& s = S();
  const auto& P = pal();
  title(a, tr("Import from URL"));
  ImGui::Dummy(ImVec2(0, theme::kS2));
  urlRow(a, false);
  ImGui::Dummy(ImVec2(0, theme::kS2));
  const progui::Fake* fk = progui::fake("urlsetup");  // (tests: a stand-in setup)
  const int64_t total = fk ? 84000000 : s.setup->total.load();
  const int64_t got = fk ? static_cast<int64_t>(fk->frac * static_cast<double>(total)) : s.setup->got.load();
  const int step = fk ? 0 : s.setup->step.load();
  std::string line = tr("Setting up the downloader (once)...");
  line += "  ";
  line += step == 0 ? "yt-dlp" : "ffmpeg";
  ui::TextFit(line.c_str(), kW - 130, P.textDim);
  // 0.7.8: the amount right-aligned in its field (cut when wider): the window keeps its width.
  ImGui::SameLine(ImGui::GetCursorPosX() + kW - 120);
  ImGui::PushFont(a.fontMono, theme::kFontLabel);
  const std::string amount = total > 0 ? mb(got) + " / " + mb(total) : mb(got);
  progui::RightField(amount.c_str(), 120, P.textFaint);
  ImGui::PopFont();
  bar(total > 0 ? static_cast<float>(static_cast<double>(got) / static_cast<double>(total)) : 0.0f, total <= 0);
  rightsNote();
  ImGui::Dummy(ImVec2(kW, theme::kS2));
  const float w = buttonW("Cancel");
  rightAlign(w);
  if ((ui::TextButton("Cancel", false, w) || ::gl::keys::escapePressed()) && s.setup) {
    s.setup->cancel = true;
    s.fetchAfterSetup = false;
  }
}

void drawFetching(App& a) {
  State& s = S();
  const auto& P = pal();
  title(a, tr("Import from URL"));
  ImGui::Dummy(ImVec2(0, theme::kS2));
  urlRow(a, false);
  ImGui::Dummy(ImVec2(0, theme::kS2));
  const int dots = static_cast<int>(ImGui::GetTime() * 3.0) % 4;
  ImGui::TextColored(theme::vec(P.textDim), "%s%s", tr("Reading the link"), std::string(static_cast<size_t>(dots), '.').c_str());
  bar(0, true);
  rightsNote();
  ImGui::Dummy(ImVec2(kW, theme::kS2));
  const float w = buttonW("Cancel");
  rightAlign(w);
  if ((ui::TextButton("Cancel", false, w) || ::gl::keys::escapePressed()) && s.job) s.job->cancel = true;
}

// Title, uploader / site / length of what the link holds.
void infoCard(App& a) {
  State& s = S();
  const auto& P = pal();
  const ul::Info& in = s.info;
  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::vec(P.surface950));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(theme::kS3, theme::kS2));
  ImGui::BeginChild("##card", ImVec2(kW, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_AutoResizeY);
  const float inner = kW - 2 * theme::kS3;
  ImGui::PushFont(a.fontBold, theme::kFontBody);
  ui::TextFit(in.title.c_str(), inner, P.text);
  ImGui::PopFont();
  std::string sub;
  auto add = [&](const std::string& part) {
    if (part.empty()) return;
    if (!sub.empty()) sub += "  \xC2\xB7  ";
    sub += part;
  };
  add(in.uploader);
  add(in.site.empty() ? ul::hostOf(in.url) : in.site);
  if (in.playlist) {
    char b[64];
    std::snprintf(b, sizeof b, tr("Playlist, %d items"), static_cast<int>(in.entries.size()));
    add(b);
  } else if (in.duration > 0) {
    add(ul::formatTime(in.duration));
  }
  ui::TextFit(sub.c_str(), inner, P.textDim);
  ImGui::PushFont(a.fontMono, theme::kFontLabel);
  ui::PathFit(in.url.c_str(), inner, P.textFaint);
  ImGui::PopFont();
  ImGui::EndChild();
  ImGui::PopStyleVar();
  ImGui::PopStyleColor();
}

void formLabel(const char* t, float col) {
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(theme::vec(pal().textDim), "%s", tr(t));
  ImGui::SameLine(col);
}

void drawPreview(App& a) {
  State& s = S();
  const auto& P = pal();
  const std::string heading = s.target.load && !s.target.label.empty()
                                  ? std::string(tr("Import from URL")) + "  \xC2\xB7  " + s.target.label
                                  : std::string(tr("Import from URL"));
  title(a, heading.c_str());
  ImGui::Dummy(ImVec2(0, theme::kS2));
  urlRow(a, true);
  if (s.screen != Screen::Preview) return;  // Fetch again was pressed
  if (!s.urlHint.empty()) wrapped(s.urlHint, P.danger);
  ImGui::Dummy(ImVec2(0, theme::kS1));
  ui::BeginDialogBody("##pvbody", 1);  // a long playlist scrolls; the buttons stay on screen
  infoCard(a);
  ImGui::Dummy(ImVec2(0, theme::kS2));
  const char* labels[] = {"Place", "Items", "Range"};
  const float col = ImGui::GetCursorPosX() + ui::FormColumn(labels, 3, 72, 140);
  // Where it goes.
  formLabel("Place", col);
  if (s.target.load) {
    const std::string plugLabel = s.target.label.empty() ? std::string(tr("This plugin")) : s.target.label;
    const char* places[] = {plugLabel.c_str(), i18n::N_("Clip on a new track"), i18n::N_("Browser only")};
    const char* placeHints[] = {i18n::N_("Load the imported WAV straight into this plugin, keeping its file in the project's Imported folder"),
                                i18n::N_("An audio clip on a new playlist track at the playhead, and the file in the browser"),
                                collabui::active(a) ? i18n::N_("No clip: the file joins the shared project audio as a channel")
                                                    : i18n::N_("Only the file, in the browser's Imported folder")};
    ui::Segmented("##place", places, 3, &s.targetPlace, 120, 0, placeHints);
  } else {
    int place = std::clamp(static_cast<int>(a.settings.getNumber("import.urlPlacement")), 0, 1);
    const char* places[] = {i18n::N_("Clip on a new track"), i18n::N_("Browser only")};
    const char* placeHints[] = {i18n::N_("An audio clip on a new playlist track at the playhead, and the file in the browser"),
                                collabui::active(a) ? i18n::N_("No clip: the file joins the shared project audio as a channel")
                                                    : i18n::N_("Only the file, in the browser's Imported folder")};
    if (ui::Segmented("##place", places, 2, &place, 150, 0, placeHints)) a.settings.set("import.urlPlacement", place);
  }
  if (s.info.playlist) {
    formLabel("Items", col);
    const char* modes[] = {i18n::N_("First item"), i18n::N_("Choose items")};
    ui::Segmented("##plmode", modes, 2, &s.playlistMode, 150);
    if (s.playlistMode == 1) {
      const float rowH = ImGui::GetFrameHeightWithSpacing();
      const int rows = std::min<int>(kMaxListRows, static_cast<int>(s.info.entries.size()));
      ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::vec(P.surface950));
      ImGui::BeginChild("##items", ImVec2(kW, rowH * static_cast<float>(rows) + 2 * ImGui::GetStyle().WindowPadding.y),
                        ImGuiChildFlags_Borders);
      for (size_t i = 0; i < s.info.entries.size(); ++i) {
        const ul::Item& it = s.info.entries[i];
        ImGui::PushID(static_cast<int>(i));
        bool on = i < s.picked.size() && s.picked[i];
        if (ImGui::Checkbox("##pick", &on) && i < s.picked.size()) s.picked[i] = on ? 1 : 0;
        ImGui::SameLine(0, theme::kS2);
        const std::string len = it.duration > 0 ? ul::formatTime(it.duration) : std::string();
        const float lenW = len.empty() ? 0.0f : ImGui::CalcTextSize(len.c_str()).x + theme::kS3;
        ImGui::AlignTextToFramePadding();
        char num[24];
        std::snprintf(num, sizeof num, "%zu.", i + 1);
        ImGui::TextColored(theme::vec(P.textFaint), "%s", num);
        ImGui::SameLine(0, theme::kS1);
        const float w = std::max(40.0f, ImGui::GetContentRegionAvail().x - lenW);
        ui::TextFit(it.title.c_str(), w, P.text, true);
        if (!len.empty()) {
          ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - lenW + theme::kS3);
          ImGui::AlignTextToFramePadding();
          ImGui::TextColored(theme::vec(P.textDim), "%s", len.c_str());
        }
        ImGui::PopID();
      }
      ImGui::EndChild();
      ImGui::PopStyleColor();
      int n = 0;
      for (char c : s.picked) n += c ? 1 : 0;
      char b[64];
      std::snprintf(b, sizeof b, tr("%d of %d chosen"), n, static_cast<int>(s.picked.size()));
      ImGui::AlignTextToFramePadding();
      ImGui::TextColored(theme::vec(P.textFaint), "%s", b);
      ImGui::SameLine();
      if (ui::TextButton("All", false)) std::fill(s.picked.begin(), s.picked.end(), 1);
      ImGui::SameLine(0, theme::kS1);
      if (ui::TextButton("None", false)) std::fill(s.picked.begin(), s.picked.end(), 0);
    }
  } else {
    formLabel("Range", col);
    ImGui::Checkbox(tr("Only part"), &s.trimOn);
    ui::Hint("Import only a time range (minutes:seconds)");
    if (s.trimOn) {
      ImGui::SameLine(0, theme::kS3);
      ImGui::AlignTextToFramePadding();
      ImGui::TextColored(theme::vec(P.textDim), "%s", tr("from"));
      ImGui::SameLine(0, theme::kS1);
      ImGui::SetNextItemWidth(72);
      ImGui::InputText("##from", s.from, sizeof s.from);
      ImGui::SameLine(0, theme::kS2);
      ImGui::TextColored(theme::vec(P.textDim), "%s", tr("to"));
      ImGui::SameLine(0, theme::kS1);
      ImGui::SetNextItemWidth(72);
      ImGui::InputTextWithHint("##to", tr("end"), s.to, sizeof s.to);
    }
  }
  // What import will do.
  bool ok = true;
  std::string note;
  if (s.trimOn && !s.info.playlist) {
    const double f = ul::parseTime(s.from), t = ul::parseTime(s.to);
    if (f < 0 || (s.to[0] && t < 0)) ok = false, note = tr("Times are minutes:seconds, like 1:30");
    else if (s.to[0] && t <= f) ok = false, note = tr("The end must come after the start");
    else if (s.info.duration > 0 && f >= s.info.duration) ok = false, note = tr("The start is past the end of the media");
  }
  const size_t count = requests().size();
  if (ok && count == 0) ok = false, note = tr("Choose at least one item");
  ImGui::Dummy(ImVec2(0, theme::kS1));
  if (!note.empty()) wrapped(note, P.danger);
  else wrapped(tr("Saved as 32-bit float WAV at the source's sample rate, in the project's Imported folder."), P.textFaint);
  rightsNote();
  ui::EndDialogBody();
  ImGui::Dummy(ImVec2(kW, theme::kS2));
  const float wc = buttonW("Cancel"), wi = buttonW("Import");
  rightAlign(wc + wi + theme::kS2);
  const bool cancel = ui::TextButton("Cancel", false, wc) || ::gl::keys::escapePressed();
  ImGui::SameLine(0, theme::kS2);
  ImGui::BeginDisabled(!ok);
  const bool go = ui::PrimaryButton("Import", wi);
  ImGui::EndDisabled();
  if (cancel) close();
  else if (go && ok) startImport(a);
}

void drawImporting(App& a) {
  State& s = S();
  const auto& P = pal();
  title(a, tr("Import from URL"));
  ImGui::Dummy(ImVec2(0, theme::kS1));
  const progui::Fake* fk = progui::fake("urlimport");  // (tests: a stand-in download)
  if (!s.job && !fk) return;
  const ul::Phase ph = fk ? ul::Phase::Downloading : s.job->get();
  const int item = fk ? static_cast<int>(fk->frac * 11.0) : s.job->item.load(), items = fk ? 12 : s.job->items.load();
  std::string detail, name;
  if (fk) {
    name = fk->text;
    detail = mb(static_cast<int64_t>(fk->frac * 312000000.0)) + " / " + mb(312000000);
  } else {
    {
      std::lock_guard<std::mutex> lk(s.job->mu);
      detail = s.job->detail;
    }
    const auto reqs = requests();
    if (item >= 0 && item < static_cast<int>(reqs.size())) name = reqs[static_cast<size_t>(item)].item.title;
  }
  std::string line = ph == ul::Phase::Converting ? tr("Converting to WAV") : tr("Downloading the best audio");
  if (const int attempt = fk ? (fk->stalled ? 2 : 1) : s.job->attempt.load(); attempt > 1 && ph == ul::Phase::Downloading) {
    char b[64];
    std::snprintf(b, sizeof b, tr(", trying again (%d of %d)"), attempt, ul::Limits{}.downloadTries);
    line += b;
  }
  if (items > 1) {
    char b[48];
    std::snprintf(b, sizeof b, "  (%d / %d)", item + 1, items);
    line += b;
  }
  // 0.7.8: the name and the step cut to their room, the amount right-aligned in its field (cut
  // when wider): the window keeps its size while they change.
  ImGui::PushFont(a.fontBold, theme::kFontBody);
  progui::Line(name.c_str(), kW, P.text);
  ImGui::PopFont();
  ui::TextFit(line.c_str(), kW - 140, P.textDim);
  if (!detail.empty() && ph == ul::Phase::Downloading) {
    ImGui::SameLine(ImGui::GetCursorPosX() + kW - 130);
    ImGui::PushFont(a.fontMono, theme::kFontLabel);
    progui::RightField(detail.c_str(), 130, P.textFaint);
    ImGui::PopFont();
  }
  const double f = fk ? fk->frac : s.job->fraction.load();
  bar(static_cast<float>(f), f < 0);
  rightsNote();
  ImGui::Dummy(ImVec2(kW, theme::kS2));
  const float w = buttonW("Cancel");
  rightAlign(w);
  if ((ui::TextButton("Cancel", false, w) || ::gl::keys::escapePressed()) && s.job) s.job->cancel = true;
}

void drawError(App& a) {
  State& s = S();
  const auto& P = pal();
  title(a, tr("Could not import"));
  ImGui::Dummy(ImVec2(0, theme::kS1));
  if (!s.lead.empty()) wrapped(tr(s.lead.c_str()), P.text);
  if (!s.error.empty()) {
    ImGui::PushFont(a.fontMono, theme::kFontLabel);
    wrapped(s.error, P.danger);
    ImGui::PopFont();
  }
  if (S().errorBack == Screen::Entry && (!s.yt.found() || !s.ff.found()) && s.lead.find("yourself") == std::string::npos)
    wrapped(mt::systemPackagesHint(), P.textDim);
  ImGui::Dummy(ImVec2(kW, theme::kS2));
  const float wd = buttonW("Copy details"), wb = buttonW("Back"), wc = buttonW("Close");
  const float x0 = ImGui::GetCursorPosX();
  if (ui::TextButton("Copy details", false, wd, "Copy the link, the programs used and their error output, for a bug report")) {
    ImGui::SetClipboardText(errorDetails().c_str());
    s.copiedAt = ImGui::GetTime();
  }
  if (ImGui::GetTime() - s.copiedAt < 2.0) {
    ImGui::SameLine(0, theme::kS2);
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::vec(P.textDim), "%s", tr("Copied"));
  }
  ImGui::SameLine();
  ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), x0 + kW - (wb + wc + theme::kS2)));
  const bool back = ui::TextButton("Back", false, wb);
  ImGui::SameLine(0, theme::kS2);
  const bool cl = ui::PrimaryButton("Close", wc) || ::gl::keys::escapePressed();
  if (back) {
    s.screen = s.errorBack;
    s.focusUrl = s.errorBack == Screen::Entry;
  } else if (cl) {
    close();
  }
}

void readEnv() {
  State& s = S();
  if (const char* f = std::getenv("GRIDLINE_URLIMPORT_FAKE_NET"); f && *f) s.fakeTool = f;
  if (const char* d = std::getenv("GRIDLINE_URLIMPORT_FAKE_STEP_MS"); d && *d) s.fakeStepMs = std::atoi(d);
  if (const char* n = std::getenv("GRIDLINE_URLIMPORT_ALLOW_NET"); n && std::strcmp(n, "1") == 0) s.allowNet = true;
}

}  // namespace

std::string importedDir(const App& a) {
  if (!a.projectPath.empty()) return (fs::u8path(a.projectPath).parent_path() / "Imported").u8string();
  return (fs::u8path(a.configDir()) / "Imported").u8string();
}

bool downloadLinkToFolder(App& a, const std::string& dir) {
  State& s = S();
  readEnv();
  if (s.folderDl) {
    a.notify("A download into a folder is already running", true);
    return false;
  }
  const std::string link = ul::linkInText(clipboardText());
  if (link.empty()) {
    a.notify("The clipboard holds no link", true);
    return false;
  }
  locate();
  if (!s.yt.found() || !s.ff.found()) {
    a.notify("yt-dlp or FFmpeg is missing: set up the tools in Settings > File > Import from URL", true);
    return false;
  }
  std::error_code ec;
  if (!fs::is_directory(fs::u8path(dir), ec)) {
    a.notify("This folder is not there any more", true, dir);
    return false;
  }
  if (!platform::writable(dir)) {
    a.notify("This folder is read-only", true, dir);
    return false;
  }
  auto fd = std::make_shared<FolderDownload>();
  fd->folder = dir;
  fd->workDir = workRoot() + "-folder";
  fs::remove_all(fs::u8path(fd->workDir), ec);
  ul::Request rq;
  rq.item.url = link;
  rq.site = ul::hostOf(link);
  fd->job = ul::startFolderDownload(ul::Tools{ytdlpArgv(), s.ff.path}, {rq}, dir, fd->workDir);
  s.folderDl = fd;
  s.folderState = "running";
  devsig::forget("urlimport-folder-done");
  devsig::forget("urlimport-folder-error");
  devsig::forget("urlimport-folder-cancelled");
  a.notifyAction(i18n::N_("Downloading audio from the link"), {{"Cancel", [job = fd->job] { job->cancel = true; }}}, 120.0);
  fd->toast = a.toasts.empty() ? 0 : a.toasts.back().serial;
  return true;
}

void openFor(App& a, Target target) {
  State& s = S();
  (void)a;
  readEnv();
  if (s.screen == Screen::Importing || s.screen == Screen::Fetching || s.screen == Screen::Setup) {
    s.focusUrl = true;  // a job is running: it keeps the destination it started with
    return;
  }
  s.target = std::move(target);
  s.targetPlace = 0;
  if (s.screen != Screen::Closed) {  // already open: update target and focus the field
    s.focusUrl = true;
    return;
  }
  s.screen = Screen::Entry;
  s.openPopup = true;
  s.focusUrl = true;
  s.urlHint.clear();
  s.url[0] = 0;
  // A link already on the clipboard fills the field.
  const std::string l = ul::linkInText(clipboardText());
  if (!l.empty()) setUrl(l);
  locate();
  devsig::forget("urlimport-preview");
  devsig::forget("urlimport-done");
  devsig::forget("urlimport-error");
  devsig::forget("urlimport-importing");
  devsig::forget("urlimport-setup");
  devsig::forget("urlimport-cancelled");
  devsig::forget("urlimport-settled");
}

void open(App& a) { openFor(a, Target{}); }

const std::vector<std::string>& audioLoadingPluginTypes() {
  static const std::vector<std::string> kTypes = {
      "gl.sampler",       // Sampler
      "gl.slicer",        // Kerf
      "gl.granular",      // Granular
      "gl.pads",          // Abacus
      "gl.synth",         // Tercet (custom wave)
      "gl.seltmann",      // Seltmann
      "gl.platter",       // Platter (Deck A / Deck B)
      "gl.edison",        // Loupe
      "gl.convolver",     // Convolver
      "gl.turntablefx",   // Turntable (effect)
      "gl.turntable",     // Turntable (legacy instrument)
      "gl.grainscan",     // Grain Scanner
      "gl.splinescratch", // Spline Scratch
      "gl.multisampler",  // Multisampler
      "gl.scratch",       // Scratch Sampler
      "gl.tracker",       // Tracker Sampler
      "gl.plasma",        // Plasma (sample / wavetable / IR)
      "gl.harmor",        // Halftone (resynthesis)
      "gl.additive",      // Facet (single-cycle analysis)
      "gl.scribe",        // Scribe (the audio its notes are found in)
  };
  return kTypes;
}

bool pluginLoadsAudio(const std::string& type) {
  if (type == "gl.scribe" && !held::scribe()) return false;  // held for 0.8.0 (core/HeldFeatures.h)
  const auto& types = audioLoadingPluginTypes();
  return std::find(types.begin(), types.end(), type) != types.end();
}

std::string pluginAudioPath(const PluginState& st) {
  if (st.data.empty()) return "";
  // Most plugins store the audio path on line 0 of PluginState::data (or the whole string).
  const size_t nl = st.data.find('\n');
  std::string line = nl == std::string::npos ? st.data : st.data.substr(0, nl);
  while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
  if (line.empty()) return "";
  // Strip key/tag prefixes used by structured plugin data (e.g. Convolver, Scratch, Platter).
  if (line.rfind("file:", 0) == 0) line = line.substr(5);
  std::error_code ec;
  if (fs::is_regular_file(fs::u8path(line), ec)) return line;
  // Scan remaining lines for a path pointing to an imported WAV with a sidecar source file.
  size_t pos = nl == std::string::npos ? st.data.size() : nl + 1;
  while (pos < st.data.size()) {
    const size_t next = st.data.find('\n', pos);
    std::string sub = st.data.substr(pos, next == std::string::npos ? std::string::npos : next - pos);
    while (!sub.empty() && (sub.back() == '\r' || sub.back() == ' ')) sub.pop_back();
    const size_t eq = sub.find('=');
    if (eq != std::string::npos) sub = sub.substr(eq + 1);
    const size_t tab = sub.find('\t');
    if (tab != std::string::npos) sub = sub.substr(0, tab);
    if (sub.rfind("file:", 0) == 0) sub = sub.substr(5);
    if (!sub.empty() && fs::is_regular_file(fs::u8path(sub), ec)) return sub;
    if (next == std::string::npos) break;
    pos = next + 1;
  }
  return "";
}

bool openForPlugin(App& a, const PluginTarget& t, int subTarget) {
  const PluginInfo* info = t.info(a.doc.song());
  if (!info || !pluginLoadsAudio(info->type)) return false;
  const std::string type = info->type;
  Target tgt;
  tgt.label = info->name;
  if (type == "gl.platter") tgt.label += subTarget == 1 ? std::string(" (") + tr("Deck B") + ")" : std::string(" (") + tr("Deck A") + ")";
  if (type == "gl.plasma") tgt.label += subTarget == 1 ? std::string(" (") + tr("Wavetable") + ")" : std::string(" (") + tr("Layer 1") + ")";
  tgt.multiFile = (type == "gl.tracker" || type == "gl.multisampler");
  const PluginTarget tt = t;
  // Every type goes through the function its editor's Load button and a dropped file use, with
  // the editor's current choice (pad and layer, part, deck, entry).
  tgt.load = [tt, type, subTarget](App& app, const std::string& wavPath, const std::string& title) {
    if (packs::loadAudioIntoPlugin(app, tt, wavPath, title, subTarget)) return;
    if (!tt.state(app.doc.song())) return;
    if (type == "gl.sampler") {
      if (tt.isChannel()) browserui::loadChannelSample(app, tt.owner, wavPath, "load sample");  // as a drop on the channel
    } else if (type == "gl.pads") {
      padsLoadSample(app, tt, wavPath);  // the selected pad and layer, as the editor's Load button
    } else {
      loadPluginSample(app, tt, wavPath);  // Kerf, Granular, Tercet: the file is the plugin's data
    }
  };
  openFor(a, std::move(tgt));
  return true;
}

void loadPluginSample(App& a, const PluginTarget& t, const std::string& path) {
  const PluginState* cur = t.state(a.doc.song());
  if (!cur) return;
  const char* what = cur->type == "gl.slicer" ? "load loop" : cur->type == "gl.synth" ? "load custom wave" : "load sample";
  PluginState ns = *cur;
  ns.data = path;
  setPluginState(a, t, ns, what);
}

void openForNewSampler(App& a) {
  openFor(a, Target{tr("New sampler"), [](App& app, const std::string& p, const std::string&) { app.showNewInstrument(app.addInstrument("gl.sampler", p)); },
                    true});
}

void noteFocusedPlugin(const PluginTarget& t) {
  State& s = S();
  s.focusedPlugin = t;
  s.focusedFrame = ImGui::GetFrameCount();
}

bool openForFocusedPlugin(App& a) {
  State& s = S();
  if (ImGui::GetFrameCount() - s.focusedFrame <= 2) {
    if (openForPlugin(a, s.focusedPlugin, 0)) return true;
  }
  return false;
}

void draw(App& a) {
  State& s = S();
  poll(a);
  // (tests: a stand-in download or setup shows its screen; the pop-up closes after it)
  static bool faked = false;
  const bool fakeNow = progui::fake("urlimport") || progui::fake("urlsetup");
  if (progui::fake("urlimport") && s.screen != Screen::Importing) s.screen = Screen::Importing, s.openPopup = true;
  if (progui::fake("urlsetup") && s.screen != Screen::Setup) s.screen = Screen::Setup, s.openPopup = true;
  const bool closeFake = faked && !fakeNow && !s.job && !s.setup && s.screen != Screen::Closed;
  if (closeFake) s.screen = Screen::Closed;  // (the pop-up closes itself below)
  faked = fakeNow;
  if (s.screen == Screen::Closed && !closeFake) return;
  if (s.openPopup) {
    s.openPopup = false;
    if (!ImGui::IsPopupOpen("##urlimport")) {
      ImGui::OpenPopup("##urlimport");
      s.shownAt = ImGui::GetTime();
    }
  }
  const float appear = std::clamp(static_cast<float>((ImGui::GetTime() - s.shownAt) / 0.18), 0.0f, 1.0f);
  const float ease = 1.0f - (1.0f - appear) * (1.0f - appear);
  // Centred every frame: the popup changes height between its screens.
  ui::PlaceNextDialog(ImVec2(kW + 2 * theme::kS6, 0), ImGuiCond_Always);
  ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.15f + 0.85f * ease);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(theme::kS6, theme::kS6 - 4));
  ImVec4 dim = ImGui::GetStyleColorVec4(ImGuiCol_ModalWindowDimBg);
  dim.w *= ease;
  ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, dim);
  const bool open = ImGui::BeginPopupModal("##urlimport", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar);
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(2);
  if (!open) {
    stopJobs();
    s.screen = Screen::Closed;
    return;
  }
  progui::note(s.screen == Screen::Setup ? "urlsetup" : "urlimport");
  switch (s.screen) {
    case Screen::Entry: drawEntry(a); break;
    case Screen::Setup:
      if (s.setup || progui::fake("urlsetup")) drawSetup(a);
      break;
    case Screen::Fetching: drawFetching(a); break;
    case Screen::Preview: drawPreview(a); break;
    case Screen::Importing: drawImporting(a); break;
    case Screen::Error: drawError(a); break;
    case Screen::Closed: ImGui::CloseCurrentPopup(); break;
  }
  ImGui::EndPopup();
}

void settingsSection(App& a) {
  State& s = S();
  readEnv();
  collectUpdate(a);
  const auto& P = pal();
  Settings& st = a.settings;
  ui::BeginSection(tr("IMPORT FROM URL"));
  static int64_t lastLocate = -1;
  static std::string ytVersion, ffVersion;
  if (lastLocate != wallNow()) {  // once a second at most (file system checks)
    lastLocate = wallNow();
    if (s.screen == Screen::Closed) locate();
    ytVersion = s.yt.found() && (s.yt.from == mt::From::Installed || s.yt.from == mt::From::Bundled)
                    ? mt::recordedVersion(fs::u8path(s.yt.path).parent_path().u8string())
                    : std::string();
    ffVersion = mt::currentFfmpeg(s.ff, mt::installDir(), GRIDLINE_VERSION).version;
  }
  auto toolLine = [&](const char* name, const mt::Tool& t, const std::string& version) {
    std::string where;
    switch (t.from) {
      case mt::From::None: where = tr("not set up yet (set up on first use)"); break;
      case mt::From::Override: where = tr("set by the environment, not updated by Gridline"); break;
      case mt::From::Installed: where = tr("installed by Gridline"); break;
      case mt::From::Bundled: where = tr("included with Gridline"); break;
      case mt::From::System: where = tr("this computer's own, updated by your system, not by Gridline"); break;
    }
    std::string line = std::string(name) + "  \xC2\xB7  " + where;
    if (!version.empty()) line += "  \xC2\xB7  " + version;
    ImGui::AlignTextToFramePadding();
    ui::TextFit(line.c_str(), std::max(80.0f, ImGui::GetContentRegionAvail().x), t.found() ? P.text : P.textDim);
    if (t.found()) ui::Hint(t.path);
  };
  toolLine("yt-dlp", s.yt, ytVersion);
  toolLine("FFmpeg", s.ff, ffVersion);
  {
    const int64_t last = static_cast<int64_t>(st.getNumber("import.urlLastUpdateCheck"));
    std::string when = tr("never");
    if (last > 0) {
      std::time_t tt = static_cast<std::time_t>(last);
      std::tm tm{};
#if defined(_WIN32)
      localtime_s(&tm, &tt);
#else
      localtime_r(&tt, &tm);
#endif
      char buf[64];
      std::strftime(buf, sizeof buf, "%Y-%m-%d %H:%M", &tm);
      when = buf;
    }
    ImGui::AlignTextToFramePadding();
    ui::TextFit((std::string(tr("Last checked: ")) + when).c_str(), std::max(80.0f, ImGui::GetContentRegionAvail().x), P.textDim);
  }
  bool on = st.getBool("import.urlAutoUpdate");
  if (ImGui::Checkbox(tr("Keep yt-dlp and FFmpeg up to date automatically"), &on)) st.set("import.urlAutoUpdate", on);
  ui::Hint("At most once a day, while Gridline starts (with Check for updates on in Settings > General) and when Import from URL is "
            "used, Gridline looks for newer copies of the two programs: yt-dlp from its releases on GitHub, FFmpeg from Gridline's own "
            "releases. A new copy is checked against its published checksum and run once before it is used; the old one stays if "
            "anything goes wrong. Copies installed by your system are left alone. Nothing else is sent.");
  collectReinstall();
  if (s.upd) {
    const int64_t got = s.upd->got(), total = s.upd->total();
    std::string line = std::string(tr("Checking for updates")) + "  " + (s.upd->step() == 0 ? "yt-dlp" : "FFmpeg");
    if (got > 0) line += "  " + (total > 0 ? mb(got) + " / " + mb(total) : mb(got));
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::vec(P.textFaint), "%s", line.c_str());
  } else if (s.reinstall) {
    const int64_t got = s.reinstall->got.load(), total = s.reinstall->total.load();
    std::string line = std::string(tr("Downloading and checking")) + "  " + (s.reinstall->step == 0 ? "yt-dlp" : "ffmpeg");
    if (got > 0) line += "  " + (total > 0 ? mb(got) + " / " + mb(total) : mb(got));
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::vec(P.textFaint), "%s", line.c_str());
  } else {
    ImGui::BeginDisabled(!mayDownload());
    const bool missing = !s.yt.found() || !s.ff.found();
    if (missing) {
      if (ui::TextButton("Set up now", false, 0, "Download yt-dlp and FFmpeg now and check them against their published checksums"))
        startReinstall(a, false);
    } else if (ui::TextButton("Update now", false, 0, "Look for newer yt-dlp and FFmpeg now, and install them after checking them")) {
      startUpdateNow(a);
    }
    if (!missing) {
      ImGui::SameLine(0, theme::kS2);
      if (ui::TextButton("Reinstall the tools", false, 0,
                         "Download yt-dlp and FFmpeg again into Gridline's own folder and check them, for example when imports stop "
                         "with a program that cannot run"))
        startReinstall(a, true);
    }
    ImGui::EndDisabled();
    const std::string& status = !s.reinstallStatus.empty() ? s.reinstallStatus : s.updStatus;
    if (!status.empty()) {
      ImGui::SameLine(0, theme::kS2);
      ImGui::AlignTextToFramePadding();
      ui::TextFit(status.c_str(), std::max(80.0f, ImGui::GetContentRegionAvail().x), P.textDim);
      ui::Hint(status);  // (cut short when the row is narrow)
    }
  }
  ui::EndSection();
}

void clipSourceInfo(App& a, const std::string& audioPath) {
  if (audioPath.empty()) return;
  // Read once per file (the window draws every frame).
  static std::string lastPath;
  static bool has = false;
  static ul::Source src;
  if (audioPath != lastPath) {
    lastPath = audioPath;
    src = ul::Source{};
    has = ul::readSource(audioPath, src);
  }
  if (!has) return;
  const auto& P = pal();
  ImGui::Dummy(ImVec2(0, theme::kS1));
  ui::Label("SOURCE");
  const float w = std::max(200.0f, ImGui::GetContentRegionAvail().x);
  ui::TextFit(src.title.c_str(), w, P.text);
  std::string sub = src.uploader;
  const std::string site = src.site.empty() ? ul::hostOf(src.url) : src.site;
  if (!site.empty()) sub += (sub.empty() ? "" : "  \xC2\xB7  ") + site;
  if (src.duration > 0) sub += (sub.empty() ? "" : "  \xC2\xB7  ") + ul::formatTime(src.duration);
  if (!sub.empty()) ui::TextFit(sub.c_str(), w, P.textDim);
  ImGui::PushFont(a.fontMono, theme::kFontLabel);
  ui::PathFit(src.url.c_str(), w - 70, P.textFaint, true);
  ImGui::PopFont();
  ImGui::SameLine();
  if (ui::TextButton("Copy link", false)) ImGui::SetClipboardText(src.url.c_str());
}

void shutdown() {
  State& s = S();
  stopJobs();
  if (s.folderDl && !s.folderDl->job->done) s.folderDl->job->cancel = true;
  for (int i = 0; i < 40 && ((s.job && !s.job->done) || (s.setup && !s.setup->done) || (s.folderDl && !s.folderDl->job->done)); ++i)
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  s.upd.reset();  // a tools update in progress is cancelled (nothing is replaced; tried again at the next start)
  std::error_code ec;
  if (!s.workDir.empty()) fs::remove_all(fs::u8path(s.workDir), ec);
  if (s.folderDl) fs::remove_all(fs::u8path(s.folderDl->workDir), ec);
}

void start(bool automated) { S().automated = automated; }

bool startupUpdate(App& a, bool automated, bool disabled) {
  State& s = S();
  readEnv();
  if (disabled || s.upd || update::disabledByEnvironment()) return false;
  if (automated && !usingFake()) return false;  // scripted runs never touch the network (the offline stand-in may run)
  const Settings& st = a.settings;
  const int64_t last = static_cast<int64_t>(st.getNumber("import.urlLastUpdateCheck"));
  if (!mt::startupDue(st.getBool("update.auto"), st.getBool("import.urlAutoUpdate"), last, wallNow(), false)) return false;
  return launchToolsUpdate(kToolsTimeout);
}

bool toolsUpdateRunning() { return S().upd != nullptr; }

namespace {
// A plugin named in a dev script: a channel's index, "sel" (the selected one), "open" (its window is open) or "last", "-1-slot" for the master's slots, or
// "m<track>.<slot>" for a mixer track's slot.
PluginTarget devTarget(App& a, const std::string& spec) {
  const Song& sg = a.doc.song();
  if (!spec.empty() && spec[0] == 'm') {
    const size_t dot = spec.find('.');
    const int track = std::atoi(spec.c_str() + 1), slot = dot == std::string::npos ? 0 : std::atoi(spec.c_str() + dot + 1);
    if (track >= 0 && static_cast<size_t>(track) < sg.mixer.size()) return PluginTarget{sg.mixer[static_cast<size_t>(track)].id, slot};
    return PluginTarget{};
  }
  if (spec == "open") return sg.channel(a.settingsChannel) ? PluginTarget{a.settingsChannel, -1} : PluginTarget{};
  if (spec == "sel") return sg.channel(a.selChannel) ? PluginTarget{a.selChannel, -1} : PluginTarget{};
  if (spec == "last") return sg.channels.empty() ? PluginTarget{} : PluginTarget{sg.channels.back().id, -1};
  const int idx = std::atoi(spec.c_str());
  if (idx >= 0 && static_cast<size_t>(idx) < sg.channels.size()) return PluginTarget{sg.channels[static_cast<size_t>(idx)].id, -1};
  if (idx < 0 && !sg.mixer.empty()) return PluginTarget{sg.masterId(), -1 - idx};
  return PluginTarget{};
}
}  // namespace

void devCommand(App& a, const std::vector<std::string>& args) {
  State& s = S();
  s.automated = true;
  readEnv();
  const std::string cmd = args.empty() ? std::string() : args[0];
  const std::string arg = args.size() > 1 ? args[1] : std::string();
  if (cmd == "open") {
    open(a);
  } else if (cmd == "forplugin") {
    const int sub = args.size() > 2 ? std::atoi(args[2].c_str()) : 0;
    const PluginTarget t = devTarget(a, args.size() > 1 ? args[1] : "0");
    if (t.owner != kNoId) openForPlugin(a, t, sub);
  } else if (cmd == "newsampler") {  // the Add menu's "Audio from URL as sampler..."
    openForNewSampler(a);
  } else if (cmd == "has" && args.size() > 2) {  // has <plugin> <text>: how often the plugin's data holds the text (tests)
    const Song& sg = a.doc.song();
    const PluginTarget t = devTarget(a, args[1]);
    const PluginState* st = t.state(sg);
    int n = 0;
    if (st)
      for (size_t at = st->data.find(args[2]); at != std::string::npos; at = st->data.find(args[2], at + 1)) ++n;
    const Channel* ch = t.isChannel() ? sg.channel(t.owner) : nullptr;
    std::printf("urlimport has %s: %d type %s undo %zu \"%s\" name \"%s\" channels %zu text \"%s\"\n", args[1].c_str(), n, st ? st->type.c_str() : "-",
                a.doc.history().position(), a.doc.history().undoLabel().c_str(), ch ? ch->name.c_str() : "", sg.channels.size(), args[2].c_str());
    std::fflush(stdout);
  } else if (cmd == "audiopath") {  // audiopath <plugin>: the audio "URL source" / Replace from URL reads (tests)
    const PluginState* st = devTarget(a, arg).state(a.doc.song());
    std::printf("urlimport audiopath %s: %s\n", arg.c_str(), st ? pluginAudioPath(*st).c_str() : "-");
    std::fflush(stdout);
  } else if (cmd == "clipboard") {
    s.devClipboard = arg;
    s.devClipboardSet = true;
  } else if (cmd == "folder") {  // a browser folder's "Paste a link to download audio..."
    downloadLinkToFolder(a, arg);
  } else if (cmd == "foldercancel") {
    if (s.folderDl) s.folderDl->job->cancel = true;
  } else if (cmd == "folderstate") {
    std::printf("urlimport folder \"%s\" job \"%s\"\n", s.folderState.c_str(), s.folderDl ? ul::phaseName(s.folderDl->job->get()) : "-");
    std::fflush(stdout);
  } else if (cmd == "paste") {
    paste();
  } else if (cmd == "url") {
    setUrl(arg);
  } else if (cmd == "fetch") {
    fetch(a);
  } else if (cmd == "import") {
    if (s.screen == Screen::Preview) startImport(a);
  } else if (cmd == "cancel") {
    stopJobs();
  } else if (cmd == "close") {
    stopJobs();
    s.screen = Screen::Closed;
  } else if (cmd == "placement") {
    if (arg == "plugin") s.targetPlace = 0;
    else if (arg == "browser") s.targetPlace = 2, a.settings.set("import.urlPlacement", 1);
    else s.targetPlace = 1, a.settings.set("import.urlPlacement", 0);
  } else if (cmd == "playlist") {
    s.playlistMode = arg == "all" ? 1 : 0;
    std::fill(s.picked.begin(), s.picked.end(), 1);
  } else if (cmd == "update") {  // Settings: Update now, yt-dlp and FFmpeg (signal urlimport-updated)
    devsig::forget("urlimport-updated");
    startUpdateNow(a);
  } else if (cmd == "reinstall" || cmd == "setup") {  // Settings: Reinstall the tools / Set up now
    startReinstall(a, cmd == "reinstall");
  } else if (cmd == "trim") {
    s.trimOn = true;
    std::snprintf(s.from, sizeof s.from, "%s", arg.c_str());
    std::snprintf(s.to, sizeof s.to, "%s", args.size() > 2 ? args[2].c_str() : "");
  } else if (cmd == "details") {  // what Copy details puts on the clipboard
    std::printf("urlimport details begin\n%surlimport details end\n", errorDetails().c_str());
    std::fflush(stdout);
  } else if (cmd == "state") {
    static const char* names[] = {"closed", "entry", "setup", "fetching", "preview", "importing", "error"};
    std::printf("urlimport state %s url \"%s\" title \"%s\" items %d yt-dlp %s ffmpeg %s error \"%s\" lead \"%s\" tools \"%s\" target \"%s\"\n",
                names[static_cast<int>(s.screen)], s.url, s.info.title.c_str(), static_cast<int>(s.info.entries.size()),
                mt::fromName(s.yt.from), mt::fromName(s.ff.from), s.error.c_str(), s.lead.c_str(),
                (s.reinstallStatus.empty() ? s.updStatus : s.reinstallStatus).c_str(), s.target.load ? s.target.label.c_str() : "");
    std::fflush(stdout);
  }
}

}  // namespace gl::urlimportui
