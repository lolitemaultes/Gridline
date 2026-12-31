// Gridline - J-219: the Track Receipt window (see TrackReceiptUi.h): the shell (the window, the
// steps, the measuring job, the footer). The pages are in their own files (TrackReceiptUiKit.h).
#include "TrackReceiptUi.h"
#include "../core/ThreadJoin.h"
#include "../core/ThreadName.h"
#include "LayoutShellUi.h"
#include "Keys.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>
#include "../core/I18n.h"
#include "../core/Log.h"
#include "../core/ReceiptHashes.h"
#include "../core/ReceiptHeard.h"
#include "../core/ReceiptMatch.h"
#include "../core/ReceiptSnapshot.h"
#include "../core/ReceiptOrigin.h"
#include "../core/TrackReceipt.h"
#include "../core/TracklibLookup.h"
#include "../engine/Fingerprint.h"
#include "../engine/TrackReceiptHeard.h"
#include "../engine/TrackReceiptPass.h"
#include "../host/HostedPlugins.h"
#include "../host/net/Http.h"
#include "../host/ui/QuietWindows.h"
#include <sstream>
#include "App.h"
#include "CollabUi.h"
#include "ContextMenus.h"
#include "DevSignal.h"
#include "DialogLayout.h"
#include "ProgressUi.h"
#include "Theme.h"
#include "TrackReceiptUiKit.h"
#include "Widgets.h"
#include "WorkerStall.h"

namespace fs = std::filesystem;

