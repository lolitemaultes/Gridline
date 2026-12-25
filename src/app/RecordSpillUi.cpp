// Gridline - K-472 V7: the recording spill in the app (RecordSpillUi.h).
#include "RecordSpillUi.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <future>
#include <map>
#include <memory>
#include <set>
#include "ClipLockUi.h"
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "App.h"
#include "AudioRecordUi.h"
#include "DevSignal.h"
#include "RecordMoreUi.h"
#include "Theme.h"
#include "VersionsUi.h"
#include "Widgets.h"
#include "../core/Crash.h"
#include "../core/I18n.h"
#include "../core/RecordSpill.h"
#include "../core/Versions.h"
#include "../engine/AudioRecord.h"

namespace gl::recspillui {
namespace fs = std::filesystem;

namespace {

struct Sent {
  int64_t frames = 0;
  bool done = false;
};

struct State {
  std::unique_ptr<recspill::Spiller> sp;
  bool on = false;
  int run = 0;
  std::vector<Sent> sent;
  double lastBatch = 0;
  int64_t batches = 0;
  bool cardShown = false;
  bool trace = false;
  double seconds = 1.0;
  double worstUi = 0, totalUi = 0;  // interface time of update() (s)
  long long frames = 0;
  // A recovery read in flight.
  std::future<std::vector<recspill::Take>> job;
  std::string jobDir;
  // V7 follow-up: recordings kept from other sessions (pendingSpills), and recovered takes not yet saved: their spill
  // goes once the project is saved holding any of their clips.
  std::vector<crash::PendingSpill> pending;
  std::vector<std::vector<std::string>> pendingNames;
  struct Placed {
    std::string sid, pointer;
    std::vector<ObjectId> clips;
  };
  std::vector<Placed> placed;
  std::string activeDir;  // (dev: the spill folder of the recording in progress)
} g;

double monoNow() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

int recordBits(const App& a) {
  const int rb = static_cast<int>(a.settings.getNumber("audio.recordBits"));
  return rb == 24 || rb == 16 ? rb : 32;
}

TakeCommitOptions commitOptions(App& a) {  // as Stop builds them (AudioRecordUi)
  TakeCommitOptions o;
  o.dir = recordedDir(a);
  o.bits = recordBits(a);
  o.sampleRate = a.engine.sampleRate();
  o.naming = a.settings.getNumber("record.naming") > 0.5 ? TakeCommitOptions::Naming::Input : TakeCommitOptions::Naming::Insert;
  o.nameTracks = a.settings.getBool("record.nameTracks");
  o.lanes = a.settings.getBool("record.takeLanes");
  o.punchFade = recmore::punchFadeSeconds(a);
  return o;
}

std::string reasonText(int errnum, const std::string& reason) {
  if (errnum == ENOSPC) return reason.find("free space") != std::string::npos ? i18n::tr("the disk has too little free space") : i18n::tr("the disk is full");
#ifdef EDQUOT
  if (errnum == EDQUOT) return i18n::tr("the disk quota is reached");
#endif
  return i18n::tr("a write to the disk failed");
}

void card(App& a) {
  if (g.cardShown) return;
  g.cardShown = true;
  const int e = g.sp ? g.sp->stopErrno() : ENOSPC;
  const std::string why = g.sp ? g.sp->stopReason() : std::string();
  std::fprintf(stderr, "recspill stopped: errno %d (%s) after %lld spills\n", e, why.c_str(), spills());  // (tests read it)
  char b[512];
  std::snprintf(b, sizeof b, i18n::tr("Recording protection paused: %s. The recording goes on; Stop saves it as always."),
                reasonText(e, why).c_str());
  a.notify(b, false, why);
  if (!a.toasts.empty()) a.toasts.back().lead = true, a.toasts.back().warning = true;
}

std::string sessionOfDir(const std::string& dir) {
  fs::path p = fs::u8path(dir);
  if (!p.has_filename()) p = p.parent_path();
  return p.filename().u8string();
}

const crash::PendingSpill* pendingAt(size_t i) { return i < g.pending.size() ? &g.pending[i] : nullptr; }

std::string whenOf(const crash::PendingSpill& p) { return p.time > 0 ? crash::incidentLabel(p.time) : std::string(); }

void discardAsk(App& a, size_t i) {
  const crash::PendingSpill* p = pendingAt(i);
  if (!p) return;
  a.confirm = {};
  a.confirm.open = true;
  a.confirm.title = i18n::tr("Discard the recording?");
  a.confirm.subtitle = i18n::plural(p->takes, "%d take kept after Gridline closed unexpectedly (%s) is deleted from this computer.",
                                    "%d takes kept after Gridline closed unexpectedly (%s) are deleted from this computer.",
                                  takeList(i < g.pendingNames.size() ? g.pendingNames[i] : std::vector<std::string>{}));
  a.confirm.okLabel = i18n::N_("Discard");  // (English: the dialog's button translates it)
  a.confirm.action = [&a, pointer = p->pointer, sid = p->sessionId] {
    recspill::removeSpill(pointer, sid);
    std::fprintf(stderr, "recspill discarded %s\n", sid.c_str());  // (tests read it)
    refreshPending(a);
    a.notify(i18n::tr("Discarded the recording"));
  };
}

}  // namespace

bool active() { return g.on; }
long long spills() { return g.sp && g.on ? static_cast<long long>(g.sp->spills()) : 0; }

void begin(App& a) {
  if (g.on) end(a, {}, false);
  if (!g.sp) g.sp = std::make_unique<recspill::Spiller>();
  if (const char* t = std::getenv("GRIDLINE_DEV_SPILL_TRACE"); t && *t && *t != '0') g.trace = true;
  if (const char* s = std::getenv("GRIDLINE_DEV_SPILL_SECONDS")) g.seconds = std::max(0.05, std::atof(s));
  g.sp->setHashing(g.trace);
  std::string sid = crash::sessionId();
  if (sid.empty()) sid = std::to_string(static_cast<long long>(std::time(nullptr))) + "-0";
  const std::string store = versionsui::storeDir(a);
  const fs::path base = store.empty() ? fs::u8path(versions::defaultRoot(a.configDir())) : fs::u8path(store);
  const std::string dir = (base / "recording" / fs::u8path(sid)).u8string();
  const std::string pointer = (fs::u8path(crash::recoveryDir(a.configDir())) / (sid + ".recording")).u8string();
  std::error_code ec;
  fs::create_directories(fs::u8path(crash::recoveryDir(a.configDir())), ec);
  const std::string project = !a.projectPath.empty() ? a.projectPath : a.openedFrom;
  int armed = 0;
  for (const auto& m : a.doc.song().mixer) armed += m.armed ? 1 : 0;
  const int64_t expected = 60 * std::max(1, armed) * recspill::bytesPerSecond(2, a.engine.sampleRate(), recordBits(a));  // a minute of every armed track
  g.sent.clear();
  g.batches = 0;
  g.worstUi = g.totalUi = 0;
  g.frames = 0;
  g.cardShown = false;
  g.lastBatch = monoNow();
  std::string why;
  g.activeDir = dir;
  g.on = g.sp->start(dir, pointer, project, ++g.run, expected, &why);
  std::fprintf(stderr, "recspill start: %s %s\n", g.on ? "on" : "off", g.on ? dir.c_str() : why.c_str());  // (tests read it)
  if (!g.on && g.sp->stopped()) {
    g.on = true;  // (no spill: the card says so once; end() clears it)
    card(a);
  }
}

void update(App& a) {
  if (!g.on || !g.sp) return;
  if (g.sp->stopped()) return card(a);
  const double t0 = monoNow();
  struct Timed {
    double t0;
    ~Timed() {
      const double dt = monoNow() - t0;
      g.worstUi = std::max(g.worstUi, dt), g.totalUi += dt, ++g.frames;
    }
  } timed{t0};
  const std::vector<RecordedTake>& takes = a.audioRec.takes();
  if (g.sent.size() < takes.size()) g.sent.resize(takes.size());
  const Song& s = a.doc.song();
  TakeCommitOptions o;
  o.naming = a.settings.getNumber("record.naming") > 0.5 ? TakeCommitOptions::Naming::Input : TakeCommitOptions::Naming::Insert;
  o.lanes = a.settings.getBool("record.takeLanes");
  for (size_t i = 0; i < takes.size(); ++i) {
    const RecordedTake& t = takes[i];
    if (t.punchIn && !t.padInDone) continue;  // (its frames before the punch are put in front first)
    Sent& st = g.sent[i];
    const int64_t n = t.frames();
    const bool closing = t.done && !(t.punchOut && !t.padOutDone) && !st.done;
    if (n <= st.frames && !closing) continue;
    const TakePlacement pl = takePlacement(s, takes, i, o);
    recspill::TakeInfo info;
    info.mixer = t.mixer;
    info.startTick = t.startTick;
    info.pass = t.pass;
    info.channels = pl.stereo ? 2 : 1;
    info.sampleRate = a.engine.sampleRate();
    info.bits = recordBits(a);
    info.name = pl.name;
    info.punchIn = t.punchIn, info.punchOut = t.punchOut;
    info.punchInTick = t.punchInTick, info.punchOutTick = t.punchOutTick;
    info.padBefore = t.padBefore, info.padAfter = t.padAfter;
    info.done = closing;
    std::vector<float> L, R;
    if (n > st.frames) {
      const auto from = static_cast<std::ptrdiff_t>(st.frames), to = static_cast<std::ptrdiff_t>(n);
      L.assign(t.L.begin() + from, t.L.begin() + to);
      if (pl.stereo) R.assign(t.R.begin() + from, t.R.begin() + to);
    }
    if (g.trace && st.frames == 0 && n > 0)
      std::fprintf(stderr, "recspill take %zu mixer %u pass %d channels %d tick %.6f\n", i, static_cast<unsigned>(t.mixer), t.pass, info.channels,
                   t.startTick);
    st.frames = n;
    if (closing) st.done = true;
    g.sp->feed(static_cast<int>(i), info, std::move(L), std::move(R));
  }
  const double now = monoNow();
  if (now - g.lastBatch >= g.seconds) {
    g.lastBatch = now;
    g.sp->endBatch();
    ++g.batches;
    if (g.trace)
      for (size_t i = 0; i < g.sent.size(); ++i)
        std::fprintf(stderr, "recspill batch %lld take %zu frames %lld hash %016llx\n", static_cast<long long>(g.batches), i,
                     static_cast<long long>(g.sp->fedFrames(static_cast<int>(i))), static_cast<unsigned long long>(g.sp->fedHash(static_cast<int>(i))));
  }
}

void end(App& a, const std::vector<std::string>& committed, bool keep) {
  (void)a;
  if (!g.on) return;
  g.on = false;
  if (!g.sp) return;
  // K-472 V9: the takes are on the disk before their spill goes (every system); one that is not keeps the spill, so
  // the next start offers the recording back.
  std::string why;
  const bool onDisk = keep || recspill::committedOnDisk(committed, &why);
  if (!onDisk) std::fprintf(stderr, "recspill end: spill kept: %s\n", why.c_str());  // (tests read it)
  const long long n = static_cast<long long>(g.sp->spills());
  g.sp->finish(!keep && onDisk);
  std::fprintf(stderr, "recspill end: %s after %lld spills; interface %.3f ms worst frame, %.3f ms mean over %lld frames; worker %.1f ms worst spill\n",
               keep ? "kept" : "removed", n, g.worstUi * 1000, g.frames ? g.totalUi * 1000 / static_cast<double>(g.frames) : 0.0, g.frames,
               g.sp->worstBatchSeconds() * 1000);  // (tests read it)
}

void recover(App& a, const std::string& dir) {
  (void)a;
  if (g.job.valid() || dir.empty()) return;
  g.jobDir = dir;
  g.job = std::async(std::launch::async, [dir] { return recspill::readFolder(dir); });
}

void frame(App& a) {
  if (!g.job.valid() || g.job.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
  std::vector<recspill::Take> got = g.job.get();
  const Song& before = a.doc.song();
  std::vector<RecordedTake> takes;
  std::vector<uint64_t> hashes;
  std::set<ObjectId> missing;  // mixer tracks the project no longer has
  for (recspill::Take& k : got) {
    if (k.frames() < 64) continue;  // (as Stop drops them)
    RecordedTake t;
    t.mixer = static_cast<ObjectId>(k.info.mixer);
    if (!before.mixerTrack(t.mixer)) missing.insert(t.mixer);
    t.startTick = k.info.startTick;
    t.pass = k.info.pass;
    t.done = true;
    hashes.push_back(recspill::hashFrames(k.L.data(), k.R.empty() ? nullptr : k.R.data(), k.frames(), k.info.channels, recspill::kHashSeed));
    t.L = std::move(k.L);
    t.R = k.R.empty() ? t.L : std::move(k.R);
    t.punchIn = k.info.punchIn, t.punchOut = k.info.punchOut;
    t.punchInTick = k.info.punchInTick, t.punchOutTick = k.info.punchOutTick;
    t.padBefore = k.info.padBefore, t.padAfter = k.info.padAfter;
    t.padInDone = t.padOutDone = true;
    takes.push_back(std::move(t));
  }
  if (takes.empty()) {
    devsig::reach("recspill-recovered");
    std::fprintf(stderr, "recspill recovered 0 takes\n");
    a.notify(i18n::tr("The recording could not be read back"), true, g.jobDir);
    return;
  }
  TakeCommitOptions o = commitOptions(a);
  o.bits = got.empty() ? o.bits : got.front().info.bits;
  o.sampleRate = got.empty() ? o.sampleRate : got.front().info.sampleRate;
  TakeCommitResult r;
  std::vector<int> moved(takes.size(), -1);
  const Document::PastLocks whole(a.doc);  // K-581
  a.doc.editSong("Recover recording", [&](Song& x) {
    std::vector<PlaylistTrack> tracks0 = x.tracks;  // (a take of a missing track names no track it does not stay on)
    r = commitTakes(x, takes, o);
    // A take whose mixer track is gone: onto a new audio track below the used ones (each such track one).
    std::map<ObjectId, int> fresh;
    int next = 0;
    for (const Clip& c : x.playlist) next = std::max(next, c.track + 1);
    for (size_t i = 0; i < r.clips.size(); ++i) {
      const RecordedTake& t = takes[r.takeIndex[i]];
      if (!missing.count(t.mixer)) continue;
      auto it = fresh.find(t.mixer);
      if (it == fresh.end()) {
        while (next < kMaxPlaylistTracks - 1 && next < static_cast<int>(x.tracks.size()) &&
               (!x.tracks[static_cast<size_t>(next)].name.empty() || cliplock::locked(x, next)))
          ++next;
        it = fresh.emplace(t.mixer, next++).first;
        if (static_cast<int>(x.tracks.size()) <= it->second) x.tracks.resize(static_cast<size_t>(it->second) + 1);
        PlaylistTrack& pt = x.tracks[static_cast<size_t>(it->second)];
        pt.mode = TrackMode::Audio;
        if (const Channel* ch = x.channel(r.channels[i])) pt.name = ch->name;
      }
      if (Clip* c = x.clip(r.clips[i])) c->track = it->second;
      moved[r.takeIndex[i]] = it->second;
    }
    // The track commitTakes first put such a take on keeps its name and lanes unless another recovered take stays there.
    std::set<int> stays;
    for (size_t i = 0; i < r.clips.size(); ++i)
      if (const Clip* c = x.clip(r.clips[i])) stays.insert(c->track);
    for (size_t i = 0; i < r.clips.size(); ++i) {
      const RecordedTake& t = takes[r.takeIndex[i]];
      if (!missing.count(t.mixer)) continue;
      const int from = r.tracks[i];
      if (from < 0 || stays.count(from) || static_cast<size_t>(from) >= x.tracks.size()) continue;
      if (static_cast<size_t>(from) < tracks0.size()) {
        x.tracks[static_cast<size_t>(from)].name = tracks0[static_cast<size_t>(from)].name;
        x.tracks[static_cast<size_t>(from)].takeLanes = tracks0[static_cast<size_t>(from)].takeLanes;
      } else {
        x.tracks[static_cast<size_t>(from)].name.clear();
      }
    }
  });
  std::fprintf(stderr, "recspill recovered %zu takes into %zu clips%s%s\n", takes.size(), r.clips.size(), r.error.empty() ? "" : ": ",
               r.error.c_str());  // (tests read it)
  for (size_t i = 0; i < r.clips.size(); ++i) {
    const Clip* c = a.doc.song().clip(r.clips[i]);
    const size_t ti = r.takeIndex[i];
    std::fprintf(stderr, "recspill recovered take %zu mixer %u pass %d tick %.6f track %d start %lld length %lld lane %d frames %lld hash %016llx new-track %d\n", ti,
                 static_cast<unsigned>(takes[ti].mixer), takes[ti].pass, takes[ti].startTick, c ? c->track : -1, c ? static_cast<long long>(c->start) : -1LL,
                 c ? static_cast<long long>(c->length) : -1LL, c ? c->take : -1, static_cast<long long>(takes[ti].frames()),
                 static_cast<unsigned long long>(hashes[ti]), moved[ti]);
  }
  devsig::reach("recspill-recovered");
  if (!r.error.empty()) a.notify("Recording: " + r.error, true);
  if (!r.clips.empty()) {
    const std::string sid = sessionOfDir(g.jobDir);
    if (r.error.empty()) g.placed.push_back({sid, (fs::u8path(crash::recoveryDir(a.configDir())) / (sid + ".recording")).u8string(), r.clips});
    a.notify(i18n::plural(static_cast<long>(r.clips.size()), "Recovered %d recorded take into the playlist. Save the project to keep it.",
                          "Recovered %d recorded takes into the playlist. Save the project to keep them."));
    cliplockui::placedElsewhere(a, r.clips, r.lockedFrom);
    a.playlist.selected.clear();
    a.playlist.selected.insert(r.clips.begin(), r.clips.end());
  }
}

void projectSaved(App& a) {
  // Recovered takes saved in the project file: their spill has served (a recovery undone before the save keeps it).
  const Song& s = a.doc.song();
  bool changed = false;
  for (size_t i = 0; i < g.placed.size();) {
    bool held = false;
    for (ObjectId id : g.placed[i].clips) held = held || s.clip(id) != nullptr;
    if (!held) {
      ++i;
      continue;
    }
    recspill::removeSpill(g.placed[i].pointer, g.placed[i].sid);
    std::fprintf(stderr, "recspill removed %s: its recovered takes are saved\n", g.placed[i].sid.c_str());  // (tests read it)
    g.placed.erase(g.placed.begin() + static_cast<std::ptrdiff_t>(i));
    changed = true;
  }
  if (changed) refreshPending(a);
}

void refreshPending(App& a) {
  g.pending = crash::pendingSpills(a.configDir());
  g.pendingNames.clear();
  for (const crash::PendingSpill& p : g.pending) g.pendingNames.push_back(recspill::takeNames(p.dir));
}

int pendingCount() { return static_cast<int>(g.pending.size()); }

std::string takeList(const std::vector<std::string>& names) {
  std::string out;
  const size_t shown = names.size() > 3 ? 2 : names.size();
  for (size_t i = 0; i < shown; ++i) out += (i ? ", \"" : "\"") + names[i].substr(0, 80) + "\"";
  if (names.size() > shown) {
    char b[160];
    std::snprintf(b, sizeof b, i18n::tr("and %s more"), std::to_string(names.size() - shown).c_str());
    out += std::string(" ") + b;
  }
  return out;
}

namespace {
std::string recoverLabel(size_t i) {
  const crash::PendingSpill& p = g.pending[i];
  std::string l = i18n::plural(p.takes, "Recover recording (%d take)", "Recover recording (%d takes)");
  if (g.pending.size() > 1 && p.time > 0) l += " \xC2\xB7 " + whenOf(p);
  return l;
}
std::string discardLabel(size_t i) {
  const crash::PendingSpill& p = g.pending[i];
  std::string l = i18n::plural(p.takes, "Discard recording (%d take)...", "Discard recording (%d takes)...");
  if (g.pending.size() > 1 && p.time > 0) l += " \xC2\xB7 " + whenOf(p);
  return l;
}
}  // namespace

void menuItems(App& a) {
  if (g.pending.empty()) return;
  for (size_t i = 0; i < g.pending.size(); ++i) {
    ImGui::PushID(static_cast<int>(i));
    if (ImGui::MenuItem(recoverLabel(i).c_str(), nullptr, false, !g.job.valid())) recover(a, g.pending[i].dir);
    ImGui::PopID();
  }
  for (size_t i = 0; i < g.pending.size(); ++i) {
    ImGui::PushID(static_cast<int>(1000 + i));
    if (ImGui::MenuItem(discardLabel(i).c_str())) discardAsk(a, i);
    ImGui::PopID();
  }
}

void versionsCard(App& a, float width) {
  static size_t told = 0;  // (tests read it: once per count)
  if (g.pending.size() != told && std::getenv("GRIDLINE_DEV_SPILL_TRACE")) {
    told = g.pending.size();
    std::fprintf(stderr, "recspill versions card: %zu%s%s\n", g.pending.size(), g.pending.empty() ? "" : " | ", g.pending.empty() ? "" : recoverLabel(0).c_str());
  }
  if (g.pending.empty()) return;
  const theme::Palette& P = theme::pal();
  ui::Label("RECORDING KEPT AFTER A CRASH");
  for (size_t i = 0; i < g.pending.size(); ++i) {
    const crash::PendingSpill& p = g.pending[i];
    ImGui::PushID(static_cast<int>(i));
    const std::string names = takeList(i < g.pendingNames.size() ? g.pendingNames[i] : std::vector<std::string>{});
    std::string text = i18n::plural(p.takes, "%d take was kept up to the crash (%s).", "%d takes were kept up to the crash (%s).", names);
    if (p.time > 0) text = whenOf(p) + "  " + text;
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::max(120.0f, width));
    ImGui::TextColored(theme::vec(P.text), "%s", text.c_str());
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(0, theme::kS1));
    ImGui::BeginDisabled(g.job.valid());
    if (ui::PrimaryButton(i18n::N_("Recover recording"), 0, "Places the takes where they were recorded, as one undo step")) recover(a, p.dir);
    ImGui::EndDisabled();
    ImGui::SameLine(0, theme::kS2);
    if (ui::DangerButton(i18n::N_("Discard recording..."), false, 0, "Deletes the kept takes from this computer (asks first)")) discardAsk(a, i);
    ImGui::PopID();
    ImGui::Dummy(ImVec2(0, theme::kS2));
  }
  ImGui::Separator();
  ImGui::Dummy(ImVec2(0, theme::kS2));
}