namespace gl::receiptui {

namespace {

using theme::pal;
using namespace gl::receipt;

struct Job {
  std::thread worker;
  std::atomic<bool> running{false}, finished{false}, cancel{false};
  std::atomic<double> progress{0.0};
  // K-321h: 1 reading what each voice plays, 2 listening to what is heard (two-phase progress); the
  // phase's start (steady clock, ns) for its time left.
  std::atomic<int> phase{1}, phases{1};
  std::atomic<int64_t> phaseStart{0};
  std::mutex mu;
  Measurement result;
  std::vector<std::pair<std::string, MatchRec>> proposals;  // K-321i: by file hash (guarded by mu)
  std::string error;  // K-133: why the measurement stopped (guarded by mu); shown to the person
  WorkerBeat beat;    // K-133: each progress step
  StallWatch watch;
  std::chrono::steady_clock::time_point started;  // K-319: for the time left (UI thread)
  std::shared_ptr<const Song> song;  // K-602: the song being measured
  int firstPhase = 1;                // the step it started with
  int backTo = 0;                    // the page after a cancelled read pass
  void join() { gl::threads::safeJoin(worker); }
  // K-432 (GL-8006CE18): safe teardown on unexpected exit() when receiptui::shutdown() was skipped.
  ~Job() {
    cancel = true;
    gl::threads::joinWithin(worker, running);
  }
};
Job& J() {
  static Job j;
  return j;
}

// The licence details of the Tracklib samples, read from their song pages while Calculate runs
// (core/TracklibLookup.h): a thread of its own, so the measurement never waits for the network.
struct LookupJob {
  std::thread worker;
  std::atomic<bool> running{false}, finished{false}, cancel{false};
  std::mutex mu;
  online::Run result;      // (guarded by mu)
  std::string project;     // the project it was started on (results for another one are dropped)
  void join() { gl::threads::safeJoin(worker); }
  ~LookupJob() {
    cancel = true;
    gl::threads::joinWithin(worker, running);
  }
};
LookupJob& LJ() {
  static LookupJob j;
  return j;
}

// K-321i: the licensed folder's fingerprints (Settings, "Rebuild index"), a thread of its own.
struct IndexJob {
  std::thread worker;
  std::atomic<bool> running{false}, cancel{false};
  std::atomic<double> progress{0.0};
  std::atomic<int> files{-1}, generation{0};  // files in the index when last built or counted (-1: not counted)
  std::atomic<int64_t> bytes{0};
  void join() { gl::threads::safeJoin(worker); }
  ~IndexJob() {
    cancel = true;
    gl::threads::joinWithin(worker, running);
  }
};
IndexJob& IJ() {
  static IndexJob j;
  return j;
}

// What Calculate listens for: the licensed folder's files in the project files of no known song.
std::vector<std::pair<std::string, MatchRec>> listenFor(const Measurement& m, const Saved& saved, const std::string& dir,
                                                        const std::atomic<bool>& cancel) {
  std::vector<std::pair<std::string, MatchRec>> out;
  const std::vector<ListenFile> files = listenCandidates(m, saved);
  if (files.empty()) return out;
  const fp::Index ix = fp::loadIndex(dir);
  if (ix.files().empty()) return out;
  for (const ListenFile& f : files) {
    if (cancel.load()) break;
    const std::vector<fp::Match> ms = ix.query(fp::analyseFile(f.path));
    if (ms.empty()) continue;
    const fp::Match& b = ms.front();
    const fp::Entry& e = ix.files()[static_cast<size_t>(b.file)];
    MatchRec r;
    r.licensed = e.sha256, r.name = e.name, r.a = b.refA, r.b = b.refB, r.qa = b.queryA, r.qb = b.queryB;
    r.semitones = b.semitones, r.scale = b.scale, r.score = b.score, r.date = nowDate();
    out.emplace_back(f.hash, r);
  }
  return out;
}

// Tests and screenshots: GRIDLINE_TRACKLIB_STANDIN=<folder> answers song pages from
// <folder>/<artist>/<title>.html (404 when there is none; a file "offline" in the folder: no
// connection), and logs each address asked for in <folder>/requests.log. Never the network.
update::HttpResult standInPage(const std::string& folder, const std::string& url) {
  update::HttpResult r;
  {
    std::ofstream log(fs::u8path(folder) / "requests.log", std::ios::app);
    log << url << "\n";
  }
  std::error_code ec;
  if (fs::exists(fs::u8path(folder) / "offline", ec)) {
    r.offline = true;
    r.error = "no connection";
    return r;
  }
  const std::string pre = online::kSongPages;
  if (url.rfind(pre, 0) != 0) return r.status = 404, r;
  std::ifstream f(fs::u8path(folder) / fs::u8path(url.substr(pre.size()) + ".html"), std::ios::binary);
  if (!f) return r.status = 404, r;
  std::stringstream ss;
  ss << f.rdbuf();
  r.status = 200;
  r.body = ss.str();
  return r;
}

void startLookup(App& a, const Report& pick) {
  LookupJob& j = LJ();
  if (j.running.load()) return;
  std::vector<online::Query> queries = online::queriesFor(pick);
  if (!a.settings.getBool("receipt.lookupOnline") || queries.empty()) {  // the Settings switch; no file named like a Tracklib download
    devsig::reach("receipt-lookup-done");  // (tests: nothing to wait for)
    return;
  }
  j.join();
  online::Options o;
  const char* standIn = std::getenv("GRIDLINE_TRACKLIB_STANDIN");
  const char* noNet = std::getenv("GRIDLINE_NO_NETWORK");
  if (standIn && *standIn) {
    const std::string folder = standIn;
    o.fetch = [folder](const std::string& url) { return standInPage(folder, url); };
  } else {
    o.fetch = [](const std::string& url) { return http::getPage(url, online::kTimeoutSeconds); };
    // No network: GRIDLINE_NO_NETWORK=1, and every test or hidden run (quiet windows) never asks
    // the real site; the cache still answers.
    o.networkOff = (noNet && std::string(noNet) == "1") || quiet::on();
  }
  if (noNet && std::string(noNet) == "1") o.networkOff = true;
  o.cachePath = online::defaultCachePath();
  o.cancel = &j.cancel;
  j.cancel = false;
  j.finished = false;
  j.project = a.projectPath;
  j.running = true;
  j.worker = std::thread([&j, queries, o]() {
    gl::threads::setName("gl-receipt-web");
    online::Run run;
    try {
      run = online::lookup(queries, o);
    } catch (...) {
      run = online::Run{};  // quietly nothing: the receipt does not depend on it
    }
    {
      std::lock_guard<std::mutex> lk(j.mu);
      j.result = std::move(run);
    }
    j.running = false;
    j.finished = true;
  });
}

std::string projectName(const App& a) {
  if (a.projectPath.empty()) return "Untitled";
  return fs::u8path(a.projectPath).stem().u8string();
}

// K-321i: the picker's files by hash (from the measurement, else the cache: never read here), so a
// match the project keeps shows on the Files page and a used one counts there.
void fillHashes(State& s) {
  if (s.saved.matches.empty()) return;
  std::map<std::string, std::string> measured;
  for (const FileIn& f : s.measured.files) measured[f.path] = f.hash;
  for (FileIn& f : s.scanned.files)
    if (f.hash.empty()) f.hash = measured.count(f.path) ? measured[f.path] : HashCache::shared().cached(f.path);
}

void rebuild(App& a) {
  State& s = S();
  fillHashes(s);
  s.pick = build(s.scanned, s.saved, projectName(a));
  if (s.page == 2) s.report = build(s.measured, s.saved, projectName(a));
}

}  // namespace

State& S() {
  static State s;
  return s;
}

void commit(App& a) {
  State& s = S();
  const std::string json = savedToJson(s.saved);
  if (json != a.doc.song().trackReceipt) a.doc.editSong("Track Receipt", [&](Song& x) { x.trackReceipt = json; });
  s.docJson = a.doc.song().trackReceipt;
  rebuild(a);
}

bool lookingUp() { return LJ().running.load(); }

void startHeard(App& a);  // (below: startMeasure is in the namespace after)

namespace {

// ---- measuring

int64_t nowNs() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// K-321h: a song's licence is counted on what is heard: Calculate also listens.
bool wantsHeard(const Saved& sv) {
  for (const auto& [key, f] : sv.songs)
    if (f.basis == "heard") return true;
  return false;
}

// Calculate (`onlyHeard`: K-321h, only listen to what is heard, on the reads measured before; K-602: when the song
// has changed since, it is read again first).
void startMeasure(App& a, bool onlyHeard = false) {
  Job& j = J();
  if (j.running.load()) return;
  j.join();
  State& s = S();
  if (onlyHeard && s.measured.files.empty()) return;
  j.song = std::make_shared<const Song>(a.doc.song());
  const bool heardOnly = onlyHeard && s.measuredSong && sameToRead(*s.measuredSong, *j.song);
  j.backTo = onlyHeard ? 2 : 0;
  s.page = 1;
  s.demoProgress = -1;
  j.cancel = false;
  j.finished = false;
  j.progress = 0;
  j.started = std::chrono::steady_clock::now();
  const bool heard = onlyHeard || wantsHeard(s.saved);
  j.phase = j.firstPhase = heardOnly ? 2 : 1, j.phases = heard ? 2 : 1, j.phaseStart = nowNs();
  workerstall::start(j.watch, j.beat);
  j.running = true;
  const std::shared_ptr<const Song> song = j.song;
  const int rate = a.audioSampleRate > 0 ? a.audioSampleRate : 44100;
  const Saved saved = s.saved;
  const std::string name = projectName(a);
  Measurement before = heardOnly ? s.measured : Measurement{};
  // K-321i: off unless the user turned it on and chose a folder (Settings).
  const bool listen = !onlyHeard && a.settings.getBool("receipt.listenForLicensed") && !a.settings.getString("receipt.licensedFolder").empty();
  const std::string fpDir = fingerprintDir(a);
  j.worker = std::thread([&j, song, rate, heard, heardOnly, saved, name, before, listen, fpDir]() { gl::threads::setName("gl-receipt");
    host::UiThreadRenderScope scope;  // hosted plugins: as the render dialog does
    PassOptions o;
    o.sampleRate = rate;
    o.cancel = &j.cancel;
    o.hashes = &HashCache::shared();  // K-321: the project's trail is kept by file hash
    o.progress = [&j](double f) {
      j.beat.beat();
      j.progress = f;
    };
    Measurement m;
    std::vector<std::pair<std::string, MatchRec>> proposals;
    std::string error;
    try {  // an exception must not leave this thread
      if (std::getenv("GRIDLINE_DEV_RECEIPT_FAIL")) throw std::runtime_error("a test failure");  // K-133 tests
      if (heardOnly) {
        m = before;
      } else {
        m = measure(*song, o);
        HashCache::shared().save();
        if (listen && !m.cancelled && !j.cancel.load()) proposals = listenFor(m, saved, fpDir, j.cancel);
      }
      if (heard && !m.cancelled && !j.cancel.load()) {  // K-321h: the second phase
        j.phase = 2, j.progress = 0, j.phaseStart = nowNs();
        HeardOptions ho;
        ho.sampleRate = rate;
        ho.floorDb = heardFloorDb(saved);
        ho.cancel = &j.cancel;
        ho.progress = o.progress;
        measureHeard(*song, m, build(m, saved, name), ho);  // (cancelled: what is read stays)
      }
    } catch (const std::exception& e) {
      error = e.what();
    } catch (...) {
      error = "an internal error";
    }
    if (!error.empty()) logging::error("receipt", "the measurement stopped: " + error);
    {
      std::lock_guard<std::mutex> lk(j.mu);
      j.result = std::move(m);
      j.proposals = std::move(proposals);
      j.error = std::move(error);
    }
    j.running = false;
    j.finished = true;
  });
  startLookup(a, s.pick);  // the song pages, alongside
}

void finish(App& a) {
  Job& j = J();
  if (!j.finished.exchange(false)) return;
  j.join();
  State& s = S();
  Measurement m;
  std::vector<std::pair<std::string, MatchRec>> proposals;
  std::string error;
  {
    std::lock_guard<std::mutex> lk(j.mu);
    m = std::move(j.result);
    proposals = std::move(j.proposals);
    error = std::move(j.error);
    j.error.clear();
  }
  if (!error.empty()) {  // K-133: told, not only logged; the files page is where it started
    s.page = 0;
    a.notify("The Track Receipt could not be calculated. Nothing was changed: try Calculate again.", true, error);
    devsig::reach("receipt-failed");
    return;
  }
  if (m.cancelled) {
    s.page = j.backTo;  // (Measure what is heard: the results as they were)
    devsig::reach("receipt-cancelled");
    return;
  }
  s.measured = std::move(m);
  s.measuredSong = j.song;
  s.changedAt = ~uint64_t{0};
  s.page = 2;
  // K-321: what the scan learnt about the files (Tracklib names, origins) is kept in the project
  // by file hash, so the trail survives a lost sidecar or a rename. One edit, only when new.
  // K-321i: what Calculate heard of the licensed folder is proposed (the Files page), never used by itself.
  Saved next = s.saved;
  const bool learnt = rememberOrigins(next, s.measured);
  int proposed = 0;
  for (const auto& [hash, rec] : proposals) proposed += proposeMatch(next, hash, rec) ? 1 : 0;
  if (learnt || proposed) {
    s.saved = next;
    const std::string json = savedToJson(s.saved);
    a.doc.editSong(learnt ? "Track Receipt: remember sample origins" : "Track Receipt: sounds like licensed samples",
                   [&](Song& x) { x.trackReceipt = json; });
  }
  if (proposed)
    a.notify(i18n::plural(proposed, "%d file sounds like a licensed sample: see Files to use or turn down the match.",
                          "%d files sound like licensed samples: see Files to use or turn down the matches."));
  s.docJson = a.doc.song().trackReceipt;
  rebuild(a);
  devsig::reach("receipt-done");
}

// The song pages were read: what they say goes into the project's receipt (one edit, which
// reaches the others in a shared project like any receipt edit), filling only empty fields.
void finishLookup(App& a) {
  LookupJob& j = LJ();
  if (!j.finished.exchange(false)) return;
  j.join();
  online::Run run;
  {
    std::lock_guard<std::mutex> lk(j.mu);
    run = std::move(j.result);
  }
  if (j.project != a.projectPath) return;  // another project is open now
  State& s = S();
  if (Saved next = savedFromJson(a.doc.song().trackReceipt); online::apply(next, run.results)) {
    const std::string json = savedToJson(next);
    a.doc.editSong("Track Receipt: licence details from the song pages", [&](Song& x) { x.trackReceipt = json; });
  }
  online::apply(s.saved, run.results);  // (keeps a field being typed in the window)
  s.docJson = a.doc.song().trackReceipt;
  rebuild(a);
  int found = 0;
  for (const auto& r : run.results) found += r.info.state == "found" ? 1 : 0;
  logging::info("receipt", "song pages: " + std::to_string(found) + " of " + std::to_string(run.results.size()) + " found, " +
                               std::to_string(run.urls.size()) + " requests" + (run.offline ? ", no connection" : "") +
                               (run.limited ? ", asked to wait" : ""));
  devsig::reach("receipt-lookup-done");
}

// ---- outputs

bool writeText(const std::string& path, const std::string& text) {
  std::ofstream f(fs::u8path(path), std::ios::binary);
  f << text;
  return static_cast<bool>(f);
}

void openFile(const std::string& path) {
  std::string url = "file://";
  for (unsigned char ch : fs::absolute(fs::u8path(path)).generic_u8string()) {
    if (std::isalnum(ch) || ch == '/' || ch == '-' || ch == '_' || ch == '.' || ch == '~') {
      url += static_cast<char>(ch);
    } else {
      char b[4];
      std::snprintf(b, sizeof b, "%%%02X", ch);
      url += b;
    }
  }
  collabui::openUrl(url);
}

// Writes `name` into the project folder, or asks where while the project is unsaved.
void saveOutput(App& a, const std::string& name, const std::string& ext, std::function<std::string()> make, bool openAfter) {
  auto write = [&a, make, openAfter](const std::string& path) {
    if (!writeText(path, make())) {
      a.notify("Could not write " + fs::u8path(path).filename().u8string(), true);
      return;
    }
    S().lastFile = path;
    a.notify("Saved " + fs::u8path(path).filename().u8string(), false, fs::u8path(path).parent_path().u8string());
    if (openAfter && !std::getenv("GRIDLINE_TRACK_RECEIPT_DEMO")) openFile(path);
  };
  if (!a.projectPath.empty()) {
    write((fs::u8path(a.projectPath).parent_path() / fs::u8path(name)).u8string());
    return;
  }
  menus::fileDialog(a, i18n::tr("Save Track Receipt"), true, {ext}, name, write);
}

// K-321j/k: the formats of "Save as..." (the spreadsheet first: what Tracklib asks for).
struct SaveFormat {
  const char* label;
  const char* ext;
};
constexpr SaveFormat kSaveFormats[4] = {{i18n::N_("Spreadsheet for your licence"), ".xml"},
                                        {i18n::N_("Results as a PDF"), ".pdf"},
                                        {i18n::N_("Table (CSV)"), ".csv"},
                                        {i18n::N_("Track Receipt version (JSON)"), ".json"}};

// K-321k: "Include how each sample is used" (receipt.exportDetail), with the comparison that is open,
// taken against these figures.
struct ExportWith {
  ExportOptions o;
  std::shared_ptr<Diff> changes;
};
ExportWith exportOptions(App& a) {
  ExportWith e;
  e.o.detail = a.settings.getBool("receipt.exportDetail");
  if (e.o.detail && !S().cmp.from.empty()) {
    e.changes = std::make_shared<Diff>(diff(S().cmp.base, currentSnapshot()));
    e.o.changes = e.changes.get(), e.o.changesFrom = S().cmp.from;
  }
  return e;
}

void saveAs(App& a, int format) {
  const Report r = S().report;
  const std::string p = projectName(a);
  const ExportWith e = exportOptions(a);
  if (format == 0) saveOutput(a, receiptFileName(p), ".xml", [r, e]() { return spreadsheetXml(r, e.o); }, false);
  else if (format == 1) saveOutput(a, resultsFileName(p), ".pdf", [r, e]() { return resultsPdf(r, e.o); }, false);
  else if (format == 2) saveOutput(a, csvFileName(p), ".csv", [r, e]() { return receiptCsv(r, e.o); }, false);
  else saveOutput(a, jsonFileName(p), ".json", [r]() { return toJson(snapshotOf(r, nowDate()), true); }, false);
}

// ---- pages

void measuringPage(App& a) {
  (void)a;
  const auto& P = pal();
  const progui::Fake* fk = progui::fake("trackreceipt");  // (tests: a stand-in measurement)
  const double f = fk ? fk->frac : S().demoProgress >= 0 ? S().demoProgress : J().progress.load();
  ImGui::Dummy(ImVec2(kW, theme::kS6));
  const int phase = J().phase.load(), phases = J().phases.load();
  if (phases > 1 && !fk) {  // K-321h: two steps, each with its own bar and time left
    char st[96];
    std::snprintf(st, sizeof st, i18n::tr("Step %d of %d"), phase, phases);
    progui::Line(st, kW, P.textDim);
  }
  progui::Line(phase == 2 && !fk ? i18n::tr("Listening to what is heard: the mix, then the mix without each song...")
                                 : i18n::tr("Playing the project through to measure what each sample voice reads..."),
               kW, P.text);
  ImGui::Spacing();
  ImGui::ProgressBar(static_cast<float>(f), ImVec2(kW, 0), "");
  // K-319: the time left, from the pace so far (once there is a pace to go by).
  const double elapsed = fk ? 600.0 * f : static_cast<double>(nowNs() - J().phaseStart.load()) * 1e-9;  // (K-321h: this step's)
  std::string left;
  if ((fk || S().demoProgress < 0) && f >= 0.03 && f < 1.0 && elapsed >= 0.5) {
    const double rest = elapsed * (1.0 - f) / f;
    char b[96];
    if (rest < 60) {
      std::snprintf(b, sizeof b, i18n::tr("about %d s left"), std::max(1, static_cast<int>(std::ceil(rest))));
    } else {
      std::snprintf(b, sizeof b, i18n::tr("about %d min left"), static_cast<int>(std::ceil(rest / 60.0)));
    }
    left = std::string("  ·  ") + b;
  }
  // 0.7.8: the percent in a field as wide as "100%", the time left after it: nothing jumps.
  progui::Percent(f, P.textDim);
  ImGui::SameLine(0, 0);
  progui::Line(left.c_str(), kW - progui::PercentWidth(), P.textDim);
  ImGui::Dummy(ImVec2(kW, theme::kS6));
}

}  // namespace

void startHeard(App& a) { startMeasure(a, true); }
void startCalculate(App& a) { startMeasure(a); }

bool songChanged(App& a) {
  State& s = S();
  // (looked at once per edit, and not in the middle of a drag)
  if (const uint64_t rev = a.doc.revision(); rev != s.changedAt && !ImGui::IsAnyMouseDown())
    s.changedAt = rev, s.changed = s.measuredSong && !sameToRead(*s.measuredSong, a.doc.song());
  return s.changed;
}

void open(App& a) {
  State& s = S();
  s.open = true;
  s.focus = true;
  if (!J().running.load()) s.page = 0;
  s.saved = savedFromJson(a.doc.song().trackReceipt);
  s.docJson = a.doc.song().trackReceipt;
  s.refs = fileRefs(a.doc.song());
  s.scanned = scan(a.doc.song(), false);
  rebuild(a);
}

void close() { S().open = false; }

void draw(App& a) {
  finish(a);
  finishLookup(a);
  if (J().running.load()) workerstall::watch(a, J().watch, J().beat, "Track Receipt", "");
  State& s = S();
  s.geom = s.geomNext, s.geomNext = State::Geom{};  // (dev: the frame before)
  // The receipt changed in the project (another person's edit, an undo): the window shows it, unless
  // a field is being typed in (it is taken up once the field is left).
  if (s.open && a.doc.song().trackReceipt != s.docJson && !ImGui::IsAnyItemActive()) {
    s.saved = savedFromJson(a.doc.song().trackReceipt);
    s.docJson = a.doc.song().trackReceipt;
    rebuild(a);
  }
  // Screenshots: GRIDLINE_TRACK_RECEIPT_DEMO=picker|progress|results|areas|detail|hover opens a page on the project given
  // (K-133: calculate also starts the measurement, as the Calculate button does).
  static int frames = 0;
  if (const char* env = std::getenv("GRIDLINE_TRACK_RECEIPT_DEMO"); env && *env && ++frames == 4) {
    open(a);
    const std::string mode = env;
    if (mode == "calculate") {
      startMeasure(a);
    } else if (mode == "progress") {
      s.page = 1;
      s.demoProgress = 0.42;
    } else if (mode == "results" || mode == "areas" || mode == "detail" || mode == "hover") {
      if (mode == "areas") s.demoScrollAreas = 20;
      if (mode == "detail") s.demoScrollDetail = 20;
      if (mode == "hover") s.demoHover = 400, s.demoHoverPart = 0;
      PassOptions o;
      o.sampleRate = 44100;
      o.hashes = &HashCache::shared();  // (as Calculate: files known by hash, K-321j)
      s.measured = measure(a.doc.song(), o);
      s.measuredSong = std::make_shared<const Song>(a.doc.song());
      s.page = 2;
      rebuild(a);
      startLookup(a, s.pick);  // (as Calculate does: the song pages)
    }
  }
  static bool faked = false;  // (tests: a stand-in measurement; the window closes after it)
  if (progui::fake("trackreceipt")) s.open = true, s.page = 1;
  else if (faked) s.open = false, s.page = 0;
  faked = progui::fake("trackreceipt") != nullptr;
  if (!s.open) return;
  Job& j = J();
  ImGui::SetNextWindowSize(ImVec2(0, 0));
  ui::PlaceNextDialog(ImVec2(kW + 16 + 2 * ImGui::GetStyle().WindowPadding.x, 0));
  if (s.focus) ImGui::SetNextWindowFocus(), s.focus = false;
  bool open = true;
  const std::string title = std::string(i18n::tr("Track Receipt")) + "###trackreceipt";
  const bool vis = ImGui::Begin(title.c_str(), &open,  // K-112: docked in its region in a layout
                                layoutui::dockFlags(title.c_str(), ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDocking |
                                                                       ImGuiWindowFlags_HorizontalScrollbar));  // (a pane narrower than the receipt scrolls)
  ui::TrackWindowInViewport();
  progui::note("trackreceipt");
  {
    const ImVec2 q = ImGui::GetWindowPos(), sz = ImGui::GetWindowSize();
    s.geomNext.win = {q.x, q.y, q.x + sz.x, q.y + sz.y};
  }
  if (vis) {
    {  // steps
      const auto& P = pal();
      const char* steps[3] = {i18n::tr("1  Files"), i18n::tr("2  Calculate"), i18n::tr("3  Results")};
      for (int i = 0; i < 3; ++i) {
        if (i) ImGui::SameLine(0, theme::kS4);
        ImGui::TextColored(theme::vec(i == std::min(s.page, 2) ? accentText() : P.textFaint), "%s", steps[i]);  // (compare: a view of the results)
      }
      ImGui::Separator();
    }
    const int drawn = s.page;
    if (s.page == 0) filesPage(a);
    else if (s.page == 1) measuringPage(a);
    else if (s.page == 3) comparePage(a);
    else resultsPage(a);
    s.geomNext.page = drawn;  // (after it: the first timeline starts the report anew)
    const float bw = 150;
    if (s.page == 0) {
      ui::DialogFooter(ui::ButtonRowWidth(2, bw));
      if (ui::TextButton(i18n::tr("Close"), false, bw)) open = false;
      ImGui::SameLine(0, theme::kS2);
      if (ui::PrimaryButton(i18n::tr("Calculate"), bw, i18n::tr("Plays the project offline and measures the parts used"))) startMeasure(a);
    } else if (s.page == 1) {
      ui::DialogFooter(ui::ButtonRowWidth(1, bw));
      if (ui::TextButton(i18n::tr("Cancel"), false, bw) || ::gl::keys::escapePressed()) {
        j.cancel = true;
        LJ().cancel = true;  // (the song pages too: Calculate was cancelled)
        if (s.demoProgress >= 0) s.page = 0, s.demoProgress = -1;
      }
    } else if (s.page == 3) {
      ui::DialogFooter(ui::ButtonRowWidth(1, bw));
      if (ui::TextButton(i18n::tr("Back to results"), false, bw) || ::gl::keys::escapePressed()) s.page = 2;
    } else {
      ui::DialogFooter(ui::ButtonRowWidth(4, bw));
      if (ui::TextButton(i18n::tr(C_("go back", "Back")), false, bw)) s.page = 0;
      ImGui::SameLine(0, theme::kS2);
      // K-321j: keep this version, compare with a kept one or a saved file.
      // (the menus open above their button: the footer is at the window's foot)
      auto above = [] {
        const ImVec2 r = ImGui::GetItemRectMin();
        ImGui::SetNextWindowPos(ImVec2(r.x, r.y - theme::kS1), ImGuiCond_Appearing, ImVec2(0, 1));
      };
      if (ui::TextButton(i18n::tr("Versions..."), false, bw, i18n::tr("Keep these figures, or compare them with a version kept before")) ||
          s.demoPopup == "versions")
        ImGui::OpenPopup("##versions"), s.demoPopup.clear();
      above();
      versionsPopup(a);
      if (ImGui::IsPopupOpen("##versions")) s.geomNext.menu = "versions";
      ImGui::SameLine(0, theme::kS2);
      // K-321j/k: one Save as with the format to choose.
      if (ui::TextButton(i18n::tr("Save as..."), false, bw, i18n::tr("A spreadsheet for your licence, a PDF, a CSV table or a JSON file to compare with later")) ||
          s.demoPopup == "saveas")
        ImGui::OpenPopup("##saveas"), s.demoPopup.clear();
      above();
      if (ImGui::BeginPopup("##saveas")) {
        s.geomNext.menu = "saveas";
        for (int f = 0; f < 4; ++f)
          if (ImGui::MenuItem(i18n::tr(kSaveFormats[f].label), kSaveFormats[f].ext)) saveAs(a, f);
        // K-321k: a switch for the spreadsheet, PDF and CSV; the menu stays open while it is ticked.
        ImGui::Separator();
        bool detail = a.settings.getBool("receipt.exportDetail");
        ImGui::PushItemFlag(ImGuiItemFlags_AutoClosePopups, false);
        if (ImGui::MenuItem(i18n::tr("Include how each sample is used"), nullptr, &detail)) a.settings.set("receipt.exportDetail", detail);
        ImGui::PopItemFlag();
        if (ImGui::IsItemHovered())
          ui::Tooltip(i18n::tr("For each sample: how long it plays and is heard, its pitch, speed and effects, and uses that can't be measured. "
                               "With a comparison open, also what changed. Used in the spreadsheet, the PDF and the CSV."));
        ImGui::EndPopup();
      }
      ImGui::SameLine(0, theme::kS2);
      if (ui::PrimaryButton(i18n::tr("View results"), bw, i18n::tr("Saves the results as a PDF and opens it"))) {
        const Report r = s.report;
        const ExportWith e = exportOptions(a);
        saveOutput(a, resultsFileName(projectName(a)), ".pdf", [r, e]() { return resultsPdf(r, e.o); }, true);
      }
    }
  }
  ImGui::End();
  if (!open) {
    if (j.running.load()) j.cancel = true;
    s.open = false;
  }
}

void shutdown() {
  J().cancel = true;
  LJ().cancel = true;
  IJ().cancel = true;
  host::serveUiThreadTasksWhile(J().running);
  J().join();
  LJ().join();
  IJ().join();
}

std::string fingerprintDir(const App& a) { return (fs::u8path(a.configDir()) / "fingerprints").u8string(); }

// K-321i: builds the licensed folder's index again (in the background).
void rebuildIndex(App& a) {
  IndexJob& j = IJ();
  if (j.running.load()) return;
  j.join();
  const std::string folder = a.settings.getString("receipt.licensedFolder"), dir = fingerprintDir(a);
  if (folder.empty()) return;
  j.cancel = false, j.progress = 0, j.running = true;
  j.worker = std::thread([&j, folder, dir]() {
    gl::threads::setName("gl-fingerprint");
    try {
      const fp::Index ix = fp::buildIndex(folder, dir, &j.cancel, [&j](double f) { j.progress = f; });
      j.files = static_cast<int>(ix.files().size()), j.bytes = static_cast<int64_t>(ix.bytes());
    } catch (const std::exception& e) {
      logging::error("receipt", std::string("the licensed folder's index stopped: ") + e.what());
    }
    ++j.generation;
    j.running = false;
  });
}

bool indexing() { return IJ().running.load(); }

void settingsSection(App& a) {
  ui::BeginSection(i18n::tr("TRACK RECEIPT"));
  bool on = a.settings.getBool("receipt.lookupOnline");
  if (ImGui::Checkbox(i18n::tr("Look up Tracklib licence details online"), &on)) a.settings.set("receipt.lookupOnline", on);
  ui::Hint("While Calculate runs, Gridline reads the public song page of each sample named like a Tracklib download for its "
           "licence, release year, genres, key, label and region. One page at a time; nothing about you or the project is sent.");
  // K-321i: listening for licensed samples (off by default; the folder is this computer's, never the project's).
  bool listen = a.settings.getBool("receipt.listenForLicensed");
  if (ImGui::Checkbox(i18n::tr("Listen for licensed samples"), &listen)) a.settings.set("receipt.listenForLicensed", listen);
  ui::Hint("While Calculate runs, Gridline listens to the project's audio files that are of no known song and compares them "
           "with your folder of licensed samples, also pitched or played faster. A file that sounds like one is shown on the "
           "Files page; you decide whether it counts. Everything stays on this computer.");
  IndexJob& ij = IJ();
  std::string folder = a.settings.getString("receipt.licensedFolder");
  ImGui::BeginDisabled(!listen);
  const float bw = ui::ButtonRowWidth(1, 120);
  if (field("##licfolder", folder, ImGui::GetContentRegionAvail().x - bw - theme::kS2, i18n::tr("Folder of licensed samples"))) {
    a.settings.set("receipt.licensedFolder", folder);
    rebuildIndex(a);
  }
  ImGui::SameLine(0, theme::kS2);
  ImGui::BeginDisabled(folder.empty() || ij.running.load());
  if (ui::TextButton(i18n::tr("Rebuild index"), false, 120, i18n::tr("Fingerprints the folder's files again (unchanged files are kept)")))
    rebuildIndex(a);
  ImGui::EndDisabled();
  if (ij.files.load() < 0 && !ij.running.load()) {  // counted once: the prints on disk
    int n = 0;
    int64_t bytes = 0;
    std::error_code ec;
    for (const auto& de : fs::directory_iterator(fs::u8path(fingerprintDir(a)), ec))
      if (de.path().extension() == ".fp") ++n, bytes += static_cast<int64_t>(de.file_size(ec));
    ij.files = n, ij.bytes = bytes;
  }
  char b[160];
  if (ij.running.load())
    std::snprintf(b, sizeof b, i18n::tr("Fingerprinting the folder: %d %%"), static_cast<int>(ij.progress.load() * 100.0));
  else
    std::snprintf(b, sizeof b, "%s, %.1f MB", i18n::plural(ij.files.load(), "%d file in the index", "%d files in the index").c_str(),
                  static_cast<double>(ij.bytes.load()) / (1024.0 * 1024.0));
  ImGui::TextColored(theme::vec(pal().textFaint), "%s", b);
  ImGui::EndDisabled();
  ui::EndSection();
}

}  // namespace gl::receiptui

namespace gl::receiptui {

// K-321m (dev): see TrackReceiptUi.h.
void devCommand(App& a, const std::vector<std::string>& args, int frame) {
  State& s = S();
  const std::string sub = args.empty() ? "state" : args[0];
  auto nth = [&](size_t i, int def) { return args.size() > i ? std::atoi(args[i].c_str()) : def; };
  auto where = [&](const char* tag) {
    std::string sel;
    for (ObjectId id : a.playlist.selected) sel += (sel.empty() ? "" : ",") + std::to_string(id);
    bool plays = false;  // the current pattern plays the selected channel
    for (const Pattern& p : a.doc.song().patterns)
      if (p.id == a.curPattern) plays = p.notes.count(a.selChannel) || p.steps.count(a.selChannel);
    std::printf("receipt %s frame %d: clips %s zoom %d playlist %d channel %u pattern %u plays %d rack %d mixer %d focus \"%s\"\n", tag, frame,
                sel.empty() ? "-" : sel.c_str(), a.playlist.zoomSelRequest ? 1 : 0, a.showPlaylist ? 1 : 0, static_cast<unsigned>(a.selChannel),
                static_cast<unsigned>(a.curPattern), plays ? 1 : 0, a.showRack ? 1 : 0, a.showMixer ? 1 : 0, a.focusWindow.c_str());
  };
  const receipt::Timeline* tl = nullptr;
  for (const receipt::SongRow& sr : s.report.songs)
    for (const receipt::Timeline& t : sr.timelines)
      if (!tl && !t.parts.empty()) tl = &t;
  if (sub == "parts") {
    for (const receipt::SongRow& sr : s.report.songs)
      for (size_t ti = 0; ti < sr.timelines.size(); ++ti)
        for (size_t i = 0; i < sr.timelines[ti].parts.size(); ++i) {
          const receipt::RangeFrom& rf = sr.timelines[ti].parts[i];
          const Song& song = a.doc.song();
          std::string own;
          for (ObjectId o : rf.owners)
            own += (own.empty() ? "" : ",") + std::to_string(o) + (song.clip(o) ? ":clip" : song.channel(o) ? ":channel" : song.mixerTrack(o) ? ":mixer" : ":?");
          std::string from;
          for (const std::string& f : rf.from) from += (from.empty() ? "" : "; ") + f;
          std::printf("receipt part frame %d: song \"%s\" timeline %zu part %zu %.3f-%.3f owners %s from \"%s\"\n", frame, sr.key.c_str(), ti, i, rf.r.a,
                      rf.r.b, own.empty() ? "-" : own.c_str(), from.c_str());
        }
  } else if (sub == "jump") {  // as a click on the part does
    const int i = nth(1, 0);
    if (!tl || i < 0 || static_cast<size_t>(i) >= tl->parts.size() || tl->parts[static_cast<size_t>(i)].owners.empty()) {
      std::printf("receipt jump frame %d: no part %d\n", frame, i);
    } else {
      const ObjectId o = tl->parts[static_cast<size_t>(i)].owners.front();
      std::printf("receipt jump frame %d: owner %u\n", frame, static_cast<unsigned>(o));
      goToUse(a, o);
      where("jumped");
    }
  } else if (sub == "keep") {  // K-321j: as "Keep this version"
    keepVersion(a);
    std::printf("receipt keep frame %d: kept %zu\n", frame, keptSnapshots(s.saved).size());
  } else if (sub == "compare") {  // K-321j: compare with kept version <i> (0 = oldest) or a file
    const std::vector<receipt::Snapshot> kept = keptSnapshots(s.saved);
    const int i = nth(1, 0);
    if (args.size() > 1 && !std::isdigit(static_cast<unsigned char>(args[1][0]))) compareWithFile(a, args[1]);
    else if (i >= 0 && static_cast<size_t>(i) < kept.size()) compareWith(a, kept[static_cast<size_t>(i)], kept[static_cast<size_t>(i)].date);
    std::printf("receipt compare frame %d: page %d songs %zu files %zu\n", frame, s.page, s.cmp.diff.songs.size(), s.cmp.diff.files.size());
    for (const receipt::SongDiff& d : s.cmp.diff.songs) {
      const receipt::TierCross t = receipt::tierCross(d);
      std::printf("receipt compare song \"%s\": change %d used %lld->%lld tier %d->%d cross %d over %d tier %d ranges %zu\n", d.key.c_str(),
                  static_cast<int>(d.change), static_cast<long long>(d.a.usedMs), static_cast<long long>(d.b.usedMs), d.a.tier, d.b.tier,
                  static_cast<int>(t.kind), t.over, t.tier, d.ranges.size());
    }
  } else if (sub == "saveas") {  // K-321j/k: as "Save as..." with format <0..3>
    saveAs(a, nth(1, 0));
    std::printf("receipt saveas frame %d: %s\n", frame, s.lastFile.c_str());
  } else if (sub == "detail") {  // K-321k: as "Include how each sample is used" (0 / 1)
    a.settings.set("receipt.exportDetail", nth(1, 0) != 0);
    std::printf("receipt detail frame %d: %d\n", frame, a.settings.getBool("receipt.exportDetail") ? 1 : 0);
  } else if (sub == "heard") {  // K-321h: as "Measure what is heard"
    startHeard(a);
    std::printf("receipt heard frame %d: started %d step %d of %d\n", frame, J().running.load() ? 1 : 0, J().firstPhase, J().phases.load());
  } else if (sub == "later") {  // K-602 (tests): an edit that changes the sound: every clip <seconds> later, one undo step
    const double sec = args.size() > 1 ? std::atof(args[1].c_str()) : 0;
    a.doc.editSong("Move clips", [&](Song& x) {
      for (Clip& c : x.playlist) c.start += static_cast<Tick>(std::llround(sec * x.tempo / 60.0 * x.ppq));
    });
    a.syncEngine();
  } else if (sub == "changed") {  // K-602 (tests)
    std::printf("receipt changed frame %d: %d\n", frame, songChanged(a) ? 1 : 0);
  } else if (sub == "index") {  // K-321i: as "Rebuild index"
    rebuildIndex(a);
    std::printf("receipt index frame %d: started %d\n", frame, indexing() ? 1 : 0);
  } else if (sub == "indexstate") {
    std::printf("receipt indexstate frame %d: running %d files %d\n", frame, indexing() ? 1 : 0, IJ().files.load());
  } else if (sub == "matches" || sub == "match") {  // K-321i: the matches; "match use|reject <n>" as the buttons on the n-th
    std::vector<std::pair<std::string, MatchRec>> ms;
    for (const auto& [hash, json] : s.saved.matches)
      if (MatchRec m; matchFromJson(json, m)) ms.emplace_back(hash, m);
    const size_t n = static_cast<size_t>(std::max(0, nth(2, 0)));
    if (sub == "match" && n < ms.size()) useOrReject(a, ms[n].first, args.size() > 1 && args[1] == "use");
    for (const auto& [hash, json] : s.saved.matches)
      if (MatchRec m; matchFromJson(json, m))
        std::printf("receipt match frame %d: \"%s\" %s %.2f-%.2f of %.2f-%.2f semitones %.1f score %.2f\n", frame, m.name.c_str(), m.state.c_str(), m.qa,
                    m.qb, m.a, m.b, m.semitones, m.score);
    std::printf("receipt matches frame %d: %zu songs %zu\n", frame, s.saved.matches.size(), s.report.songs.size());
    for (const receipt::SongRow& sr : s.report.songs)
      for (const receipt::Timeline& t : sr.timelines)
        for (const receipt::Range& r : t.used) std::printf("receipt matchsong \"%s\": used %.2f-%.2f\n", sr.key.c_str(), r.a, r.b);
  } else if (sub == "calculate") {  // as the Calculate button
    startMeasure(a);
    std::printf("receipt calculate frame %d: phases %d\n", frame, J().phases.load());
  } else if (sub == "heardstate") {
    std::printf("receipt heardstate frame %d: page %d running %d ran %d floor %.0f null %.0f raised %d\n", frame, s.page, J().running.load() ? 1 : 0,
                s.measured.heard.ran ? 1 : 0, s.measured.heard.floorDb, s.measured.heard.nullDb, s.measured.heard.raised ? 1 : 0);
    for (const receipt::SongRow& sr : s.report.songs)
      std::printf("receipt heardsong \"%s\": read %.1f heard %.1f basis %d unsure %d tier %d\n", sr.key.c_str(), sr.seconds, sr.heardSeconds,
                  sr.heardBasis ? 1 : 0, sr.heardUnsure ? 1 : 0, sr.tier);
  } else if (sub == "basis") {  // K-321h: every song's licence on what is "heard" or "read"
    for (const receipt::SongRow& sr : s.report.songs) s.saved.songs[sr.key].basis = args.size() > 1 && args[1] == "heard" ? "heard" : "";
    commit(a);
  } else if (sub == "progress") {  // (screenshots) the progress page at step <phase> of 2, <percent>
    s.page = 1, s.demoProgress = nth(2, 42) / 100.0;
    J().phases = 2, J().phase = nth(1, 1);
  } else if (sub == "menu") {  // (screenshots) opens "versions" or "saveas"
    s.demoPopup = args.size() > 1 ? args[1] : "";
  } else if (sub == "page") {
    s.page = nth(1, s.page);
  } else if (sub == "state") {
    where("state");
  } else if (sub == "scroll") {
    s.demoScrollTo = static_cast<float>(nth(1, -1));
  } else if (sub == "hover") {
    s.demoHoverPart = nth(1, 0), s.demoHover = nth(2, 400);
  } else if (sub == "geom") {
    const State::Geom& g = s.geom;
    const ImU32 drawn = theme::mix(g.well, g.wave | IM_COL32_A_MASK, static_cast<float>((g.wave >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f);
    auto box = [](const Box& b) {
      char t[96];
      std::snprintf(t, sizeof t, "%.0f,%.0f,%.0f,%.0f", static_cast<double>(b.x0), static_cast<double>(b.y0), static_cast<double>(b.x1), static_cast<double>(b.y1));
      return std::string(t);
    };
    std::printf("receipt geom frame %d: wave cols %d contrast %.2f tip %d part %d part-box %s row-box %s tip-box %s window %s tip-over-part %d tip-over-row %d list %s scroll %.0f of %.0f edge near %d faded %d top near %d faded %d focus %08x %.0f-%.0f under-fade %d accent-text %.2f page %d menu %s\n",
                frame, g.waveCols, g.waveCols ? static_cast<double>(theme::contrastRatio(drawn, g.well)) : 0.0, g.tip ? 1 : 0, g.part,
                box(g.partBox).c_str(), box(g.rowBox).c_str(), box(g.tipBox).c_str(), box(g.win).c_str(), g.tip && overlaps(g.tipBox, g.partBox) ? 1 : 0,
                g.tip && overlaps(g.tipBox, g.rowBox) ? 1 : 0, box(g.list).c_str(), static_cast<double>(g.listScroll), static_cast<double>(g.listMax), g.edgeNear, g.edgeFaded,
                g.topNear, g.topFaded, g.focus, static_cast<double>(g.focusY0), static_cast<double>(g.focusY1), g.focusFaded,
                static_cast<double>(theme::contrastRatio(accentText(), theme::pal().surface900)), g.page, g.menu);
  }
  std::fflush(stdout);
}

}  // namespace gl::receiptui