void devCommand(App& a, const std::vector<std::string>& args) {
  const std::string c = args.empty() ? std::string() : args[0];
  const size_t n = args.size() > 1 ? static_cast<size_t>(std::max(0, std::atoi(args[1].c_str()))) : 0;
  if (c == "pending") {
    refreshPending(a);
    std::printf("recspill pending: %zu\n", g.pending.size());
    for (size_t i = 0; i < g.pending.size(); ++i)
      std::printf("  pending %zu %s takes %d in-store %d | %s | %s | %s\n", i, g.pending[i].sessionId.c_str(), g.pending[i].takes,
                  !versionsui::storeDir(a).empty() && g.pending[i].dir.rfind(versionsui::storeDir(a), 0) == 0 ? 1 : 0, recoverLabel(i).c_str(),
                  discardLabel(i).c_str(), takeList(g.pendingNames[i]).c_str());
  } else if (c == "recover") {
    if (const crash::PendingSpill* p = pendingAt(n)) recover(a, p->dir);
    std::printf("recspill recover: %s\n", pendingAt(n) ? "started" : "none");
  } else if (c == "discard") {
    discardAsk(a, n);
    std::printf("recspill discard: %s | %s | %s\n", a.confirm.open ? a.confirm.title.c_str() : "-", a.confirm.subtitle.c_str(), a.confirm.okLabel.c_str());
  } else if (c == "names") {  // "names <n>": how n takes are named in a sentence (Take 1, Take 2, ...)
    std::vector<std::string> v;
    for (size_t k = 1; k <= n; ++k) v.push_back("Take " + std::to_string(k));
    std::printf("recspill names %zu: (%s)\n", n, takeList(v).c_str());
  } else if (c == "active") {  // the recording in progress: its spill folder's files (and the versions store it is in)
    size_t files = 0;
    std::error_code ec;
    for (fs::directory_iterator it(fs::u8path(g.activeDir), ec), end; !ec && it != end; it.increment(ec)) ++files;
    std::printf("recspill active: %s files %zu in-store %d\n", g.on ? "on" : "off", files,
                !versionsui::storeDir(a).empty() && g.activeDir.rfind(versionsui::storeDir(a), 0) == 0 ? 1 : 0);
  } else if (c == "confirm") {  // the open question's OK (as its button: the action, then the question closes)
    const bool open = static_cast<bool>(a.confirm.action);
    if (open) {
      auto f = std::move(a.confirm.action);
      a.confirm = {};
      if (ImGui::GetCurrentContext() && ImGui::GetCurrentContext()->OpenPopupStack.Size > 0) ImGui::ClosePopupToLevel(0, true);
      f();
    }
    std::printf("recspill confirm: %s\n", open ? "done" : "none");
  }
  std::fflush(stdout);
}

}  // namespace gl::recspillui
