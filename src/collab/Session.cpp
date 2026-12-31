// Gridline - J-111 collaboration: session. See Session.h and DESIGN notes in docs/collaboration.md.
#include "Session.h"
#include "LocalState.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <numeric>
#include "../core/I18n.h"
#include "../core/Log.h"
#include "../core/PluginInfo.h"
#include "../core/PluginStandIn.h"
#include "../core/Project.h"
#include "../core/ProjectInterop.h"
#include "../core/ReceiptHashes.h"
#include "../core/ReceiptOrigin.h"
#include "../core/RemoteFs.h"
#include "../core/TrackModes.h"
#include "../core/TrackOrder.h"
#include "../core/Update.h"
#include "../engine/Sample.h"
#include "../core/ClampSafe.h"
#include "../packs/modulation/junction.h"

namespace fs = std::filesystem;

namespace gl::collab {

namespace {

// K-480 Q6: each entry of the song JSON's surround.foldFiles through `fn`, then sorted and unique again.
void foldFilesJson(Json& song, const std::function<void(std::string&)>& fn) {
  auto su = song.object.find("surround");
  if (su == song.object.end() || !su->second.is(Json::Type::Object)) return;
  auto ff = su->second.object.find("foldFiles");
  if (ff == su->second.object.end() || !ff->second.is(Json::Type::Array)) return;
  std::vector<std::string> v;
  for (Json& e : ff->second.array)
    if (e.is(Json::Type::String)) {
      fn(e.str);
      if (!e.str.empty()) v.push_back(e.str);
    }
  std::sort(v.begin(), v.end());
  v.erase(std::unique(v.begin(), v.end()), v.end());
  ff->second.array.clear();
  for (auto& f : v) ff->second.array.push_back(Json::makeString(f));
}

constexpr const char* kDir = ".gridline-collab";


double nowMsOf(const std::function<uint64_t()>& f) {
  if (f) return static_cast<double>(f());
  return static_cast<double>(
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
}

std::string lowerExt(const std::string& p) {
  std::string e = fs::path(p).extension().string();
  for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  if (e.size() > 12) e = e.substr(0, 12);
  return e;
}

bool isHexName(const std::string& stem) {
  if (stem.size() != 64) return false;
  for (char c : stem)
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  return true;
}

// A safe "Audio/<sha256>.<ext>" name (no folders, no dots tricks).
bool safeAudioName(const std::string& rel) {
  if (rel.rfind("Audio/", 0) != 0) return false;
  const std::string f = rel.substr(6);
  if (f.empty() || f.find('/') != std::string::npos || f.find('\\') != std::string::npos || f.find("..") != std::string::npos)
    return false;
  const size_t dot = f.find('.');
  return isHexName(dot == std::string::npos ? f : f.substr(0, dot));
}

// K-643: only what a built-in plugin loads joins a shared project: sounds, sample banks and maps, pictures, the
// manifest of a folder, and Gridline's own state and analysis files. A sound file under another name (or none) is
// known by how it starts. The rest stays on this computer, named as a missing file to the others.
bool joinsProject(const std::string& path) {
  static const std::set<std::string> kinds = {".sf2", ".sf3", ".sfz", ".png", ".jpg", ".jpeg", ".jpe", ".bmp", ".gif", ".tga", ".psd", ".hdr",
                                              kFolderManifestExt, ".glstate", ".glpitch"};
  if (isAudioFile(path) || kinds.count(lowerExt(path))) return true;
  char head[12] = {};
  std::ifstream f(path, std::ios::binary);
  if (!f.read(head, sizeof head)) return false;
  const std::string h(head, sizeof head);
  const auto starts = [&](const char* s) { return h.rfind(s, 0) == 0; };
  const auto b = [&](size_t i) { return static_cast<unsigned char>(h[i]); };
  if (b(0) == 0xFF && ((b(1) & 0xF6) == 0xF0 || (b(1) & 0xE6) == 0xE2)) return true;  // AAC or MP3 frames without a tag
  return ((starts("RIFF") || starts("RIFX") || starts("RF64")) && h.compare(8, 4, "WAVE") == 0) || (starts("FORM") && h.compare(8, 3, "AIF") == 0) ||
         starts("fLaC") || starts("OggS") || starts("wvpk") || starts("caff") || starts("ID3") || h.compare(4, 7, "ftypM4A") == 0 ||
         (starts("CAT ") && h.compare(8, 4, "REX2") == 0);
}

// K-643: a file of the project itself, not a link to one somewhere else: in a shared folder another member could have put
// a link there, and what it leads to would be sent.
bool sendable(const std::string& path) {
  std::error_code ec;
  return fs::symlink_status(path, ec).type() == fs::file_type::regular;
}

// A plugin's state file holds what its name says (Audio/<sha256>.glstate).
bool isItsName(const std::string& path) {
  return update::sha256File(path) == fs::path(path).stem().string();
}

Json memberJson(const Member& m) {
  Json j = Json::makeObject();
  j.object["sign"] = Json::makeString(crypto::toHex(m.signPublic.data(), 32));
  j.object["dh"] = Json::makeString(crypto::toHex(m.dhPublic.data(), 32));
  j.object["slot"] = Json::makeNumber(m.slot);
  j.object["name"] = Json::makeString(m.name);
  j.object["by"] = Json::makeString(siteHex(m.by));
  j.object["joined"] = Json::makeNumber(static_cast<double>(m.joinedMs));
  return j;
}

bool memberFrom(const std::string& key, const Json& j, Member& m) {
  m.site = siteFromHex(key);
  std::string s, d;
  if (!crypto::fromHex(j.text("sign"), s) || !crypto::keyFrom(s, m.signPublic)) return false;
  if (crypto::fromHex(j.text("dh"), d)) crypto::keyFrom(d, m.dhPublic);
  if (crypto::siteOf(m.signPublic) != m.site) return false;  // the key decides the id
  m.slot = static_cast<int>(j.num("slot", 0));
  m.name = j.text("name");
  m.by = siteFromHex(j.text("by"));
  m.joinedMs = static_cast<uint64_t>(j.num("joined", 0));
  return true;
}

// Plugin objects inside a project JSON (they have "type" and "params").
void forEachPluginJson(Json& j, const std::function<void(Json&)>& fn, int depth = 0) {
  if (depth > 40) return;
  if (j.is(Json::Type::Object)) {
    const Json* t = j.find("type");
    const Json* p = j.find("params");
    if (t && t->is(Json::Type::String) && p && p->is(Json::Type::Array)) fn(j);
    for (auto& [k, v] : j.object) forEachPluginJson(v, fn, depth + 1);
  } else if (j.is(Json::Type::Array)) {
    for (auto& v : j.array) forEachPluginJson(v, fn, depth + 1);
  }
}

// ---- K-643: a path from the shared project is never a file here ----
//
// Only two kinds of name may come from the others: "Audio/<sha256>.<ext>", which is a file of the project, and a
// bare name, which is a missing one. Anything else becomes its bare name before a song is made of it, without a
// look at the disk (a look alone would already reach another computer when the path names a network place).
bool foreignName(std::string& p) {
  if (safeAudioName(p)) return false;
  std::string n = nameInPath(p);
  while (!n.empty() && (n.back() == '/' || n.back() == '\\')) n.pop_back();
  if (n.size() >= 2 && std::isalpha(static_cast<unsigned char>(n[0])) && n[1] == ':') n.erase(0, 2);  // "C:name": the drive's current folder
  if (!p.empty() && (n.empty() || n == "." || n == "..")) n = "file";
  if (n == p) return false;
  p = std::move(n);
  return true;
}

// The same over every reference of a project's JSON. Wider than forEachPluginJson: a state counts with its type and
// data alone, as the project reader takes it.
void foreignRefs(Json& j, int depth = 0) {
  if (depth > 40) {  // deeper than any project: nothing is read there
    j = Json();
    return;
  }
  if (j.is(Json::Type::Object)) {
    const Json* t = j.find("type");
    auto d = j.object.find("data");
    if (t && t->is(Json::Type::String) && d != j.object.end() && d->second.is(Json::Type::String) && !d->second.str.empty()) {
      PluginState st;
      st.type = t->str;
      st.data = d->second.str;
      if (forEachStateRef(st, [](std::string& p, bool) { foreignName(p); })) d->second.str = st.data;
    }
    for (auto& [k, v] : j.object) foreignRefs(v, depth + 1);
  } else if (j.is(Json::Type::Array)) {
    for (auto& v : j.array) foreignRefs(v, depth + 1);
  }
}

// The Track Receipt names files by their content or by a bare name; a path is never looked up.
bool foreignReceipt(Json& receipt) {
  const bool files = receipt::relinkSavedFiles(receipt, {}, [](const std::string& p) { return receipt::hashFromName(p); });
  return receipt::dropPathsFromTrail(receipt) || files;
}

// A whole project's JSON: its references, its receipt and folded files, and the same inside its checkpoints
// (`known`: checkpoint texts that have been through here).
void foreignSong(Json& song, const std::vector<HistoryCheckpoint>* known = nullptr) {
  foreignRefs(song);
  foldFilesJson(song, [](std::string& p) { foreignName(p); });
  if (auto r = song.object.find("trackReceipt"); r != song.object.end()) foreignReceipt(r->second);
  auto cps = song.object.find("historyCheckpoints");
  if (cps == song.object.end() || !cps->second.is(Json::Type::Array)) return;
  for (Json& c : cps->second.array) {
    auto t = c.is(Json::Type::Object) ? c.object.find("snapshotJson") : c.object.end();
    if (t == c.object.end() || !t->second.is(Json::Type::String)) continue;
    std::string& text = t->second.str;
    if (known && std::any_of(known->begin(), known->end(), [&](const HistoryCheckpoint& k) { return k.snapshotJson() == text; })) continue;
    Json then;
    if (!jsonParse(text, then) || !then.is(Json::Type::Object)) continue;  // (nothing can be restored from it)
    const std::string was = jsonCompact(then);
    then.object.erase("historyCheckpoints");
    foreignSong(then);
    if (std::string now = jsonCompact(then); now != was) text = std::move(now);
  }
}

Json floToJson(const FlOrigin& f) {
  Json j = Json::makeObject();
  for (const auto& [k, v] : f.blobs) j.object[k] = Json::makeString(crypto::toB64url(v));
  return j;
}

FlOrigin floFromJson(const Json& j) {
  FlOrigin f;
  if (!j.is(Json::Type::Object)) return f;
  for (const auto& [k, v] : j.object) {
    std::string bytes;
    if (v.is(Json::Type::String) && crypto::fromB64url(v.str, bytes)) f.blobs[k] = std::move(bytes);
  }
  return f;
}

// K-566: what the others get instead ("a member holds it").
Json floHeldJson(bool held) {
  Json j = Json::makeObject();
  if (held) j.object["held"] = Json::makeNumber(1);
  return j;
}

std::string readCollabFileText(const std::string& folder) {
  std::string t;
  readFileText((fs::path(folder) / kDir / "collab.json").string(), t, 1 << 20);
  return t;
}

// ---- element JSON (J-111 incremental diff / apply): songToJson of a song
// holding only that element, so the format is exactly a project file's.
const char* const kLists[] = {"channels", "patterns", "playlist", "mixer", "automations"};
bool isList(const std::string& k) {
  for (const char* l : kLists)
    if (k == l) return true;
  return false;
}
const char* const kScalars[] = {"tempo", "swing", "masterPitch"};
bool isScalar(const std::string& k) {
  for (const char* l : kScalars)
    if (k == l) return true;
  return false;
}

Song skeleton(const Song& cur) {
  Song t;
  t.tracks.clear();
  t.ppq = cur.ppq;
  return t;
}

Json listJsonOf(const Song& cur, const std::string& kind, int only) {
  Song t = skeleton(cur);
  auto pick = [only](auto& dst, const auto& src) {
    if (only >= 0) dst.push_back(src[static_cast<size_t>(only)]);
    else dst = src;
  };
  if (kind == "channels") pick(t.channels, cur.channels);
  else if (kind == "patterns") pick(t.patterns, cur.patterns);
  else if (kind == "playlist") pick(t.playlist, cur.playlist);
  else if (kind == "mixer") pick(t.mixer, cur.mixer);
  else if (kind == "automations") pick(t.automations, cur.automations);
  Json j = songToJson(t, false);
  const Json* l = j.find(kind);
  return l ? *l : Json();  // Null: the key is not written (an empty optional list)
}

// Everything but the five lists and flOrigin (small: compared and diffed whole). One list of fields
// for restOf, restEqual and the shadow copy in diffIncremental (K-314 B-01: three hand-kept copies of
// it drifted apart, so slidesAnyColour, flExportGridline and workspaceCopy never reached a
// collaborator and a remote change wrote their defaults over them). tests/test_k314b.cpp checks that
// every saved Song field is either copied here or named as one of the exceptions it lists.
void copyRest(Song& t, const Song& c) {
  t.info = c.info;
  t.ppq = c.ppq;
  t.tempo = c.tempo;
  t.timeSigNum = c.timeSigNum;
  t.timeSigDen = c.timeSigDen;
  t.swing = c.swing;
  t.swingNotes = c.swingNotes;  // K-151: was missing, so "Swing piano roll notes" never reached collaborators
  t.groove = c.groove;          // K-151: the swing preset / groove
  t.slidesAnyColour = c.slidesAnyColour;  // K-314 B-01: older projects' slides (saved "slidesByColour")
  t.slidesVelocity = c.slidesVelocity;    // GitHub #87: slides glide velocity (older projects: saved off)
  t.masterPitch = c.masterPitch;
  t.nextId = c.nextId;
  t.tracks = c.tracks;
  t.links = c.links;
  t.modLinks = c.modLinks;
  t.lfos = c.lfos;  // K-247: the LFO board
  t.markers = c.markers;
  t.channelGroups = c.channelGroups;
  t.patternGroups = c.patternGroups;
  t.live = c.live;
  t.perform = c.perform;  // K-100: the Pads view's crossfader, its curve and the performance macros (shared as any fader)
  t.keptSends = c.keptSends;  // K-112c checkpoint 57 (N56-01): Clips' kept sends are song data
  t.arrangements = c.arrangements;
  t.currentArrangement = c.currentArrangement;
  t.autoCrossfades = c.autoCrossfades;
  t.panLaw = c.panLaw;  // the Stage's pan law and room
  t.stage = c.stage;
  t.stageRooms = c.stageRooms;  // K-224
  t.surround = c.surround;      // K-480: the surround layout (the tracks' places travel with the mixer list)
  // K-112B (checkpoint 52): the cycle area and the Project End marker are song data (Smooth writes
  // them); they were missing here, so they never reached a collaborator and a remote edit dropped them.
  t.cycleStart = c.cycleStart, t.cycleEnd = c.cycleEnd, t.cycleOn = c.cycleOn;
  t.projectEnd = c.projectEnd;
  t.smooth.controls = c.smooth.controls;  // K-112D D6 (R12-03): Smooth's Smart Control mappings (not its Library pane)
  t.trackReceipt = c.trackReceipt;  // K-322: the Track Receipt's typed fields (were missing: they stayed on one computer)
  t.takeComps = c.takeComps;  // K-358 R4: comp versions are shared like the clips they comp
  t.flExportGridline = c.flExportGridline;  // K-314 B-01: how Gridline plugins go into FL exports
  t.strictXm = c.strictXm;                  // K-433 (GitHub #81): Strict .xm compatibility mode
  t.xmChannels = c.xmChannels;
  t.workspaceCopy = c.workspaceCopy;        // K-314 B-01: View > Workspaces > Keep a copy in the project
  t.mixIntended = c.mixIntended;  // Mix check: what is marked as intended
  t.ownWords = c.ownWords;  // K-603: how words are sung
  t.unknownParts = c.unknownParts;  // what a later Gridline put in and this one does not know: told on every computer
  t.rackAutoLanes = c.rackAutoLanes;  // the rack's song and mixer automation lanes kept across patterns
  t.historyCheckpoints = c.historyCheckpoints;  // K-98: named project checkpoints
  t.ara = c.ara;  // K-91: ARA documents (their archives travel as plugin states: araToReplica)
  t.harmony = c.harmony;  // K-102: key and chord tracks (id-keyed items: merged item by item, field by field)
  t.video = c.video, t.timecode = c.timecode;  // K-94 (the places of the files stay here: LocalState)
}

Song restOf(const Song& c) {
  Song t;
  copyRest(t, c);
  return t;
}

// The rest of two songs is the same (Song::operator== leaves workspaceCopy out: view state with no
// undo step, but it is saved with the project and so shared).
bool restEqual(const Song& a, const Song& b) {
  const Song ra = restOf(a), rb = restOf(b);
  return ra == rb && ra.workspaceCopy == rb.workspaceCopy;
}

template <typename T>
std::vector<ObjectId> idsOf(const std::vector<T>& v) {
  std::vector<ObjectId> out;
  out.reserve(v.size());
  for (const auto& x : v) out.push_back(x.id);
  return out;
}

// this computer's session fields survive a collaborator's change of the element (LocalState.h)
void keepLocal(Channel& e, const Channel& o) { keepChannelSession(e, o); }
void keepLocal(MixerTrack& e, const MixerTrack& o) { keepMixerSession(e, o); }
void keepLocal(Clip& e, const Clip& o) { keepClipSession(e, o); }
void keepLocal(Pattern&, const Pattern&) {}
void keepLocal(AutomationClip&, const AutomationClip&) {}

// K-314 B-03: tracks the Clips layout shows on this computer only (PlaylistTrack::shownHere) become the
// project's once this person uses them: clips on one, or an edit of one's own fields in their own step.
// One whose channel went (or that another track now plays) is cleared; one a track of this person's
// now follows moves after the shared tracks (they stay last, so every peer numbers the shared alike).
void settleTracksShownHere(Document& doc, const Song* shadow, bool ownStep) {
  const Song& s = doc.song();
  bool any = false;
  for (const PlaylistTrack& t : s.tracks) {
    any = any || t.shownHere;
  }
  if (!any) {
    return;
  }
  auto same = [](PlaylistTrack a, PlaylistTrack b) {
    for (PlaylistTrack* t : {&a, &b}) {
      t->folded = t->gridFolded = t->takeLanes = t->laneShown = false;
      t->height = 1.0f;
    }
    return a == b;
  };
  enum Change { Share, Clear, Move };
  std::vector<std::pair<size_t, Change>> change;
  int lastShared = -1;
  for (size_t i = 0; i < s.tracks.size(); ++i) {
    const PlaylistTrack& t = s.tracks[i];
    if (!t.shownHere && (t.mode != TrackMode::Unassigned || !t.name.empty())) {
      lastShared = static_cast<int>(i);
    }
  }
  for (const Clip& c : s.playlist) {
    if (c.track >= 0 && static_cast<size_t>(c.track) < s.tracks.size() && !s.tracks[static_cast<size_t>(c.track)].shownHere) {
      lastShared = std::max(lastShared, c.track);
    }
  }
  for (size_t i = 0; i < s.tracks.size(); ++i) {
    const PlaylistTrack& t = s.tracks[i];
    if (!t.shownHere) {
      continue;
    }
    bool other = false, clips = false;
    for (size_t k = 0; k < s.tracks.size(); ++k) {
      other = other || (k != i && s.tracks[k].mode == TrackMode::Instrument && s.tracks[k].channel == t.channel);
    }
    for (const Clip& c : s.playlist) {
      clips = clips || c.track == static_cast<int>(i);
    }
    if (!s.channel(t.channel) || other) {
      change.push_back({i, Clear});
    } else if (clips || (ownStep && shadow && i < shadow->tracks.size() && shadow->tracks[i].shownHere && !same(shadow->tracks[i], t))) {
      change.push_back({i, Share});
    } else if (static_cast<int>(i) < lastShared) {
      change.push_back({i, Move});
    }
  }
  if (change.empty()) {
    return;
  }
  doc.patchSong([&](Song& x) {
    std::set<int> moving;
    for (const auto& [i, what] : change) {
      if (what == Share) {
        x.tracks[i].shownHere = false;
      } else if (what == Clear) {
        trackmodes::resetTrack(x.tracks[i]);
      } else {
        moving.insert(static_cast<int>(i));
      }
    }
    if (moving.empty()) {
      return;
    }
    // The shared tracks close up (each with its clips) and the ones shown here follow them, so a track
    // this person just made takes the place of the first one shown here: no empty tracks left between.
    trackorder::PlaylistMove m;
    const int n = static_cast<int>(x.tracks.size());
    for (int i = 0; i <= lastShared && i < n; ++i) {
      if (!moving.count(i)) {
        m.order.push_back(i);
      }
    }
    std::vector<size_t> placed;
    for (int i : moving) {
      placed.push_back(m.order.size());
      m.order.push_back(i);
    }
    for (int i = lastShared + 1; i < n; ++i) {
      m.order.push_back(i);
    }
    m.moved = moving;
    if (!trackorder::reorderPlaylist(x, m)) {
      return;
    }
    // its number in its new place, when it is named "<number> <channel>" as Clips names it
    const std::vector<int> num = trackmodes::trackNumbers(x, static_cast<int>(x.tracks.size()));
    for (size_t k : placed) {
      PlaylistTrack& t = x.tracks[k];
      const Channel* c = x.channel(t.channel);
      const size_t sp = t.name.find(' ');
      if (c && sp != std::string::npos && sp > 0 && t.name.substr(sp + 1) == c->name &&
          t.name.find_first_not_of("0123456789") == sp && k < num.size() && num[k] > 0) {
        t.name = std::to_string(num[k]) + " " + c->name;
      }
    }
  });
}

// K-314 B-06: what a merge may move: each track's place, link and name.
std::vector<std::string> trackShape(const Song& s) {
  std::vector<std::string> v;
  v.reserve(s.tracks.size());
  for (const PlaylistTrack& t : s.tracks) {
    v.push_back(std::to_string(static_cast<int>(t.mode)) + ":" + std::to_string(t.channel) + ":" + std::to_string(t.mixer) + ":" + t.name);
  }
  return v;
}

Song withoutOrigin(const Song& s) {
  Song c = s;
  c.flOrigin = FlOrigin();
  return c;
}

}  // namespace

// ---------------------------------------------------------------- repair ----
void repairProjectJson(Json& j) {
  if (!j.is(Json::Type::Object)) return;
  // K-480 (found by its collab test): the shared project settings (restOf, which has no tracks) leave a
  // plain Stage out, and a project with no "stage" whose tracks have a distance loads as one from an
  // early Stage build, in the studio room. A computer rebuilding from the shared document then chose
  // that room while the others had none. Say "no room" outright.
  if (!j.find("stage")) {
    Json st = Json::makeObject();
    st.object["roomKind"] = Json::makeString("none");
    j.object["stage"] = std::move(st);
  }
  auto clampNum = [](Json& o, const char* key, double lo, double hi, double dflt) {
    Json* v = o.is(Json::Type::Object) ? &o.object[key] : nullptr;
    if (!v) return;
    if (!v->is(Json::Type::Number)) *v = Json::makeNumber(dflt);
    v->number = gl::clampSafe(v->number, lo, hi);
  };
  if (Json* p = j.find("ppq") ? &j.object["ppq"] : nullptr; p && (!p->is(Json::Type::Number) || !isValidPpq(static_cast<int>(p->number))))
    *p = Json::makeNumber(kDefaultPpq);
  if (j.find("tempo")) clampNum(j, "tempo", 10.0, 522.0, 140.0);
  if (j.find("timeSigNum")) clampNum(j, "timeSigNum", 1, 64, 4);
  if (j.find("timeSigDen")) clampNum(j, "timeSigDen", 1, 64, 4);
  std::set<double> ids;
  auto uniqueList = [&](Json* arr) {
    if (!arr || !arr->is(Json::Type::Array)) return;
    std::vector<Json> keep;
    for (auto& e : arr->array) {
      const double id = e.num("id", 0);
      if (id < kFirstObjectId || !ids.insert(id).second) continue;  // duplicate id after a merge: the later one goes
      keep.push_back(std::move(e));
    }
    arr->array = std::move(keep);
  };
  Json* mixer = j.find("mixer") ? &j.object["mixer"] : nullptr;
  uniqueList(mixer);
  if (mixer && mixer->is(Json::Type::Array)) {
    std::set<double> mids;
    for (const auto& m : mixer->array) mids.insert(m.num("id", 0));
    std::map<double, std::vector<double>> edges;  // accepted sends
    std::function<bool(double, double, std::set<double>&)> reaches = [&](double a, double b, std::set<double>& seen) {
      if (a == b) return true;
      if (!seen.insert(a).second) return false;
      for (double n : edges[a])
        if (reaches(n, b, seen)) return true;
      return false;
    };
    for (auto& m : mixer->array) {
      Json* sends = m.find("sends") ? &m.object["sends"] : nullptr;
      if (!sends || !sends->is(Json::Type::Array)) continue;
      const double from = m.num("id", 0);
      std::vector<Json> keep;
      std::set<double> seenTo;
      for (auto& sd : sends->array) {
        const double to = sd.num("to", 0);
        std::set<double> seen;
        if (!mids.count(to) || to == from || seenTo.count(to) || reaches(to, from, seen)) continue;
        seenTo.insert(to);
        edges[from].push_back(to);
        keep.push_back(std::move(sd));
      }
      sends->array = std::move(keep);
    }
  }
  uniqueList(j.find("channels") ? &j.object["channels"] : nullptr);
  uniqueList(j.find("patterns") ? &j.object["patterns"] : nullptr);
  uniqueList(j.find("automations") ? &j.object["automations"] : nullptr);
  std::set<double> pats, autos, chans;
  if (const Json* a = j.find("patterns"); a && a->is(Json::Type::Array))
    for (const auto& p : a->array) pats.insert(p.num("id", 0));
  if (const Json* a = j.find("automations"); a && a->is(Json::Type::Array))
    for (const auto& p : a->array) autos.insert(p.num("id", 0));
  if (const Json* a = j.find("channels"); a && a->is(Json::Type::Array))
    for (const auto& p : a->array) chans.insert(p.num("id", 0));
  if (Json* a = j.find("patterns") ? &j.object["patterns"] : nullptr; a && a->is(Json::Type::Array))
    for (auto& p : a->array) {
      clampNum(p, "stepsPerBar", 1, kMaxStepsPerBar, 16);
      clampNum(p, "bars", 1, kMaxPatternBars, 1);
      if (p.find("meterNum")) clampNum(p, "meterNum", 0, 32, 0);  // K-179: the pattern's own meter
      if (p.find("meterDen")) clampNum(p, "meterDen", 0, 32, 0);
      // 0.7.8: a linked pattern names one of the song's channels; anything else drops the link
      if (const Json* lk = p.find("link"); lk && (!lk->is(Json::Type::Object) || !chans.count(lk->num("channel", 0)))) p.object.erase("link");
    }
  auto fixClips = [&](Json* arr) {
    if (!arr || !arr->is(Json::Type::Array)) return;
    std::vector<Json> keep;
    for (auto& c : arr->array) {
      const double id = c.num("id", 0);
      if (id < kFirstObjectId || !ids.insert(id).second) continue;
      const std::string kind = c.text("kind");
      if (kind.empty() && !pats.count(c.num("pattern", 0))) continue;  // its pattern was deleted meanwhile
      if (kind == "audio" && !chans.count(c.num("source", 0))) continue;
      if (kind == "automation" && !autos.count(c.num("source", 0))) continue;
      clampNum(c, "track", 0, kMaxPlaylistTracks - 1, 0);
      if (c.num("start", 0) < 0) c.object["start"] = Json::makeNumber(0);
      if (c.num("length", 0) < 0) c.object["length"] = Json::makeNumber(0);
      keep.push_back(std::move(c));
    }
    arr->array = std::move(keep);
  };
  fixClips(j.find("playlist") ? &j.object["playlist"] : nullptr);
  if (Json* arrs = j.find("arrangements") ? &j.object["arrangements"] : nullptr; arrs && arrs->is(Json::Type::Array))
    for (auto& a : arrs->array)
      if (a.is(Json::Type::Object) && a.find("playlist")) fixClips(&a.object["playlist"]);
}

std::vector<std::pair<std::string, std::string>> foreignPlugins(const Json& song) {
  std::vector<std::pair<std::string, std::string>> out;
  auto check = [&](const Json* plug, const std::string& where) {
    if (!plug || !plug->is(Json::Type::Object)) return;
    const std::string type = plug->text("type");
    if (type.empty()) return;
    if (isHostedType(type)) {
      std::string label = type;
      if (const PluginInfo* pi = findPlugin(type)) label = pi->name;
      out.emplace_back(label, where);
    }
  };
  if (const Json* chans = song.find("channels"); chans && chans->is(Json::Type::Array))
    for (const auto& c : chans->array) {
      const std::string where = i18n::tr("Channel") + std::string(" '") + c.text("name") + "'";
      check(c.find("plugin"), where);
      if (const Json* nf = c.find("noteFx"); nf && nf->is(Json::Type::Array))
        for (const auto& f : nf->array) check(&f, where + " " + i18n::tr("note effect"));
    }
  if (const Json* mx = song.find("mixer"); mx && mx->is(Json::Type::Array)) {
    int idx = 0;
    for (const auto& m : mx->array) {
      std::string name = m.text("name");
      if (name.empty()) name = idx == 0 ? i18n::tr("Master") : i18n::tr("Insert") + std::string(" ") + std::to_string(idx);
      if (const Json* sl = m.find("slots"); sl && sl->is(Json::Type::Array))
        for (size_t s = 0; s < sl->array.size(); ++s)
          check(sl->array[s].find("plugin"), i18n::tr("Mixer") + std::string(" '") + name + "' " + i18n::tr("slot") + " " +
                                                 std::to_string(s + 1));
      ++idx;
    }
  }
  return out;
}

std::vector<std::pair<std::string, std::string>> foreignPlugins(const Song& song) {
  std::vector<std::pair<std::string, std::string>> out;
  auto check = [&](const PluginState& plug, const std::string& where) {
    if (plug.type.empty() || !isHostedType(plug.type)) return;
    std::string label = plug.type;
    if (const PluginInfo* pi = findPlugin(plug.type)) label = pi->name;
    out.emplace_back(label, where);
  };
  for (const Channel& c : song.channels) {
    const std::string where = i18n::tr("Channel") + std::string(" '") + c.name + "'";
    check(c.plugin, where);
    for (const PluginState& f : c.noteFx) check(f, where + " " + i18n::tr("note effect"));
  }
  int idx = 0;
  for (const MixerTrack& m : song.mixer) {
    std::string name = m.name;
    if (name.empty()) name = idx == 0 ? i18n::tr("Master") : i18n::tr("Insert") + std::string(" ") + std::to_string(idx);
    for (size_t s = 0; s < m.slots.size(); ++s)
      check(m.slots[s].plugin, i18n::tr("Mixer") + std::string(" '") + name + "' " + i18n::tr("slot") + " " + std::to_string(s + 1));
    ++idx;
  }
  return out;
}

// ------------------------------------------------------------ the name ----
namespace {

// One code point of UTF-8 at `i` (advanced); false for a malformed sequence (skipped by one byte).
bool nextCodePoint(const std::string& s, size_t& i, uint32_t& cp, size_t& len) {
  const unsigned char c = static_cast<unsigned char>(s[i]);
  len = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 0;
  if (len == 0 || i + len > s.size()) {
    ++i;
    return false;
  }
  cp = len == 1 ? c : len == 2 ? (c & 0x1Fu) : len == 3 ? (c & 0x0Fu) : (c & 0x07u);
  for (size_t k = 1; k < len; ++k) {
    const unsigned char d = static_cast<unsigned char>(s[i + k]);
    if ((d & 0xC0) != 0x80) {
      ++i;
      return false;
    }
    cp = (cp << 6) | (d & 0x3Fu);
  }
  static const uint32_t kMin[] = {0, 0, 0x80, 0x800, 0x10000};
  if (cp < kMin[len] || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {  // overlong, out of range, surrogates
    ++i;
    return false;
  }
  i += len;
  return true;
}

bool isNameSpace(uint32_t cp) {
  return cp <= 0x20 || cp == 0x7F || cp == 0xA0 || cp == 0x1680 || (cp >= 0x2000 && cp <= 0x200A) || cp == 0x2028 || cp == 0x2029 ||
         cp == 0x202F || cp == 0x205F || cp == 0x3000;
}

// Invisible characters that only confuse a name: C1 controls, zero-width and direction controls, BOM, specials.
bool isNameInvisible(uint32_t cp) {
  return (cp >= 0x80 && cp <= 0x9F) || cp == 0xAD || (cp >= 0x200B && cp <= 0x200F) || (cp >= 0x202A && cp <= 0x202E) ||
         (cp >= 0x2060 && cp <= 0x206F) || cp == 0xFEFF || (cp >= 0xFFF0 && cp <= 0xFFFF);
}

bool reservedDeviceName(std::string base) {
  for (char& c : base) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  while (!base.empty() && (base.back() == ' ' || base.back() == '.')) base.pop_back();
  if (base == "CON" || base == "PRN" || base == "AUX" || base == "NUL" || base == "CONIN$" || base == "CONOUT$") return true;
  return base.size() == 4 && (base.rfind("COM", 0) == 0 || base.rfind("LPT", 0) == 0) && base[3] >= '0' && base[3] <= '9';
}

bool endsWithExt(const std::string& f, const std::string& ext) {
  return f.size() > ext.size() && f.compare(f.size() - ext.size(), ext.size(), ext) == 0;
}

// K-121: the project file is "<stem>.gridline"; folders made by earlier versions hold
// "<stem>.gridline.json", which is found and then renamed to the new name like any rename.
bool hasProjectExt(const std::string& f) { return endsWithExt(f, kProjectFileExt) || endsWithExt(f, kOldProjectFileExt); }

// The file name without its project extension (either one).
std::string stemOfProjectFile(const std::string& f) {
  for (const char* e : {kOldProjectFileExt, kProjectFileExt})
    if (endsWithExt(f, e)) return f.substr(0, f.size() - std::string(e).size());
  return f;
}

// A plain file name (no folders, no "..") as stored in collab.json.
bool plainFileName(const std::string& f) {
  return !f.empty() && f.find('/') == std::string::npos && f.find('\\') == std::string::npos && f != "." && f != ".." && hasProjectExt(f);
}

}  // namespace

std::string cleanProjectName(const std::string& raw) {
  std::string out;
  bool space = true;  // (leading spaces go)
  size_t cps = 0, i = 0;
  while (i < raw.size() && cps < kMaxProjectNameChars) {
    const size_t at = i;
    uint32_t cp = 0;
    size_t len = 0;
    if (!nextCodePoint(raw, i, cp, len)) continue;  // malformed UTF-8 is dropped
    if (isNameInvisible(cp)) continue;
    if (isNameSpace(cp)) {
      if (!space) {
        out += ' ';
        ++cps;
      }
      space = true;
      continue;
    }
    out.append(raw, at, len);
    ++cps;
    space = false;
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

bool validProjectName(const std::string& name) { return !name.empty() && cleanProjectName(name) == name; }

std::string projectFileStem(const std::string& name) {
  const std::string clean = cleanProjectName(name);
  std::string out;
  for (char ch : clean) {
    const unsigned char c = static_cast<unsigned char>(ch);
    const bool bad = c < 0x20 || c == 0x7F || ch == '/' || ch == '\\' || ch == ':' || ch == '*' || ch == '?' || ch == '"' || ch == '<' ||
                     ch == '>' || ch == '|';
    out += bad ? '-' : ch;
  }
  auto trim = [](std::string& t) {
    size_t a = 0;
    while (a < t.size() && (t[a] == '.' || t[a] == ' ')) ++a;  // no hidden files, no ".."
    t.erase(0, a);
    while (!t.empty() && (t.back() == '.' || t.back() == ' ')) t.pop_back();  // Windows drops these
  };
  trim(out);
  constexpr size_t kMaxStemBytes = 120;  // + " (99).gridline" stays far below 255 bytes
  if (out.size() > kMaxStemBytes) {
    size_t cut = kMaxStemBytes;
    while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80) --cut;
    out.resize(cut);
    trim(out);
  }
  if (out.empty()) return "Project";
  const size_t dot = out.find('.');
  if (reservedDeviceName(out.substr(0, dot))) out.insert(dot == std::string::npos ? out.size() : dot, "_");
  return out;
}

std::string Session::renameProjectFileIn(const std::string& folder, const std::string& from, const std::string& stemIn, std::string* err) {
  const fs::path dir(folder);
  const std::string stem = stemIn.empty() ? std::string("Project") : stemIn;
  std::error_code ec;
  const fs::path cur = dir / from;
  const bool have = plainFileName(from) && fs::is_regular_file(cur, ec);
  for (int k = 1; k <= 99; ++k) {
    const std::string cand = stem + (k == 1 ? std::string() : " (" + std::to_string(k) + ")") + kProjectFileExt;
    if (cand == from) return from;
    const fs::path target = dir / cand;
    if (fs::exists(target, ec)) {
      if (have && fs::equivalent(cur, target, ec) && !ec) {
        // the same file under another spelling (a case-insensitive or normalising file system):
        // through a temporary name, so the new spelling is really written
        const fs::path tmp = dir / ".gridline-rename.tmp";
        fs::remove(tmp, ec);
        fs::rename(cur, tmp, ec);
        if (!ec) {
          fs::rename(tmp, target, ec);
          if (!ec) return cand;
          std::error_code back;
          fs::rename(tmp, cur, back);
        }
        if (err) *err = ec.message();
        return from;
      }
      continue;  // another file has that name: never replaced
    }
    if (!have) return cand;  // nothing written yet: the name is simply taken
    fs::rename(cur, target, ec);  // atomic on one file system
    if (ec) {
      if (err) *err = ec.message();  // e.g. the file is open in another program (Windows)
      return from;
    }
    return cand;
  }
  if (err) *err = "no free file name";
  return from;
}

// ------------------------------------------------------------- creation ----
Session::Session(Document& doc, Config cfg) : doc_(doc), cfg_(std::move(cfg)) {
  me_ = cfg_.identity.site();
  if (cfg_.wallMs) hlc_.wallMs = cfg_.wallMs;
  if (remotefs::isRemote(cfg_.folder)) {  // FRZ-1118 (0.7.8)
    disk_ = std::make_shared<SerialWorker>();
    log_.setWorker(disk_);
  }
}

void Session::onDisk(std::function<void()> job) {
  if (disk_) {
    disk_->post(std::move(job));
  } else {
    job();
  }
}

void Session::takeDiskResults() {
  {
    std::set<std::string> wanted;
    std::map<std::string, uint64_t> have;
    bool scanned = false;
    {
      std::lock_guard<std::mutex> lk(scanResult_->mu);
      if (scanResult_->set) {
        scanResult_->set = false, scanned = true;
        wanted.swap(scanResult_->wanted);
        have.swap(scanResult_->have);
      }
    }
    if (scanned) applyScan(wanted, have);
  }
  std::string got, err;
  {
    std::lock_guard<std::mutex> lk(diskResult_->mu);
    if (!diskResult_->set) return;
    diskResult_->set = false;
    got = diskResult_->fileName;
    err = diskResult_->err;
  }
  if (!err.empty()) logging::warning("collab", "cannot rename the project file " + fileName_ + ": " + err);
  if (got.empty() || got == fileName_) return;
  logging::info("collab", "project file renamed: " + fileName_ + " -> " + got);
  fileName_ = got;
}

void Session::postFileWrite(const std::string* text) {
  const std::string folder = cfg_.folder, stem = projectFileStem(projectName());
  const std::string appVersion = cfg_.appVersion, minV = minAppVersion(), name = ready_ ? projectName() : std::string();
  const bool rename = ready_ && !stopped_;
  std::shared_ptr<DiskResult> res = diskResult_;
  {
    std::lock_guard<std::mutex> lk(res->mu);
    if (res->current.empty()) res->current = fileName_;  // (the disk thread's own idea of the name from here on)
  }
  std::shared_ptr<const std::string> body = text ? std::make_shared<const std::string>(*text) : nullptr;
  disk_->post([=] {
    std::string err, from;
    {
      std::lock_guard<std::mutex> lk(res->mu);
      from = res->current;
    }
    const std::string got = rename ? renameProjectFileIn(folder, from, stem, &err) : from;
    if (body) {
      std::string werr;
      if (writeFileAtomic((fs::path(folder) / got).string(), *body, &werr))
        writeFileDurable((fs::path(folder) / kDir / "written.txt").string(), update::sha256Hex(*body));
    }
    Json cj;  // collab.json, as writeCollabJson keeps it
    if (jsonParse(readCollabFileText(folder), cj) && cj.is(Json::Type::Object)) {
      std::string v = minV;
      const update::Version cur = update::parseVersion(appVersion), have = update::parseVersion(cj.text("minAppVersion"));
      if (cur.valid && (!have.valid || update::compare(cur, have) > 0)) v = update::toString(cur);
      else if (have.valid) v = update::toString(have);
      const std::string n = !name.empty() ? name : cj.text("name");
      if (cj.text("minAppVersion") != v || cj.text("name") != n || cj.text("file") != got) {
        cj.object["minAppVersion"] = Json::makeString(v);
        cj.object["name"] = Json::makeString(n);
        cj.object["file"] = Json::makeString(got);
        writeFileDurable((fs::path(folder) / kDir / "collab.json").string(), jsonStringify(cj, 2));
      }
    }
    std::lock_guard<std::mutex> lk(res->mu);
    res->set = true;
    res->fileName = res->current = got;
    res->err = err;
  });
}

Session::~Session() {
  if (!stopped_) saveNow();
  detach();
  log_.close();
}

bool Session::isCollabFolder(const std::string& folder) {
  if (folder.empty()) return false;
  const std::string t = readCollabFileText(folder);
  Json j;
  if (t.empty() || !jsonParse(t, j)) return false;
  return j.text("format") == "gridline-collab" && j.num("left", 0) == 0;
}

std::string Session::folderOfProjectFile(const std::string& projectFile) {
  if (projectFile.empty()) return {};
  const std::string dir = fs::path(projectFile).parent_path().string();
  return isCollabFolder(dir) ? dir : std::string();
}

std::string Session::projectIdOf(const std::string& folder) {
  Json j;
  if (!jsonParse(readCollabFileText(folder), j)) return {};
  return j.text("id");
}

std::string Session::projectNameOf(const std::string& folder) {
  Json j;
  if (!jsonParse(readCollabFileText(folder), j)) return {};
  return j.text("name");
}

std::string Session::projectFileOf(const std::string& folder) {
  const fs::path dir(folder);
  Json cj;
  jsonParse(readCollabFileText(folder), cj);
  std::error_code ec;
  auto isFile = [&](const std::string& f) { return plainFileName(f) && fs::is_regular_file(dir / f, ec); };
  const std::string rec = cj.text("file"), name = cj.text("name");
  if (isFile(rec)) return (dir / rec).string();
  if (!name.empty()) {
    for (const char* ext : {kProjectFileExt, kOldProjectFileExt}) {
      if (const std::string f = projectFileStem(name) + ext; isFile(f)) return (dir / f).string();
      if (const std::string f = name + ext; isFile(f)) return (dir / f).string();  // projects made before J-111f
    }
  }
  // renamed by hand, or a rename that a crash interrupted before collab.json was written:
  // the folder's project file is the one Gridline wrote last
  std::vector<fs::path> found;
  for (const auto& e : fs::directory_iterator(dir, ec)) {
    const std::string f = e.path().filename().string();
    if (f.empty() || f[0] == '.' || !hasProjectExt(f) || !e.is_regular_file(ec)) continue;
    found.push_back(e.path());
  }
  std::sort(found.begin(), found.end());
  if (found.size() > 1) {
    std::string written;
    readFileText((dir / kDir / "written.txt").string(), written, 1 << 10);
    for (const auto& f : found) {
      std::string text;
      if (!written.empty() && readFileText(f.string(), text) && update::sha256Hex(text) == written) return f.string();
    }
    return std::max_element(found.begin(), found.end(), [&](const fs::path& a, const fs::path& b) {
             return fs::last_write_time(a, ec) < fs::last_write_time(b, ec);
           })->string();
  }
  if (!found.empty()) return found.front().string();
  return (dir / (plainFileName(rec) ? rec : projectFileStem(name.empty() ? std::string("Project") : name) + kProjectFileExt)).string();
}

// K-321e: the name an audio file was added by, by the hash collab stores it under (the Track
// Receipt reads the file by that name on every computer).
static void noteAddedName(std::map<std::string, std::string>& names, const std::string& stored, const std::string& original) {
  const std::string h = receipt::hashFromName(stored);
  if (h.empty()) return;
  const auto& exts = audioFileExtensions();
  if (std::find(exts.begin(), exts.end(), lowerExt(original)) == exts.end()) return;
  names.emplace(h, fs::u8path(original).filename().u8string());
}

std::string Session::minAppVersionOf(const std::string& folder) {
  Json j;
  if (!jsonParse(readCollabFileText(folder), j)) return {};
  return j.text("minAppVersion");
}

std::string Session::localPath(const std::string& rel) const {
  return (fs::path(cfg_.folder) / fs::path(rel)).lexically_normal().string();
}

std::string Session::projectFile() const { return (fs::path(cfg_.folder) / fileName_).string(); }

uint64_t Session::wallNowMs() const { return static_cast<uint64_t>(nowMsOf(cfg_.wallMs)); }

// A map names its samples by what they contain, beside it (they all sit in Audio/), so it plays on
// every computer once they have arrived.
std::string Session::importFile(const std::string& absPath) {
  if (lowerExt(absPath) == ".sfz") {
    const SfzBundle b = sfzBundle(absPath, [&](const std::string& src) {
      const std::string rel = importStored(src);
      return rel.empty() ? std::string() : fs::path(rel).filename().string();
    });
    if (b.ok) return importText(b.text, ".sfz");
  }
  return importStored(absPath);
}

std::string Session::importText(const std::string& text, const std::string& ext) {
  std::error_code ec;
  const fs::path tmp = fs::path(cfg_.folder) / kDir / ("import" + ext);
  fs::create_directories(tmp.parent_path(), ec);
  {
    std::ofstream o(tmp, std::ios::binary | std::ios::trunc);
    o << text;
    if (!o) return {};
  }
  const std::string rel = importStored(tmp.string());
  fs::remove(tmp, ec);
  return rel;
}

std::string Session::importFolder(const std::string& absPath) {
  if (isFolderManifest(absPath)) return importStored(absPath);
  std::vector<std::pair<std::string, std::string>> listed;
  for (const auto& [file, name] : folderRefFiles(absPath)) {
    const std::string rel = importStored(file);
    if (rel.empty()) return {};
    listed.emplace_back(name, fs::path(rel).filename().string());
  }
  return listed.empty() ? std::string() : importText(folderManifestText(listed), kFolderManifestExt);
}

const std::vector<std::string>& Session::membersOf(const std::string& rel) {
  auto it = bundles_.find(rel);
  if (it != bundles_.end()) return it->second;
  std::vector<std::string> names;
  for (const auto& n : bundleMembers(localPath(rel)))
    if (safeAudioName("Audio/" + n)) names.push_back("Audio/" + n);  // what a collaborator sent: only names of this kind
  return bundles_.emplace(rel, std::move(names)).first->second;
}

std::string Session::importStored(const std::string& absPath) {
  std::error_code ec;
  if (!fs::is_regular_file(absPath, ec) || !joinsProject(absPath)) return {};
  const std::string h = update::sha256File(absPath);
  if (h.empty()) return {};
  const std::string name = h + lowerExt(absPath);
  const fs::path dst = fs::path(cfg_.folder) / "Audio" / name;
  fs::create_directories(dst.parent_path(), ec);
  if (!fs::exists(dst, ec) || (lowerExt(name) == ".glstate" && !isItsName(dst.string()))) {
    const fs::path tmp = dst.string() + ".tmp";
    fs::copy_file(absPath, tmp, fs::copy_options::overwrite_existing, ec);
    if (ec) return {};
    fs::rename(tmp, dst, ec);
    if (ec) return {};
  }
  return "Audio/" + name;
}

std::unique_ptr<Session> Session::create(Document& doc, Config cfg, std::string* err) {
  if (!cfg.identity.valid) {
    if (err) *err = "no identity";
    return nullptr;
  }
  std::error_code ec;
  fs::create_directories(fs::path(cfg.folder) / kDir, ec);
  fs::create_directories(fs::path(cfg.folder) / "Audio", ec);
  if (ec) {
    if (err) *err = i18n::tr("Cannot create the project folder") + std::string(": ") + cfg.folder;
    return nullptr;
  }
  cfg.name = cleanProjectName(cfg.name);
  if (cfg.name.empty()) cfg.name = "Project";
  std::unique_ptr<Session> s(new Session(doc, std::move(cfg)));
  s->creator_ = s->me_;
  s->creatorSign_ = s->cfg_.identity.signPublic;
  s->projectId_ = crypto::toHex(crypto::randomKey().data(), 16);
  // a file of that name already in the folder is left alone (the project takes "<name> (2)")
  s->fileName_ = renameProjectFileIn(s->cfg_.folder, std::string(), projectFileStem(s->cfg_.name));
  if (!s->bootstrap(err)) return nullptr;
  s->shownName_ = s->projectName();
  s->nameReady_ = true;
  return s;
}

bool Session::bootstrap(std::string* err) {
  // K-476 M6: the shared links start keyed (a project opened from a file saved before link ids has none), so the
  // replica's modLinks list merges by link from its first op (an unkeyed list would stay positional for good).
  {
    Song keyed = doc_.song();
    if (keyModLinks(keyed)) doc_.patchSong([&](Song& s) {
        s.modLinks = keyed.modLinks;
        s.nextId = keyed.nextId;
      });
  }
  // collect the project's files into Audio/ (content addressed)
  std::map<std::string, std::string> moved, names;
  Song copy = doc_.song();
  forEachRef(copy, [&](std::string& p, bool folder) {
    if (p.empty() || !fs::path(p).is_absolute()) return;
    auto it = moved.find(p);
    if (it == moved.end()) {
      const std::string rel = importRef(p, folder);
      if (!folder && !rel.empty()) noteAddedName(names, rel, p);
      it = moved.emplace(p, rel.empty() ? p : localPath(rel)).first;
    }
    p = it->second;
  });
  if (!moved.empty()) doc_.patchSong([&](Song& s) {
      forEachRef(s, [&](std::string& p, bool) {
        auto it = moved.find(p);
        if (it != moved.end()) p = it->second;
      });
      receipt::rememberNames(s, names);  // K-321e (in the same edit)
    });
  // K-321: what was typed for files in the Track Receipt goes by their hashes from here on (the others in the
  // session never get this computer's folders).
  {
    Song named = doc_.song();
    std::map<std::string, std::string> to = moved;
    for (auto& [from, now] : to)
      if (from == now) now = awayName(from);  // (K-566: it could not join the project)
    const auto hashOf = [&to](const std::string& p) {
      auto it = to.find(p);
      return receipt::hashFromName(it == to.end() ? p : it->second);
    };
    if (receipt::relinkSavedFiles(named, to, hashOf)) doc_.patchSong([&](Song& s) { s.trackReceipt = named.trackReceipt; });
  }
  tidyLocalNames();
  // collab.json
  Json cj = Json::makeObject();
  cj.object["format"] = Json::makeString("gridline-collab");
  cj.object["version"] = Json::makeNumber(1);
  cj.object["id"] = Json::makeString(projectId_);
  cj.object["name"] = Json::makeString(cfg_.name);
  cj.object["file"] = Json::makeString(fileName_);
  cj.object["creator"] = Json::makeString(siteHex(creator_));
  cj.object["creatorSign"] = Json::makeString(crypto::toHex(creatorSign_.data(), 32));
  cj.object["minAppVersion"] = Json::makeString(cfg_.appVersion);
  if (!writeFileDurable((fs::path(cfg_.folder) / kDir / "collab.json").string(), jsonStringify(cj, 2), err)) return false;
  Json snap;
  std::vector<std::string> recs;
  if (!log_.open((fs::path(cfg_.folder) / kDir).string(), snap, recs, err)) return false;
  // genesis
  Member me;
  me.site = me_;
  me.signPublic = cfg_.identity.signPublic;
  me.dhPublic = cfg_.identity.dhPublic;
  me.slot = 0;
  me.name = cleanName(cfg_.profile.name);
  me.by = me_;
  me.joinedMs = wallNowMs();
  Json meta = Json::makeObject();
  Json proj = Json::makeObject();
  proj.object["id"] = Json::makeString(projectId_);
  proj.object["name"] = Json::makeString(cfg_.name);
  proj.object["creator"] = Json::makeString(siteHex(creator_));
  meta.object["project"] = std::move(proj);
  Json members = Json::makeObject();
  members.object[siteHex(me_)] = memberJson(me);
  meta.object["members"] = std::move(members);
  meta.object["admin"] = Json::makeString(siteHex(me_));
  Json versions = Json::makeObject();
  versions.object[siteHex(me_)] = Json::makeString(cfg_.appVersion);
  meta.object["versions"] = std::move(versions);
  meta.object["resolutions"] = Json::makeObject();
  // K-86 part 2: carry any saved chat messages from the project file into genesis metadata.
  for (const auto& cm : doc_.song().collabChat) {
    if (!cm.id.empty() && (!cm.text.empty() || cm.att.valid()))
      meta.object["chat:" + cm.id] = chatMessageToJson(cm);
  }
  std::vector<Op> ops(3);
  ops[0].kind = OpKind::Ins;
  ops[0].t = hlc_.tick();
  ops[0].path = {"meta"};
  ops[0].value = std::move(meta);
  ops[1].kind = OpKind::Ins;
  ops[1].t = hlc_.tick();
  ops[1].path = {"song"};
  ops[1].value = localSongJson();
  ops[2].kind = OpKind::Ins;
  ops[2].t = hlc_.tick();
  ops[2].path = {"flo"};
  ops[2].value = floHeldJson(!doc_.song().flOrigin.empty() || doc_.song().flOrigin.elsewhere);  // K-566
  floShadow_ = doc_.song().flOrigin;
  floCache_ = floShadow_;
  floMine_ = !floCache_.empty();
  if (floMine_ && !saveFlOrigin()) {
    if (err) *err = "cannot start the collaboration log";
    return false;
  }
  floDirty_ = false;
  ready_ = true;
  if (!makeLocalBatch(std::move(ops), false, false)) {
    if (err) *err = "cannot start the collaboration log";
    return false;
  }
  refreshChat(false);
  doc_.patchSong([&](Song& s) {
    s.idSlot = 0;
    s.idStride = kIdStride;
  });
  shadow_ = withoutOrigin(doc_.song());
  shadowValid_ = true;
  doc_.clearHistory();  // K-141 (D8): solo steps cannot be undone safely once others edit too
  attach();
  writeProjectFile();
  saveNow();
  return true;
}

std::unique_ptr<Session> Session::open(Document& doc, Config cfg, std::string* err) {
  Json cj;
  if (!jsonParse(readCollabFileText(cfg.folder), cj) || cj.text("format") != "gridline-collab") {
    if (err) *err = i18n::tr("This folder is not a collaborative project.");
    return nullptr;
  }
  std::unique_ptr<Session> s(new Session(doc, std::move(cfg)));
  s->projectId_ = cj.text("id");
  if (s->cfg_.name.empty()) s->cfg_.name = cj.text("name");
  s->cfg_.name = cleanProjectName(s->cfg_.name);
  s->fileName_ = fs::path(projectFileOf(s->cfg_.folder)).filename().string();  // wherever it is, whatever it is called
  s->creator_ = siteFromHex(cj.text("creator"));
  std::string cs;
  if (!crypto::fromHex(cj.text("creatorSign"), cs) || !crypto::keyFrom(cs, s->creatorSign_)) {
    if (err) *err = "collab.json: creator key missing";
    return nullptr;
  }
  if (!s->loadFromDisk(err)) return nullptr;
  s->shownName_ = s->projectName();
  s->nameReady_ = s->ready_;
  s->syncFileName();  // renamed by a sync whose file rename did not happen (the file was open elsewhere)
  s->writeCollabJson();
  return s;
}

std::unique_ptr<Session> Session::join(Document& doc, Config cfg, const Ticket& t, std::string* err) {
  std::error_code ec;
  fs::create_directories(fs::path(cfg.folder) / kDir, ec);
  fs::create_directories(fs::path(cfg.folder) / "Audio", ec);
  if (ec) {
    if (err) *err = i18n::tr("Cannot create the project folder") + std::string(": ") + cfg.folder;
    return nullptr;
  }
  std::unique_ptr<Session> s(new Session(doc, std::move(cfg)));
  s->projectId_ = t.projectId;
  s->creator_ = t.creator;
  s->creatorSign_ = t.creatorSign;
  if (s->cfg_.name.empty()) s->cfg_.name = t.projectName;
  // the invite's name until the first sync brings the project's own (the file follows it then)
  s->cfg_.name = cleanProjectName(s->cfg_.name);
  if (s->cfg_.name.empty()) s->cfg_.name = "Project";
  s->fileName_ = renameProjectFileIn(s->cfg_.folder, std::string(), projectFileStem(s->cfg_.name));
  s->shownName_ = s->cfg_.name;
  Json cj = Json::makeObject();
  cj.object["format"] = Json::makeString("gridline-collab");
  cj.object["version"] = Json::makeNumber(1);
  cj.object["id"] = Json::makeString(t.projectId);
  cj.object["name"] = Json::makeString(s->cfg_.name);
  cj.object["file"] = Json::makeString(s->fileName_);
  cj.object["creator"] = Json::makeString(siteHex(t.creator));
  cj.object["creatorSign"] = Json::makeString(crypto::toHex(t.creatorSign.data(), 32));
  cj.object["minAppVersion"] = Json::makeString(s->cfg_.appVersion);
  if (!writeFileDurable((fs::path(s->cfg_.folder) / kDir / "collab.json").string(), jsonStringify(cj, 2), err)) return nullptr;
  Json snap;
  std::vector<std::string> recs;
  if (!s->log_.open((fs::path(s->cfg_.folder) / kDir).string(), snap, recs, err)) return nullptr;
  doc.reset(makeEmptySong());
  s->attach();
  return s;
}

bool Session::loadFromDisk(std::string* err) {
  Json snap;
  std::vector<std::string> recs;
  if (!log_.open((fs::path(cfg_.folder) / kDir).string(), snap, recs, err)) return false;
  if (snap.is(Json::Type::Object)) {
    if (const Json* r = snap.find("replica"); !r || !replica_.fromJson(*r)) {
      if (err) *err = i18n::tr("The collaboration snapshot is damaged.");
      return false;
    }
    vv_ = vvFromJson(snap.find("vv") ? *snap.find("vv") : Json());
    if (const Json* c = snap.find("conflicts")) conflicts_.fromJson(*c);
    hlc_.restore(siteFromHex(snap.text("hlc")));
    if (const Json* h = snap.find("honoured"); h && h->is(Json::Type::Object))
      for (const auto& [site, q] : h->object) honouredTop_[siteFromHex(site)] = static_cast<uint64_t>(q.number);
    if (const Json* k = snap.find("known"); k && k->is(Json::Type::Object))
      for (const auto& [site, v] : k->object) peers_[siteFromHex(site)].known = vvFromJson(v);
    for (auto& [site, p] : peers_) p.site = site;
  }
  mySeq_ = vv_.count(me_) ? vv_[me_] : 0;
  seedForeignFromReplica();  // K-141: others' writes the snapshot still shows (the log replay adds the rest)
  for (const auto& text : recs) {
    Batch b;
    if (!Batch::parse(text, b)) continue;
    batches_[b.site][b.seq] = text;
    if (b.site == me_) mySeq_ = std::max(mySeq_, b.seq);
    if (b.seq > (vv_.count(b.site) ? vv_[b.site] : 0)) pending_[b.site][b.seq] = std::move(b);
  }
  // records are re-applied without being written again
  replaying_ = true;
  refreshMembership();
  drainPending();
  replaying_ = false;
  refreshMembership();
  // a removal replayed after batches it cuts off: replay again with every removal known
  if (rebuildPending_) rebuild();
  {
    std::string t;
    Json c;
    if (readFileText((fs::path(cfg_.folder) / kDir / "contact.json").string(), t, 4096) && jsonParse(t, c))
      lastContact_ = static_cast<uint64_t>(c.num("last", 0));
  }
  floDirty_ = true;
  updateReady();
  refreshChat(false);
  loadAway();
  // the plain project file may have been edited without collaboration since
  Json song = replica_.materialize({"song"});
  refsToLocal(song);
  repairProjectJson(song);
  Song s;
  std::string e;
  const standin::NoResolve keepPlugins;  // k078-collabplug: the shared plugins stay as they are (no format switch, no stand-in)
  const NoRackLaneMigration sharedLanesOnly;  // (the lanes the shared document holds, the same on every computer)
  if (!song.is(Json::Type::Object) || !songFromJson(song, s, &e)) {
    if (err) *err = i18n::tr("The collaborative project could not be read") + std::string(": ") + e;
    return false;
  }
  loadFlOrigin();
  refreshFlOrigin();
  floShadow_ = floCache_;
  s.flOrigin = floCache_;
  s.collabChat = chatMessages_;
  const Member* m = member(me_);
  s.idSlot = m ? static_cast<uint32_t>(m->slot) : 0;
  s.idStride = kIdStride;
  doc_.reset(std::move(s));
  shadow_ = withoutOrigin(doc_.song());
  shadowValid_ = true;
  remoteDirty_ = false;
  attach();
  bringBackAway();
  // External edits of <name>.gridline (an older Gridline, a text editor): they become local changes.
  std::string written, cur;
  readFileText((fs::path(cfg_.folder) / kDir / "written.txt").string(), written, 1 << 10);
  if (readFileText(projectFile(), cur) && !written.empty() && update::sha256Hex(cur) != written) {
    Song ext;
    const standin::NoResolve keepPlugins;  // (an edit made outside: migrated as a load, and shared as a local change)
    if (loadProject(projectFile(), ext, &e)) {
      ext.idSlot = doc_.song().idSlot;
      ext.idStride = kIdStride;
      ext.flOrigin = doc_.song().flOrigin;
      ext.collabChat = doc_.song().collabChat;
      outsideRefs(ext);
      doc_.patchSong([&](Song& x) { x = std::move(ext); });
      flushLocal();
      if (onNotice) onNotice(i18n::tr("Changes made to the project file outside a collaboration session were added."), false);
    }
  }
  breakMerge_ = false;
  loadHistory();  // K-141 (D9): your own steps from the last time, undoable again
  return true;
}

// ---------------------------------------------------------------- attach ----
void Session::attach() {
  if (attached_) return;
  attached_ = true;
  doc_.historyHook = [this](int dir) { return historyStep(dir); };
  doc_.beforeChange = [this] { flushLocal(); };
  lastRev_ = doc_.revision();
  lastPush_ = doc_.pushCount();
  lastSerial_ = doc_.history().stateSerial();
  localShadow_ = sessionValues(doc_.song());
}

void Session::detach() {
  if (!attached_) return;
  attached_ = false;
  doc_.historyHook = nullptr;
  doc_.beforeChange = nullptr;
  doc_.patchSong([](Song& s) {
    s.idSlot = 0;
    s.idStride = 1;
  });
}

// ---------------------------------------------------------- local edits ----
// Local changes since the last flush, element by element: only lists, elements
// and fields that differ from the shadow (the replica as a song) are turned
// into JSON and diffed. False with `bad` set: an external plugin was added.
bool Session::diffIncremental(std::vector<Op>& ops, std::string* bad) {
  const Song& cur = doc_.song();
  auto next = [this] { return hlc_.tick(); };
  (void)bad;  // k078-collabplug: installed plugins are shared like the rest of the project
  if (!shadowValid_) {
    FullStates full;
    Json song = localSongJson(&full);
    const size_t from = ops.size();
    replica_.diff({"song"}, song, me_, next, ops);
    for (const auto& [p, v] : full) forceParamSets(p, v, ops, from);
    shadow_ = withoutOrigin(doc_.song());
    shadowValid_ = true;
    return true;
  }
  std::vector<std::pair<Path, Json>> work;  // diffs to run
  std::vector<std::function<void()>> commit;
  FullStates full;  // k078-collabplug: plugins whose state this computer writes now
  auto keyed = [&](const std::string& kind, const auto& oldList, const auto& nowList, auto& shadowList) {
    if (idsOf(oldList) == idsOf(nowList)) {
      for (size_t i = 0; i < nowList.size(); ++i) {
        if (oldList[i] == nowList[i]) continue;
        Json j = listJsonOf(cur, kind, static_cast<int>(i));
        if (!j.is(Json::Type::Array) || j.array.empty()) continue;
        Json e = std::move(j.array[0]);
        refsToReplica(e);
        maskElementJson(kind, e);
        const Path ep{"song", kind, "#" + std::to_string(nowList[i].id)};
        pluginsToReplica(e, ep, &full);
        work.push_back({ep, std::move(e)});
        commit.push_back([&shadowList, &nowList, i] { shadowList[i] = nowList[i]; });
      }
    } else {
      Json j = listJsonOf(cur, kind, -1);
      if (!j.is(Json::Type::Null)) {
        refsToReplica(j);
        for (auto& e : j.array) {
          maskElementJson(kind, e);
          if (const Json* id = e.find("id"); id && id->is(Json::Type::Number))
            pluginsToReplica(e, {"song", kind, "#" + std::to_string(static_cast<long long>(id->number))}, &full);
        }
      }
      work.push_back({{"song", kind}, std::move(j)});
      commit.push_back([&shadowList, &nowList] { shadowList = nowList; });
    }
  };
  keyed("channels", shadow_.channels, cur.channels, shadow_.channels);
  keyed("patterns", shadow_.patterns, cur.patterns, shadow_.patterns);
  keyed("playlist", shadow_.playlist, cur.playlist, shadow_.playlist);
  keyed("mixer", shadow_.mixer, cur.mixer, shadow_.mixer);
  keyed("automations", shadow_.automations, cur.automations, shadow_.automations);
  const bool restChanged = !restEqual(shadow_, cur);
  Json rest;
  if (restChanged) {
    rest = songToJson(restOf(cur), false);
    for (const char* l : kLists) rest.object.erase(l);
    maskSessionJson(rest);
    araToReplica(rest);  // K-91
    // K-480 Q6: the files played folded, named as the shared references are (Audio/...).
    const std::string audioDir = (fs::path(cfg_.folder) / "Audio").lexically_normal().generic_string() + "/";
    foldFilesJson(rest, [&](std::string& p) {
      if (p.empty() || !fs::path(p).is_absolute()) return;
      const std::string g = fs::path(p).lexically_normal().generic_string();
      if (g.rfind(audioDir, 0) == 0) p = "Audio/" + g.substr(audioDir.size());
      else nameHere(p);
    });
  }
  const size_t opsFrom = ops.size();
  for (const auto& [path, j] : work) {
    if (j.is(Json::Type::Null)) {  // an optional list that became empty
      if (replica_.visible(path)) {
        Op op;
        op.kind = OpKind::Del;
        op.t = next();
        op.path = path;
        ops.push_back(std::move(op));
      }
      continue;
    }
    replica_.diff(path, j, me_, next, ops);
  }
  for (const auto& [p, v] : full) forceParamSets(p, v, ops, opsFrom);
  if (restChanged) {
    if (const Node* sn = replica_.find({"song"}))
      for (const auto& [k, n] : visibleKids(*sn, Stamp{}))
        if (!isList(*k) && !rest.find(*k)) {
          Op op;
          op.kind = OpKind::Del;
          op.t = next();
          op.path = {"song", *k};
          ops.push_back(std::move(op));
        }
    for (const auto& [k, v] : rest.object) replica_.diff({"song", k}, v, me_, next, ops);
    copyRest(shadow_, cur);  // K-314 B-01: the same fields as restOf
  }
  for (auto& c : commit) c();
  return true;
}

Json Session::localSongJson(FullStates* fullStates) {
  Json j = songToJson(doc_.song(), false);
  refsToReplica(j);
  maskSessionJson(j);  // solo, record arm, plugin listen / hold toggles ... stay on this computer
  songPluginsToReplica(j, fullStates);
  araToReplica(j);  // K-91
  return j;
}

void Session::refsToReplica(Json& song) {
  std::map<std::string, std::string> fix;  // doc path -> new doc path (imports)
  std::map<std::string, std::string> names;  // K-321e: hash -> the name each import was added by
  const std::string audioDir = (fs::path(cfg_.folder) / "Audio").lexically_normal().generic_string() + "/";
  forEachPluginJson(song, [&](Json& plug) {
    Json* data = plug.find("data") ? &plug.object["data"] : nullptr;
    if (!data || !data->is(Json::Type::String) || data->str.empty()) return;
    PluginState st;
    st.type = plug.text("type");
    st.data = data->str;
    if (forEachStateRef(st, [&](std::string& p, bool folder) {
          if (p.empty()) return;
          if (!isFullPath(p)) {  // a shared name (from a restored checkpoint): the song here says where the file is
            if (safeAudioName(p)) fix[p] = localPath(p);
            else if (auto w = away_.find(p); w != away_.end()) fix[p] = w->second;
            else if (p.find_first_of("/\\") != std::string::npos) p = awayName(p);  // (missing, below a folder of the project)
            return;
          }
          const std::string g = fs::path(p).lexically_normal().generic_string();
          if (g.rfind(audioDir, 0) == 0) {
            p = "Audio/" + g.substr(audioDir.size());
            return;
          }
          auto it = fix.find(p);
          if (it != fix.end()) {
            p = "Audio/" + fs::path(it->second).filename().string();
            return;
          }
          const std::string rel = importRef(p, folder);  // a new file from outside: it joins the project
          if (rel.empty()) {
            p = awayName(p);
            return;
          }
          if (!folder) noteAddedName(names, rel, p);  // K-321e
          fix[p] = localPath(rel);
          p = rel;
        }))
      data->str = st.data;
  });
  // K-480 Q6: the files the project plays folded name them as the references do (Audio/...), so the choice
  // means the same file on every computer.
  foldFilesJson(song, [&](std::string& p) {
    if (p.empty() || !fs::path(p).is_absolute()) return;
    const std::string g = fs::path(p).lexically_normal().generic_string();
    if (g.rfind(audioDir, 0) == 0) {
      p = "Audio/" + g.substr(audioDir.size());
    } else if (auto it = fix.find(p); it != fix.end()) {
      p = "Audio/" + fs::path(it->second).filename().string();
    } else {
      nameHere(p);  // (a missing file of this computer: by its name, as its reference)
    }
  });
  if (!fix.empty())
    doc_.patchSong([&](Song& s) {
      forEachRef(s, [&](std::string& p, bool) {
        auto it = fix.find(p);
        if (it != fix.end()) p = it->second;
      });
      for (std::string& f : s.surround.foldFiles)
        if (auto it = fix.find(f); it != fix.end()) f = it->second;
      std::sort(s.surround.foldFiles.begin(), s.surround.foldFiles.end());
      receipt::rememberNames(s, names);  // K-321e (in the same edit)
    });
}

void Session::refsToLocal(Json& song) const {
  foreignSong(song, shadowValid_ ? &shadow_.historyCheckpoints : nullptr);  // K-643: before anything here takes a name for a file
  foldFilesJson(song, [&](std::string& p) {  // K-480 Q6
    if (p.rfind("Audio/", 0) == 0 && safeAudioName(p)) p = localPath(p);
    else if (auto w = away_.find(p); w != away_.end()) p = w->second;
  });
  araToLocal(song);  // K-91
  forEachPluginJson(song, [&](Json& plug) {
    if (isHostedType(plug.text("type"))) {  // k078-collabplug
      pluginToLocal(plug);
      return;
    }
    Json* data = plug.find("data") ? &plug.object["data"] : nullptr;
    if (!data || !data->is(Json::Type::String) || data->str.empty()) return;
    PluginState st;
    st.type = plug.text("type");
    st.data = data->str;
    if (forEachStateRef(st, [&](std::string& p, bool) {
          if (p.rfind("Audio/", 0) == 0 && safeAudioName(p)) p = localPath(p);
          else if (auto w = away_.find(p); w != away_.end()) p = w->second;  // K-566
        }))
      data->str = st.data;
    if (packs::modulation::isJunction3(st.data))  // K-699: as pluginToLocal, for the installed plugins in a Junction
      for (const packs::modulation::JNode& n : packs::modulation::junctionOf(st).nodes)
        if (isHostedType(n.plugin.type)) noteRemotePluginData(n.plugin.data);
  });
}

// K-643: the project file was changed outside this session, by whoever can write in its folder: it says which files of
// the project it plays, and where this computer has the missing ones, but no other file here.
void Session::outsideRefs(Song& song) const {
  const std::string audioDir = (fs::path(cfg_.folder) / "Audio").lexically_normal().generic_string() + "/";
  const auto clean = [&](std::string& p) {
    const std::string g = fs::path(p).lexically_normal().generic_string();
    if (g.rfind(audioDir, 0) == 0 && safeAudioName("Audio/" + g.substr(audioDir.size()))) return;
    if (!isPlaceHere(p)) foreignName(p);
  };
  forEachRef(song, [&](std::string& p, bool) { clean(p); });
  for (std::string& f : song.surround.foldFiles) clean(f);
  std::sort(song.surround.foldFiles.begin(), song.surround.foldFiles.end());
  // The rest goes by its text: what a stand-in keeps, the receipt and the checkpoints.
  const auto standIn = [](PluginState& st) {
    Json o;
    if (st.original.empty() || !jsonParse(st.original, o)) return;
    foreignRefs(o);
    st.original = jsonCompact(o);
  };
  for (Channel& c : song.channels) {
    standIn(c.plugin);
    for (PluginState& f : c.noteFx) standIn(f);
  }
  for (MixerTrack& m : song.mixer)
    for (EffectSlot& e : m.slots) standIn(e.plugin);
  if (Json r; !song.trackReceipt.empty() && jsonParse(song.trackReceipt, r) && foreignReceipt(r)) song.trackReceipt = jsonCompact(r);
  for (HistoryCheckpoint& cp : song.historyCheckpoints) {
    Json then;
    if (!jsonParse(cp.snapshotJson(), then) || !then.is(Json::Type::Object)) continue;
    const std::string was = jsonCompact(then);
    foreignSong(then);
    if (std::string now = jsonCompact(then); now != was) cp.snapshot = std::make_shared<const std::string>(std::move(now));
  }
}

// ---------------------------------------------------------- K-566: names, not folders ----
std::string Session::awayName(const std::string& path) {
  for (const auto& [name, where] : away_)
    if (where == path) return name;
  const std::string whole = nameInPath(path);
  const size_t dot = whole.find_last_of('.');
  const std::string stem = dot == std::string::npos || dot == 0 ? whole : whole.substr(0, dot), ext = whole.substr(stem.size());
  std::string name = whole;
  std::set<std::string> taken;  // a partner's missing file may have the same name: theirs is not ours
  Song copy = doc_.song();
  forEachRef(copy, [&](std::string& p, bool) {
    if (!isFullPath(p)) taken.insert(p);
  });
  for (int n = 2; away_.count(name) || taken.count(name); ++n) name = stem + " (" + std::to_string(n) + ")" + ext;
  if (name.empty()) return name;
  away_[name] = path;
  saveAway();
  return name;
}

// K-643: the places are this computer's own and stay out of the project folder: with a shared folder (a web or network
// drive) the others can write there, and a place is a file that joins the project as soon as it can be read.
std::string Session::placesFile() const {
  const bool plain = !projectId_.empty() && std::all_of(projectId_.begin(), projectId_.end(), [](unsigned char c) { return std::isalnum(c); });
  return cfg_.placesDir.empty() || !plain ? std::string() : (fs::path(cfg_.placesDir) / (projectId_ + ".json")).string();
}

void Session::saveAway() const {
  const std::string path = placesFile();
  if (path.empty()) return;
  Json j = Json::makeObject();
  for (const auto& [name, where] : away_) j.object[name] = Json::makeString(where);
  const std::string text = jsonCompact(j);
  std::error_code ec;
  fs::create_directories(cfg_.placesDir, ec);
  if (disk_) disk_->post([path, text] { writeFileDurable(path, text); });  // (a slow drive never holds the window)
  else writeFileDurable(path, text);
}

void Session::loadAway() {
  std::string t;
  Json j;
  const std::string path = placesFile();
  if (path.empty() || !readFileText(path, t, 16 << 20) || !jsonParse(t, j)) return;
  for (const auto& [name, where] : j.object)
    if (where.is(Json::Type::String) && !isFullPath(name) && !where.str.empty()) away_[name] = where.str;
}

bool Session::isPlaceHere(const std::string& path) const {
  return std::any_of(away_.begin(), away_.end(), [&](const auto& a) { return a.second == path; });
}

// The song as the project file holds it: this computer's own missing files by their names. Others can read that file
// when the folder is a shared one, and the names of folders here are not theirs to know.
void Session::nameAway(Song& song) const {
  forEachRef(song, [&](std::string& p, bool) { nameHere(p); });
  for (std::string& f : song.surround.foldFiles) nameHere(f);
  std::sort(song.surround.foldFiles.begin(), song.surround.foldFiles.end());
}

void Session::nameHere(std::string& p) const {
  if (!isFullPath(p)) return;
  for (const auto& [name, where] : away_)
    if (where == p) {
      p = name;
      return;
    }
  foreignName(p);
}

void Session::bringBackAway() {
  std::map<std::string, std::string> back, names;  // place here -> its copy in the project
  const std::string base = fs::path(cfg_.folder).lexically_normal().generic_string() + "/";
  Song copy = doc_.song();
  forEachRef(copy, [&](std::string& p, bool folder) {
    if (!isFullPath(p) || back.count(p) || fs::path(p).lexically_normal().generic_string().rfind(base, 0) == 0) return;
    if (!isPlaceHere(p)) return;  // (K-643: refsToLocal lets no other through)
    const std::string rel = importRef(p, folder);
    if (rel.empty()) return;
    if (!folder) noteAddedName(names, rel, p);
    back[p] = localPath(rel);
  });
  if (back.empty()) return;
  for (auto it = away_.begin(); it != away_.end();) it = back.count(it->second) ? away_.erase(it) : std::next(it);
  saveAway();
  doc_.patchSong([&](Song& s) {
    forEachRef(s, [&](std::string& p, bool) {
      if (auto it = back.find(p); it != back.end()) p = it->second;
    });
    receipt::rememberNames(s, names);
  });
}

void Session::refreshFlOrigin() {
  floDirty_ = false;
  if (floMine_) return;
  const Json shared = replica_.materialize({"flo"});
  floCache_ = floFromJson(shared);
  floCache_.elsewhere = floCache_.empty() && shared.is(Json::Type::Object) && shared.find("held");
}

bool Session::saveFlOrigin() const {
  const std::string path = (fs::path(cfg_.folder) / kDir / "florigin.json").string(), text = jsonCompact(floToJson(floCache_));
  if (!disk_) return writeFileDurable(path, text);
  disk_->post([path, text] { writeFileDurable(path, text); });
  return true;
}

void Session::loadFlOrigin() {
  std::string t;
  Json j;
  if (!readFileText((fs::path(cfg_.folder) / kDir / "florigin.json").string(), t, 1ll << 30) || !jsonParse(t, j)) return;
  floCache_ = floFromJson(j);
  floMine_ = !floCache_.empty();
}

bool Session::tidyReceipt(Json& receipt) {
  std::map<std::string, std::string> moved;
  for (const auto& [name, where] : away_) moved[where] = name;
  const auto hashOf = [](const std::string& p) {
    std::error_code ec;
    std::string h = receipt::hashFromName(p);
    if (h.empty() && isFullPath(p) && fs::is_regular_file(p, ec)) h = update::sha256File(p);
    return h;
  };
  const bool files = receipt::relinkSavedFiles(receipt, moved, hashOf);
  return receipt::dropPathsFromTrail(receipt) || files;
}

void Session::tidyLocalNames() {
  const Song& now = doc_.song();
  std::string receiptText;
  bool receiptChanged = false;
  if (!now.trackReceipt.empty() && (!shadowValid_ || now.trackReceipt != shadow_.trackReceipt)) {
    Json j;
    if (jsonParse(now.trackReceipt, j) && tidyReceipt(j)) receiptText = jsonCompact(j), receiptChanged = true;
  }
  // A checkpoint holds the whole project as text: the same names as the shared song ("Audio/<hash>", a bare name).
  std::vector<HistoryCheckpoint> checkpoints;
  bool checkpointsChanged = false;
  if (!now.historyCheckpoints.empty() && (!shadowValid_ || !(now.historyCheckpoints == shadow_.historyCheckpoints))) {
    checkpoints = now.historyCheckpoints;
    const std::string audioDir = (fs::path(cfg_.folder) / "Audio").lexically_normal().generic_string() + "/";
    std::map<std::string, std::string> shared;
    for (HistoryCheckpoint& cp : checkpoints) {
      const auto had = std::find_if(shadow_.historyCheckpoints.begin(), shadow_.historyCheckpoints.end(),
                                    [&](const HistoryCheckpoint& x) { return shadowValid_ && x.snapshot == cp.snapshot; });
      Json j;
      if (had != shadow_.historyCheckpoints.end() || !jsonParse(cp.snapshotJson(), j)) continue;
      bool changed = false;
      forEachPluginJson(j, [&](Json& plug) {
        Json* data = plug.find("data") ? &plug.object["data"] : nullptr;
        if (!data || !data->is(Json::Type::String) || data->str.empty()) return;
        PluginState st;
        st.type = plug.text("type");
        st.data = data->str;
        if (forEachStateRef(st, [&](std::string& p, bool folder) {
              if (!isFullPath(p) && (safeAudioName(p) || p.find_first_of("/\\") == std::string::npos)) return;
              auto it = shared.find(p);
              if (it == shared.end()) {
                const std::string g = fs::path(p).lexically_normal().generic_string();
                std::string rel = g.rfind(audioDir, 0) == 0 ? "Audio/" + g.substr(audioDir.size()) : isFullPath(p) ? importRef(p, folder) : std::string();
                it = shared.emplace(p, rel.empty() ? awayName(p) : rel).first;
              }
              p = it->second;
            })) {
          data->str = st.data;
          changed = true;
        }
      });
      foldFilesJson(j, [&](std::string& p) {  // named as the references are
        const std::string was = p, g = fs::path(p).lexically_normal().generic_string();
        if (auto it = shared.find(p); it != shared.end()) p = it->second;
        else if (g.rfind(audioDir, 0) == 0) p = "Audio/" + g.substr(audioDir.size());
        else nameHere(p);
        changed = changed || p != was;
      });
      if (auto r = j.object.find("trackReceipt"); r != j.object.end()) changed = tidyReceipt(r->second) || changed;
      changed = j.object.erase("flOrigin") > 0 || changed;
      if (changed) cp.snapshot = std::make_shared<const std::string>(jsonCompact(j)), checkpointsChanged = true;
    }
  }
  if (!receiptChanged && !checkpointsChanged) return;
  doc_.patchSong([&](Song& s) {
    if (receiptChanged) s.trackReceipt = receiptText;
    if (checkpointsChanged) s.historyCheckpoints = checkpoints;
  });
}

void Session::flushLocal() {
  if (!attached_ || stopped_) return;
  // (c080-clips-rdel: an undo group that ended after its edits were sent changes no revision; its
  // step still has to get what it sent)
  if (doc_.revision() == lastRev_ && (unfiledOps_.empty() || doc_.groupDepth() > 0)) return;
  if (!ready_ || previewing_) {
    lastRev_ = doc_.revision();
    return;
  }
  const auto t0 = std::chrono::steady_clock::now();
  settleTracksShownHere(doc_, shadowValid_ ? &shadow_ : nullptr,
                        doc_.pushCount() != lastPush_ || doc_.history().stateSerial() != lastSerial_);  // K-314 B-03
  tidyLocalNames();
  std::vector<Op> ops;
  std::string bad;
  auto next = [this] { return hlc_.tick(); };
  diffIncremental(ops, &bad);  // (installed plugins are shared since k078-collabplug: nothing refused)
  if (!(doc_.song().flOrigin == floShadow_)) {
    if (doc_.song().flOrigin.empty()) {  // (a song that came without it: a version, an older checkpoint)
      doc_.patchSong([&](Song& s) { s.flOrigin = floCache_; });
    } else {  // K-566: held here, never sent
      floCache_ = doc_.song().flOrigin;
      floMine_ = true;
      saveFlOrigin();
      const Json shared = replica_.materialize({"flo"});
      if (shared.is(Json::Type::Object) && shared.object.empty()) replica_.diff({"flo"}, floHeldJson(true), me_, next, ops);
    }
    floShadow_ = floCache_;
  }
  // K-141: the changes since the last flush belong to the newest step when the history moved on
  // (a new step, or the newest one grew: a merge, a gesture's later edits); they are filed on
  // that step itself (its CollabStep note), so trimming the history drops the record with it.
  const uint64_t serial = doc_.history().stateSerial(), push = doc_.pushCount();
  const bool changed = push != lastPush_ || serial != lastSerial_;
  lastPush_ = push;
  lastSerial_ = serial;
  lastRev_ = doc_.revision();
  lastFlush_ = now_;
  SessionValues localNow = sessionValues(doc_.song());
  if (changed)
    if (CollabStep* st = topStep(true)) {
      // solo, arm ... stay here: the step keeps what it changed of them, to undo it here
      for (const SessionChange& c : sessionChanges(localShadow_, localNow)) {
        auto it = std::find_if(st->local.begin(), st->local.end(), [&](const SessionChange& x) { return x.key == c.key; });
        if (it == st->local.end()) st->local.push_back(c);
        else it->after = c.after;
      }
      st->local.erase(std::remove_if(st->local.begin(), st->local.end(), [](const SessionChange& x) { return x.before == x.after; }),
                      st->local.end());
      if (!st->madeAtMs) st->madeAtMs = wallNowMs();
    }
  localShadow_ = std::move(localNow);
  // c080-clips-rdel: what was sent while an undo group was open is filed on the step it made (first:
  // its writes came before these); a group that ended making no step leaves nothing to file.
  if (changed && !unfiledOps_.empty()) recordStep(unfiledOps_, unfiledBefore_);
  if (changed || doc_.groupDepth() == 0) unfiledOps_.clear(), unfiledBefore_.clear();
  if (!ops.empty()) {
    if (gesture_)
      for (const auto& op : ops) gestureObjects_.insert(objectOf(op.path));
    if (!changed && doc_.groupDepth() == 0) followInSteps(ops);
    makeLocalBatch(std::move(ops), true, changed);
  }
  lastFlushMs_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

bool Session::makeLocalBatch(std::vector<Op> ops, bool undoable, bool record) {
  if (ops.empty()) return true;
  // c080-clips-rdel: an undoable local change made inside a still open undo group: kept until the
  // group's step exists (flushLocal files it there), so undoing that step takes it back too.
  const bool hold = !record && undoable && doc_.groupDepth() > 0;
  std::vector<Json> before;
  if (record || hold) {
    before.reserve(ops.size());
    for (const auto& op : ops)
      before.push_back(op.kind == OpKind::Del || op.kind == OpKind::Ins ? replica_.materialize(op.path) : Json());
  }
  // K-106 (Q-18): a channel's first notes in a pattern: their list made at a low stamp (Replica::diff), after ops with
  // later ones. Stamps strictly increase inside a batch (every Gridline checks it): those go first, in a batch of their
  // own, in order; both batches are one step.
  std::vector<std::vector<Op>> parts;
  {
    std::vector<Op> early, rest;
    std::vector<Json> beforeEarly, beforeRest;
    uint64_t top = 0;
    for (size_t i = 0; i < ops.size(); ++i) {
      const bool low = ops[i].t <= top;
      if (!low) top = ops[i].t;
      (low ? early : rest).push_back(std::move(ops[i]));
      if (!before.empty()) (low ? beforeEarly : beforeRest).push_back(std::move(before[i]));
    }
    if (!early.empty()) {
      std::vector<size_t> order(early.size());
      for (size_t i = 0; i < order.size(); ++i) order[i] = i;
      std::stable_sort(order.begin(), order.end(), [&](size_t x, size_t y) { return early[x].t < early[y].t; });
      std::vector<Op> e;
      std::vector<Json> be;
      for (size_t k : order) {
        e.push_back(std::move(early[k]));
        if (!beforeEarly.empty()) be.push_back(std::move(beforeEarly[k]));
      }
      for (size_t i = 1; i < e.size(); ++i) e[i].t = std::max(e[i].t, e[i - 1].t + 1);
      parts.push_back(std::move(e));
      before = std::move(be);
      before.insert(before.end(), std::make_move_iterator(beforeRest.begin()), std::make_move_iterator(beforeRest.end()));
    }
    if (early.empty()) before = std::move(beforeRest);  // (all in order: as they came)
    if (!rest.empty()) parts.push_back(std::move(rest));
  }
  std::vector<Op> all;
  for (std::vector<Op>& part : parts) {
    Batch b;
    b.site = me_;
    b.seq = mySeq_ + 1;
    b.deps = vv_;
    b.deps[me_] = mySeq_;
    b.name = cleanName(cfg_.profile.name);
    b.ops = std::move(part);
    b.signWith(cfg_.identity);
    if (!tryApply(b, true)) return false;
    all.insert(all.end(), b.ops.begin(), b.ops.end());
    broadcastBatch(batches_[me_][b.seq], 0);
  }
  if (record) {
    recordStep(all, before);
  } else if (hold) {
    unfiledOps_.insert(unfiledOps_.end(), all.begin(), all.end());
    unfiledBefore_.insert(unfiledBefore_.end(), before.begin(), before.end());
  }
  return true;
}

namespace {

int classOf(OpKind k) { return k == OpKind::Set ? 0 : k == OpKind::Mov ? 1 : 2; }

std::string regKey(const Path& p, int cls) { return joinPath(p) + "#" + static_cast<char>('0' + cls); }

bool sameJson(const Json& a, const Json& b) { return jsonCompact(a) == jsonCompact(b); }

// K-688: a Junction's modules, values and cables travel as one value (its data), so anything a collaborator does
// in the same Junction (or the state their computer reads from a plugin in it) writes over all of it. Here the
// change `from` -> `to` is made in `onto` part by part (junctionCarry). False: not a Junction's data.
bool carryJunction(const Json& from, const Json& to, const Json& onto, bool strict, Json& out, packs::modulation::JCarry& n) {
  if (!from.is(Json::Type::String) || !to.is(Json::Type::String) || !onto.is(Json::Type::String)) return false;
  std::string text;
  if (!packs::modulation::junctionCarry(from.str, to.str, onto.str, strict, text, n)) return false;
  out = Json::makeString(text);
  return true;
}

// K-141 (D4): fields that are undone together or not at all: a clip's placement, a note, an
// automation point. "" = the register alone.
std::string unitOf(const Path& p) {
  for (size_t k = 0; k < p.size(); ++k) {
    if (p[k] == "notes" && p.size() >= k + 4) return joinPath(Path(p.begin(), p.begin() + static_cast<std::ptrdiff_t>(k + 3)));
    if (p[k] == "points" && p.size() >= k + 3) return joinPath(Path(p.begin(), p.begin() + static_cast<std::ptrdiff_t>(k + 2)));
    if (p[k] == "playlist" && p.size() == k + 3) {
      const std::string& f = p[k + 2];
      if (f == "track" || f == "start" || f == "length" || f == "offset")
        return joinPath(Path(p.begin(), p.begin() + static_cast<std::ptrdiff_t>(k + 2))) + "#place";
    }
  }
  return {};
}

// An object of one of the project's five lists ("song/channels/#5").
// The song's id counter: it only ever grows (ids must never be handed out twice), so undo and
// redo leave it alone and it is never "someone else's change" to a step.
bool isIdCounter(const Path& p) { return p.size() == 2 && p[0] == "song" && p[1] == "nextId"; }

bool isTopObject(const Path& p) { return p.size() == 3 && p[0] == "song" && isList(p[1]) && !p[2].empty() && p[2][0] == '#'; }

// Fields whose number is the id of another object (clips -> patterns, routes -> inserts ...),
// and maps keyed by a channel id (a pattern's notes and steps).
bool isRefField(const std::string& k) {
  return k == "pattern" || k == "source" || k == "mixerTrack" || k == "to" || k == "mixer" || k == "channel" || k == "owner" ||
         k == "target";
}
bool isChannelMap(const std::string& k) { return k == "notes" || k == "steps" || k == "stepProps" || k == "stepLoop" || k == "lanes"; }

}  // namespace

size_t CollabStep::approxBytes() const {
  size_t n = sizeof(*this);
  for (const auto& g : groups)
    n += sizeof(g) + g.key.size() * 2 + g.unit.size() + jsonCompact(g.backVal).size() + jsonCompact(g.fwdVal).size() +
         jsonCompact(g.backContent).size() + jsonCompact(g.tookFrom).size() + jsonCompact(g.tookTo).size();
  return n + local.size() * sizeof(SessionChange);
}

CollabStep* Session::topStep(bool create) {
  const size_t pos = doc_.history().position();
  if (pos == 0) return nullptr;
  StepNote* n = doc_.stepNote(pos - 1, NoteSlot::Collab);
  if (!n && create) {
    auto made = std::make_shared<CollabStep>();
    made->followed = followSeq_;
    doc_.setStepNote(pos - 1, NoteSlot::Collab, std::move(made));
    n = doc_.stepNote(pos - 1, NoteSlot::Collab);
  }
  return dynamic_cast<CollabStep*>(n);
}

void Session::recordStep(const std::vector<Op>& ops, const std::vector<Json>& before) {
  CollabStep* st = topStep(true);
  if (!st) return;
  settleStep(*st);
  for (size_t i = 0; i < ops.size(); ++i) {
    const Op& op = ops[i];
    const int cls = classOf(op.kind);
    const std::string key = regKey(op.path, cls);
    auto it = st->index.find(key);
    if (it == st->index.end()) {
      CollabStep::Group g;
      g.path = op.path;
      g.key = key;
      g.unit = cls == 2 ? std::string() : unitOf(op.path);
      g.cls = cls;
      if (cls == 0) g.backVal = op.prev;
      if (cls == 1) g.backPos = op.prev.str;
      if (cls == 2) {
        const bool wasThere = i < before.size() && !before[i].is(Json::Type::Null);
        g.backPres = op.kind == OpKind::Del || (op.kind == OpKind::Ins && wasThere);
        if (wasThere) g.backContent = before[i];
      }
      it = st->index.emplace(key, st->groups.size()).first;
      st->groups.push_back(std::move(g));
    } else {
      // C2: a collaborator wrote this register between two writes of this step (a long
      // merge): undoing the step gives back their value, not the one from before them.
      CollabStep::Group& g = st->groups[it->second];
      if (cls == 0 && !sameJson(op.prev, g.fwdVal)) {
        // (in a Junction: what they changed goes into the value from before the step, the rest of it stays)
        packs::modulation::JCarry n;
        if (!carryJunction(g.fwdVal, op.prev, g.backVal, false, g.backVal, n)) g.backVal = op.prev;
      }
      if (cls == 1 && op.prev.str != g.fwdPos) g.backPos = op.prev.str;
    }
    CollabStep::Group& g = st->groups[it->second];
    if (cls == 0) g.fwdVal = op.value;
    if (cls == 1) g.fwdPos = op.pos;
    if (cls == 2) {
      g.fwdPres = op.kind != OpKind::Del;
      if (op.kind == OpKind::Ins) g.fwdVal = op.value;  // content to re-insert on redo
    }
    g.mine = Stamp{op.t, me_};
    // Q-18: a channel's first notes' list is made at a low stamp (Replica::diff) so a list made elsewhere at the same
    // moment keeps its notes; to undo it is as made now (others' writes from before it never count as after it).
    if (op.kind == OpKind::Ins && op.value.is(Json::Type::Array) && op.value.array.empty() && op.path.size() >= 4 &&
        op.path[op.path.size() - 2] == "notes" && op.path[op.path.size() - 4] == "patterns")
      g.mine = Stamp{std::max(op.t, hlc_.last()), me_}, g.fwdVal = replica_.materialize(op.path);  // (with its notes)
    if (st->madeAt.zero()) st->madeAt = g.mine;
  }
  if (!st->madeAtMs) st->madeAtMs = wallNowMs();
  st->state = CollabStep::State::Done;
  doc_.touchStepNote(doc_.history().position() - 1);
}

// K-699: one write of a plugin's state without a step (followInSteps).
struct Session::Follow {
  uint64_t seq = 0;
  std::string key;  // the register
  Json from, to;    // as written; given up once read into `change`
  bool read = false, parts = false;
  packs::modulation::JChange change;  // parts: a Junction's
  void readIn() {
    if (read) return;
    read = true;
    parts = from.is(Json::Type::String) && to.is(Json::Type::String) && packs::modulation::junctionChange(from.str, to.str, change);
    if (parts) from = to = Json();
    else change = {};
  }
  Json text(bool after) const {
    return parts ? Json::makeString(packs::modulation::serializeJunction(after ? change.to : change.from)) : after ? to : from;
  }
  size_t bytes() const {
    size_t n = from.str.size() + to.str.size();
    for (const packs::modulation::JGraph* g : {&change.from, &change.to})
      for (const packs::modulation::JNode& m : g->nodes) n += m.plugin.data.size() + m.plugin.original.size() + m.flOrig.size() + m.flRaw.size();
    return n;
  }
};

// K-688: after an undo or redo this computer reads an installed plugin's state again and writes it into the project
// without a step (HostedUi takeOver). The steps' records follow, so the next undo or redo does not take the plugin
// for changed by someone since: a plugin added, undone and redone is taken away again by the next undo.
void Session::followInSteps(const std::vector<Op>& ops) {
  bool any = false;
  for (const Op& op : ops) {
    if (op.kind != OpKind::Set || op.path.size() < 5 || op.path.back() != "data" || !isTopObject(Path(op.path.begin(), op.path.begin() + 3)) ||
        (op.path[3] != "plugin" && op.path[3] != "slots"))
      continue;
    if (!follows_.empty()) follows_.back()->readIn();  // (at most one is kept as written, whole)
    auto f = std::make_shared<Follow>();
    f->seq = ++followSeq_;
    f->key = regKey(op.path, 0);
    f->from = op.prev, f->to = op.value;
    follows_.push_back(std::move(f));
    any = true;
  }
  if (!any) return;
  historySavedSize_ = ~size_t{0};  // the history on disk gets it too
  pruneFollows();
  const auto held = [&] { return std::accumulate(follows_.begin(), follows_.end(), size_t{0}, [](size_t n, const auto& f) { return n + f->bytes(); }); };
  if (held() <= followMaxBytes || (follows_.back()->readIn(), held() <= followMaxBytes)) return;
  for (size_t i = 0; i < doc_.history().size(); ++i)
    if (auto* st = dynamic_cast<CollabStep*>(doc_.stepNote(i, NoteSlot::Collab))) settleStep(*st);
  follows_.clear();
}

void Session::settleStep(CollabStep& st) {
  const uint64_t since = std::exchange(st.followed, followSeq_);
  for (CollabStep::Group& g : st.groups) {
    if (g.cls != 0) continue;
    std::vector<Follow*> due;
    for (auto& f : follows_)
      if (f->seq > since && f->key == g.key) f->readIn(), due.push_back(f.get());
    if (due.empty()) continue;
    const bool took = g.tookTo.is(Json::Type::String);
    for (Json* v : {&g.backVal, &g.fwdVal, took ? &g.tookFrom : nullptr, took ? &g.tookTo : nullptr}) {
      if (!v) continue;
      std::vector<const packs::modulation::JChange*> run;
      const auto make = [&] {
        if (!run.empty() && v->is(Json::Type::String)) packs::modulation::junctionCarryAll(run, v->str);
        run.clear();
      };
      for (const Follow* f : due) {
        if (f->parts) {
          run.push_back(&f->change);
          continue;
        }
        make();
        if (sameJson(*v, f->from)) *v = f->to;
      }
      make();
    }
  }
}

// Only what a step still has to get is kept.
void Session::pruneFollows() {
  if (follows_.empty()) return;
  std::map<std::string, uint64_t> has;  // register -> the least any step that wrote it has
  for (size_t i = 0; i < doc_.history().size(); ++i)
    if (auto* st = dynamic_cast<const CollabStep*>(doc_.stepNote(i, NoteSlot::Collab)))
      for (const auto& f : follows_)
        if (st->index.count(f->key)) {
          auto [it, fresh] = has.emplace(f->key, st->followed);
          if (!fresh) it->second = std::min(it->second, st->followed);
        }
  follows_.erase(std::remove_if(follows_.begin(), follows_.end(), [&](const auto& f) {
    const auto it = has.find(f->key);
    return it == has.end() || f->seq <= it->second;
  }), follows_.end());
}

// ------------------------------------------------------ others' writes ----
void Session::noteForeign(const Op& op, SiteId site, const Json& before) {
  if (op.path.empty() || (op.path[0] != "song" && op.path[0] != "meta" && op.path[0] != "flo")) return;
  if (op.path[0] == "meta" && op.path.size() >= 2 && op.path[1].rfind("chat:", 0) == 0) return;  // K-86 part 2: chat never affects undo conflicts
  const Stamp s{op.t, site};
  {
    ForeignWrite w;
    w.s = s;
    w.before = before;
    const int cls = classOf(op.kind);
    if (cls == 0) w.after = op.value;
    else if (cls == 1) w.after = Json::makeString(op.pos);
    else {
      w.after.type = Json::Type::Bool;
      w.after.boolean = op.kind != OpKind::Del;
    }
    auto& v = foreignLog_[regKey(op.path, cls)];
    v.push_back(std::move(w));
    if (v.size() > 32) v.erase(v.begin());
  }
  auto bump = [&](std::unordered_map<std::string, Stamp>& m, const std::string& k) {
    auto it = m.find(k);
    if (it == m.end()) m.emplace(k, s);
    else if (it->second < s) it->second = s;
  };
  bump(foreignAt_, regKey(op.path, classOf(op.kind)));
  std::string k;
  for (size_t i = 0; i < op.path.size(); ++i) {
    if (i) k += '\x1f';
    k += op.path[i];
    bump(foreignIn_, k);
  }
  marksDirty_ = true;
  // C2: someone wrote what our open (mergeable) step writes: our next write is a step of its own
  if (const size_t pos = doc_.history().position(); pos > 0 && pos == doc_.history().size())
    if (auto* top = dynamic_cast<CollabStep*>(doc_.stepNote(pos - 1, NoteSlot::Collab)))
      if (auto it = top->index.find(regKey(op.path, classOf(op.kind))); it != top->index.end()) {
        // (K-688: elsewhere in the same Junction: the step goes on)
        settleStep(*top);
        const CollabStep::Group& g = top->groups[it->second];
        Json rest;
        packs::modulation::JCarry n;
        if (g.cls != 0 || !carryJunction(g.fwdVal, g.backVal, op.value, true, rest, n) || n.left > 0) breakMerge_ = true;
      }
}

Stamp Session::foreignWithin(const Path& p) const {
  auto it = foreignIn_.find(joinPath(p));
  return it == foreignIn_.end() ? Stamp{} : it->second;
}

// True when someone else's writes of `key` after `mine` left it otherwise than `expected` (what
// our step, or its last undo / redo, left there), as far as the writes tell: writes that cancel
// out leave it ours.
bool Session::blockedBy(const std::string& key, const Json& expected, const Stamp& mine) const {
  auto at = foreignAt_.find(key);
  if (at == foreignAt_.end() || !(at->second > mine)) return false;
  auto it = foreignLog_.find(key);
  if (it == foreignLog_.end()) return true;
  std::vector<const ForeignWrite*> after;
  for (const auto& w : it->second)
    if (w.s > mine) after.push_back(&w);
  if (after.empty()) return true;  // older than the log keeps
  std::sort(after.begin(), after.end(), [](const ForeignWrite* a, const ForeignWrite* b) { return a->s < b->s; });
  // Writes that end on the value they started from cancel out (a collaborator who changed it and
  // undid that, also on top of a later step of ours); whether the register still holds what we
  // left there is checked on the register itself. An ancestor must be shown again.
  if (!sameJson(after.front()->before, after.back()->after)) return true;
  return expected.is(Json::Type::Bool) && !sameJson(after.back()->after, expected);
}

// True when someone else changed register `g` (or removed an object holding it) since our step
// wrote it (dir -1, undo) or since our last undo of it (dir +1, redo). Our own later steps and
// their undos / redos never count.
bool Session::foreignSince(const CollabStep::Group& g, int dir) const {
  Json expected;
  if (g.cls == 0) expected = dir < 0 ? g.fwdVal : g.backVal;
  else if (g.cls == 1) expected = Json::makeString(dir < 0 ? g.fwdPos : g.backPos);
  else {
    expected.type = Json::Type::Bool;
    expected.boolean = dir < 0 ? g.fwdPres : g.backPres;
  }
  if (blockedBy(g.key, expected, g.mine)) return true;
  if (g.path.size() > 1) {
    Json shown;
    shown.type = Json::Type::Bool;
    shown.boolean = true;
    Path a;
    for (size_t i = 0; i + 1 < g.path.size(); ++i) {
      a.push_back(g.path[i]);
      if (blockedBy(regKey(a, 2), shown, g.mine)) return true;
    }
  }
  return false;
}

// True when someone else has, after `mine`, written inside `p` or (an object of the five lists)
// made something of theirs refer to it: a clip of a pattern, notes for a channel, a route or a
// send to an insert, a link to a controller. A referrer the same undo / redo takes back (`undoing`:
// the registers and objects it rewrites or removes) does not count: its reference goes with it
// (CI-1118: Clips' instrument track, renumbered by a collaborator, kept the instrument it was made with).
bool Session::usedByOthers(const Path& p, const Stamp& mine, const Json& expected, std::set<SiteId>& who,
                           const std::set<std::string>* undoing) const {
  bool used = false;
  if (auto it = foreignIn_.find(joinPath(p)); it != foreignIn_.end() && it->second > mine &&
      (expected.is(Json::Type::Null) || !sameJson(replica_.materialize(p), expected))) {  // changed and not put back
    who.insert(it->second.site);
    used = true;
  }
  if (!isTopObject(p)) return used;
  const std::string id = p[2].substr(1);
  const Node* song = replica_.find({"song"});
  if (!song) return used;
  auto foreignAtPath = [&](const Path& q) {
    if (auto it = foreignIn_.find(joinPath(q)); it != foreignIn_.end() && it->second > mine) {
      who.insert(it->second.site);
      used = true;
    }
  };
  auto goesToo = [&](const Path& q) {  // q or an object holding it is taken back by this step
    if (!undoing) {
      return false;
    }
    for (size_t len = q.size(); len >= 2; --len) {
      if (undoing->count(joinPath(Path(q.begin(), q.begin() + static_cast<std::ptrdiff_t>(len))))) {
        return true;
      }
    }
    return false;
  };
  Path path = {"song"};
  std::function<void(const Node&, const std::string&)> walk = [&](const Node& n, const std::string& key) {
    if (path.size() >= 2 && path[1] == p[1] && path.size() >= 3 && path[2] == p[2]) return;  // the object itself
    for (const auto& [k, c] : visibleKids(n, Stamp{})) {
      path.push_back(*k);
      if (c->kind == Node::Kind::Value) {
        if (isRefField(*k) && c->val.is(Json::Type::Number) && std::to_string(static_cast<long long>(c->val.number)) == id && !goesToo(path)) {
          foreignAtPath(Path(path.begin(), path.end() - 1));
        }
      } else {
        if (isChannelMap(key) && *k == id) foreignAtPath(path);
        walk(*c, *k);
      }
      path.pop_back();
    }
  };
  walk(*song, "song");
  return used;
}

void Session::seedForeignFromReplica() {
  // A snapshot keeps only the newest write of each register: what others wrote last is the
  // best record of their edits from before a restart (the op log adds the rest as it replays).
  const Node* song = replica_.find({"song"});
  if (!song) return;
  Path path = {"song"};
  std::function<void(const Node&)> walk = [&](const Node& n) {
    for (const auto& [k, c] : n.kids) {
      path.push_back(k);
      auto seed = [&](const Stamp& s, int cls) {
        if (s.zero() || s.site == me_) return;
        Op op;
        op.t = s.t;
        op.path = path;
        op.kind = cls == 0 ? OpKind::Set : cls == 1 ? OpKind::Mov : OpKind::Ins;
        noteForeign(op, s.site, Json());
      };
      seed(c->valS, 0);
      seed(c->posS, 1);
      seed(c->presS, 2);
      walk(*c);
      path.pop_back();
    }
  };
  walk(*song);
  breakMerge_ = false;
}

void Session::pruneForeign() {
  Stamp oldest;
  bool any = false;
  for (size_t i = 0; i < doc_.history().size(); ++i)
    if (auto* st = dynamic_cast<const CollabStep*>(doc_.stepNote(i, NoteSlot::Collab)))
      if (!st->madeAt.zero() && (!any || st->madeAt < oldest)) {
        oldest = st->madeAt;
        any = true;
      }
  if (!any) {
    foreignAt_.clear();
    foreignIn_.clear();
    foreignLog_.clear();
    return;
  }
  for (auto* m : {&foreignAt_, &foreignIn_})
    for (auto it = m->begin(); it != m->end();) it = it->second < oldest ? m->erase(it) : std::next(it);
  for (auto it = foreignLog_.begin(); it != foreignLog_.end();) {
    auto& v = it->second;
    v.erase(std::remove_if(v.begin(), v.end(), [&](const ForeignWrite& w) { return w.s < oldest; }), v.end());
    it = v.empty() ? foreignLog_.erase(it) : std::next(it);
  }
}

// Which collaborators have since changed what each step (or its last undo / redo) wrote: the
// history panel shows it.
void Session::refreshStepMarks() {
  const size_t n = doc_.history().size();
  const size_t from = n > 500 ? n - 500 : 0;
  for (size_t i = from; i < n; ++i) {
    auto* st = dynamic_cast<CollabStep*>(doc_.stepNote(i, NoteSlot::Collab));
    if (!st) continue;
    const int dir = i < doc_.history().position() ? -1 : 1;  // applied steps: what an undo would meet
    std::set<SiteId> by;
    for (const auto& g : st->groups)
      if (!isIdCounter(g.path) && foreignSince(g, dir))
        if (auto it = foreignAt_.find(g.key); it != foreignAt_.end()) by.insert(it->second.site);
    st->changedBy.assign(by.begin(), by.end());
  }
}

// A value of this computer's own settings (solo, arm, monitor, input, record point, a clip's
// launch, a track's fold and height, plugin listen / hold): a step that changed it is undone
// here too.

// --------------------------------------------------------------- history ----
bool Session::historyStep(int dir) {
  flushLocal();
  if (previewing_) return false;  // the review shows a side that is not the project: nothing to undo there
  StepOutcome out;
  size_t skipped = 0;
  for (;;) {
    out = StepOutcome();
    if (!stepOnce(dir, out)) {
      if (skipped == 0) return false;
      break;
    }
    const bool canMore = dir < 0 ? doc_.history().canUndo() : doc_.history().canRedo();
    if (cfg_.skipEmptyUndo && out.applied == 0 && canMore) {
      ++skipped;
      continue;
    }
    break;
  }
  tellOutcome(dir, out, skipped);
  return true;
}

bool Session::stepOnce(int dir, StepOutcome& out) {
  const UndoStack& h = doc_.history();
  if (dir < 0 ? !h.canUndo() : !h.canRedo()) return false;
  const size_t idx = dir < 0 ? h.position() - 1 : h.position();
  out.label = h.labelAt(idx);
  // The step's own command is never run here: it was made on the song as it was then, and the
  // objects it names may be gone or changed by others since (a removed clip). What it did is in
  // its record: the shared part as new edits of ours, this computer's settings by object.
  auto* st = dynamic_cast<CollabStep*>(doc_.stepNote(idx, NoteSlot::Collab));
  if (!doc_.stepHistory(dir, nullptr)) return false;
  lastSerial_ = doc_.history().stateSerial();
  lastPush_ = doc_.pushCount();
  lastRev_ = doc_.revision();
  if (!st) return true;
  out.hadRecord = true;
  settleStep(*st);
  const size_t n = st->groups.size();
  // 1. which registers are still ours to write (C1: our own later steps never count)
  std::vector<char> ok(n, 1);
  for (size_t k = 0; k < n; ++k) {
    CollabStep::Group& g = st->groups[k];
    if (foreignSince(g, dir)) {
      ok[k] = 0;
      continue;
    }
    const Node* node = replica_.find(g.path);
    if (g.cls == 0) {
      const Json& want = dir < 0 ? g.fwdVal : g.backVal;  // what this step left there
      if (!node || !sameJson(node->val, want)) ok[k] = 0;
    } else if (g.cls == 1) {
      const std::string& want = dir < 0 ? g.fwdPos : g.backPos;
      if (!node || node->pos != want) ok[k] = 0;
    } else if (g.kids.empty()) {
      const bool want = dir < 0 ? g.fwdPres : g.backPres;
      if (replica_.visible(g.path) != want) ok[k] = 0;
    }
  }
  // K-688: a Junction changed since: what this step did in it, where that is still as the step left it
  std::map<size_t, Json> partly;  // group -> the value to write
  for (size_t k = 0; k < n; ++k) {
    const CollabStep::Group& g = st->groups[k];
    const Node* node = replica_.find(g.path);
    const bool part = dir > 0 && g.tookTo.is(Json::Type::String);  // the undo took only a part: so does the redo
    if ((ok[k] && !part) || g.cls != 0 || !node || !replica_.visible(g.path)) continue;
    ok[k] = 0;
    packs::modulation::JCarry c;
    Json v;
    if ((dir > 0) != g.undone) continue;  // its last undo took nothing: nothing to give back
    const Json &from = dir < 0 ? g.fwdVal : part ? g.tookTo : g.backVal, &to = dir < 0 ? g.backVal : part ? g.tookFrom : g.fwdVal;
    if (!carryJunction(from, to, node->val, true, v, c) || c.made == 0) continue;
    ok[k] = 1;
    if (c.left > 0) {
      ++out.kept;
      if (auto it = foreignAt_.find(g.key); it != foreignAt_.end()) out.keptFor.insert(it->second.site);
    }
    partly.emplace(k, std::move(v));
  }
  // 2. D4: a clip's placement, a note, an automation point: all of it or none
  std::map<std::string, bool> unitOk;
  for (size_t k = 0; k < n; ++k)
    if (!st->groups[k].unit.empty()) {
      auto [it, fresh] = unitOk.emplace(st->groups[k].unit, true);
      it->second = it->second && ok[k];
      (void)fresh;
    }
  for (size_t k = 0; k < n; ++k)
    if (!st->groups[k].unit.empty() && !unitOk[st->groups[k].unit]) ok[k] = 0;
  // what this undo / redo takes back: the values it writes again, the objects it removes
  std::set<std::string> undoing;
  for (size_t k = 0; k < n; ++k) {
    const CollabStep::Group& g = st->groups[k];
    if (!ok[k]) {
      continue;
    }
    if ((g.cls == 0 && !sameJson(g.backVal, g.fwdVal)) || (g.cls == 2 && g.kids.empty() && !(dir < 0 ? g.backPres : g.fwdPres))) {
      undoing.insert(joinPath(g.path));
    }
  }
  // 3. the inverse (undo) or the step again (redo), as new edits of ours
  std::vector<Op> ops;
  std::vector<std::pair<size_t, size_t>> owner;  // op index -> group
  auto emit = [&](size_t gi, Op op) {
    op.t = hlc_.tick();
    owner.push_back({ops.size(), gi});
    ops.push_back(std::move(op));
  };
  auto keptBy = [&](const CollabStep::Group& g) {
    if (auto it = foreignAt_.find(g.key); it != foreignAt_.end() && it->second > g.mine) out.keptFor.insert(it->second.site);
    else if (const Node* node = replica_.find(g.path)) {
      const Stamp& s = g.cls == 0 ? node->valS : g.cls == 1 ? node->posS : node->presS;
      if (s.site != me_ && !s.zero()) out.keptFor.insert(s.site);
    }
  };
  for (size_t step = 0; step < n; ++step) {
    const size_t gi = dir < 0 ? n - 1 - step : step;
    CollabStep::Group& g = st->groups[gi];
    if (isIdCounter(g.path)) continue;  // only ever grows
    if (!ok[gi]) {
      ++out.kept;
      keptBy(g);
      continue;
    }
    const Node* node = replica_.find(g.path);
    Op op;
    op.path = g.path;
    if (g.cls == 0) {
      op.kind = OpKind::Set;
      op.value = dir < 0 ? g.backVal : g.fwdVal;
      op.prev = node->val;
      const auto it = partly.find(gi);
      if (it != partly.end()) op.value = it->second;
      if (g.fwdVal.is(Json::Type::String) && packs::modulation::isJunction3(g.fwdVal.str)) {
        g.undone = dir < 0;
        g.tookFrom = dir < 0 && it != partly.end() ? op.prev : Json();
        g.tookTo = dir < 0 && it != partly.end() ? op.value : Json();
      }
      if (op.value.is(Json::Type::Object) || op.value.is(Json::Type::Array)) continue;
      if (g.path.size() > 4 && isTopObject(Path(g.path.begin(), g.path.begin() + 3)) && (g.path[3] == "plugin" || g.path[3] == "slots"))
        undonePlugins_.insert(static_cast<ObjectId>(std::strtoull(g.path[2].c_str() + 1, nullptr, 10)));
    } else if (g.cls == 1) {
      op.kind = OpKind::Mov;
      op.pos = dir < 0 ? g.backPos : g.fwdPos;
      op.prev = Json::makeString(node->pos);
      if (op.pos.empty()) continue;
    } else {
      const bool target = dir < 0 ? g.backPres : g.fwdPres;
      if (!target) {  // the object goes (undo of a create, redo of a delete)
        if (!node || !replica_.visible(g.path)) continue;
        std::set<SiteId> who;
        if (usedByOthers(g.path, g.mine, dir < 0 ? g.fwdVal : g.backContent, who, &undoing)) {
          out.keptFor.insert(who.begin(), who.end());
          ++out.kept;
          if (isTopObject(g.path) || node->kind != Node::Kind::List) {  // D3: kept, with a message
            if (isTopObject(g.path)) out.keptObjects.push_back(describeObject(joinPath(g.path)));
            continue;
          }
          // a list someone else added to (a channel's notes in a pattern): only our elements go
          g.kids.clear();
          for (const auto& [kid, c] : visibleKids(*node, Stamp{})) {
            Path kp = g.path;
            kp.push_back(*kid);
            std::set<SiteId> w2;
            if (c->presS.site != me_ || usedByOthers(kp, g.mine, Json(), w2)) continue;
            Op d;
            d.kind = OpKind::Del;
            d.path = kp;
            emit(gi, std::move(d));
            g.kids.push_back(*kid);
          }
          if (!g.kids.empty()) ++out.applied;
          continue;
        }
        op.kind = OpKind::Del;
      } else if (!g.kids.empty()) {  // redo of a list we only partly removed: our elements come back
        for (const auto& kid : g.kids) {
          Path kp = g.path;
          kp.push_back(kid);
          if (replica_.visible(kp)) continue;
          Op u;
          u.kind = OpKind::Undel;
          u.path = kp;
          emit(gi, std::move(u));
        }
        g.kids.clear();
        ++out.applied;
        continue;
      } else {
        const Json& content = dir < 0 ? g.backContent : g.fwdVal;
        // Content goes in again only where the step replaced an object that was there (or the
        // node is gone); a create undone, or a delete, is brought back as it is (its place, its
        // elements and what others did in it since).
        const bool replace = dir < 0 ? !g.backContent.is(Json::Type::Null) && g.fwdPres : g.backPres && !g.fwdVal.is(Json::Type::Null);
        // Q-19: someone made the node again after this step (an insert, which clears older content: a channel's steps
        // removed here, then set again elsewhere): bringing it back as it is would show their content, not this step's.
        const bool remadeSince = node && node->clearS > g.mine;
        if ((!node || replace || remadeSince) && !content.is(Json::Type::Null)) {
          op.kind = OpKind::Ins;
          op.value = content;
          if (node) op.pos = node->pos;
        } else if (node) {
          op.kind = OpKind::Undel;
        } else {
          continue;
        }
      }
    }
    ++out.applied;
    emit(gi, std::move(op));
  }
  if (!ops.empty()) {
    std::vector<Stamp> stamps;
    for (const auto& op : ops) stamps.push_back(Stamp{op.t, me_});
    if (makeLocalBatch(std::move(ops), false, false))
      for (const auto& [oi, gi] : owner) st->groups[gi].mine = stamps[oi];
    remoteDirty_ = true;
    dirty_.full = true;
    materialize();
  }
  if (!st->local.empty()) {  // C5: what stays on this computer is undone / redone here
    doc_.patchSong([&](Song& s) {
      for (const SessionChange& c : st->local) applySessionValue(s, c.key, dir < 0 ? c.before : c.after);
    });
    lastRev_ = doc_.revision();
    localShadow_ = sessionValues(doc_.song());
    ++out.applied;
  }
  using S = CollabStep::State;
  st->state = dir < 0 ? (out.kept == 0 ? S::Undone : out.applied == 0 ? S::NothingUndone : S::PartlyUndone)
                      : (out.kept == 0 ? S::Redone : out.applied == 0 ? S::NothingRedone : S::PartlyRedone);
  st->keptFor.assign(out.keptFor.begin(), out.keptFor.end());
  doc_.touchStepNote(idx);
  marksDirty_ = true;
  return true;
}

std::vector<ObjectId> Session::takeUndonePlugins() {
  std::vector<ObjectId> v(undonePlugins_.begin(), undonePlugins_.end());
  undonePlugins_.clear();
  return v;
}

void Session::tellOutcome(int dir, const StepOutcome& out, size_t skipped) {
  if (!onNotice) return;
  std::string names;
  for (SiteId s : out.keptFor) {
    if (!names.empty()) names += ", ";
    names += nameOf(s);
  }
  if (names.empty()) names = i18n::tr("someone");
  const std::string what = i18n::tr(out.label.c_str());
  char buf[512];
  std::string text;
  if (!out.keptObjects.empty()) {
    std::string objs;
    for (const auto& o : out.keptObjects) objs += (objs.empty() ? "" : ", ") + o;
    std::snprintf(buf, sizeof buf, i18n::tr("Kept %s because %s used it. Delete it yourself if you want it gone."), objs.c_str(),
                  names.c_str());
    text = buf;
  } else if (out.hadRecord && out.applied == 0 && out.kept > 0) {
    std::snprintf(buf, sizeof buf, dir < 0 ? i18n::tr("Nothing left to undo in %s: %s changed it after you.")
                                           : i18n::tr("Nothing left to redo in %s: %s changed it after you."),
                  what.c_str(), names.c_str());
    text = buf;
  } else if (out.kept > 0) {
    std::snprintf(buf, sizeof buf, dir < 0 ? i18n::tr("Undid %s, except what %s changed after you.")
                                           : i18n::tr("Redid %s, except what %s changed after you."),
                  what.c_str(), names.c_str());
    text = buf;
  }
  if (skipped > 0) {
    const long sk = static_cast<long>(skipped);
    std::snprintf(buf, sizeof buf, "%s",
                  (dir < 0 ? i18n::plural(sk, "Skipped %d step with nothing left to undo.", "Skipped %d steps with nothing left to undo.")
                           : i18n::plural(sk, "Skipped %d step with nothing left to redo.", "Skipped %d steps with nothing left to redo.")).c_str());
    text = text.empty() ? std::string(buf) : text + " " + buf;
  }
  if (!text.empty()) onNotice(text, false);
}

std::string Session::nameOf(SiteId s) const {
  if (auto it = peers_.find(s); it != peers_.end() && !it->second.profile.name.empty()) return it->second.profile.name;
  if (const Member* m = member(s); m && !m->name.empty()) return m->name;
  return i18n::tr("a collaborator");
}

std::string Session::describeObject(const std::string& object) const {
  const Path p = splitPath(object);
  if (p.size() < 3 || p[0] != "song") return object;
  const char* kind = p[1] == "channels" ? i18n::tr("channel")
                     : p[1] == "patterns" ? i18n::tr("pattern")
                     : p[1] == "playlist" ? i18n::tr("clip")
                     : p[1] == "mixer" ? i18n::tr("mixer track")
                     : p[1] == "automations" ? i18n::tr("automation clip")
                     : i18n::tr("item");
  const Json name = replica_.materialize({"song", p[1], p[2], "name"});
  if (name.is(Json::Type::String) && !name.str.empty()) return std::string(kind) + " " + name.str;
  return kind;
}

// --------------------------------------------------- history on disk (D9) ----
namespace {

Json stampJson(const Stamp& s) {
  Json j = Json::makeArray();
  j.array.push_back(Json::makeString(siteHex(s.t)));
  j.array.push_back(Json::makeString(siteHex(s.site)));
  return j;
}
Stamp stampFrom(const Json& j) {
  Stamp s;
  if (j.is(Json::Type::Array) && j.array.size() == 2) {
    s.t = siteFromHex(j.array[0].str);
    s.site = siteFromHex(j.array[1].str);
  }
  return s;
}
Json pathJson(const Path& p) {
  Json j = Json::makeArray();
  for (const auto& x : p) j.array.push_back(Json::makeString(x));
  return j;
}
Json boolJson(bool b) {
  Json j;
  j.type = Json::Type::Bool;
  j.boolean = b;
  return j;
}

}  // namespace

void Session::writeHistory() {
  const UndoStack& h = doc_.history();
  if (h.stateSerial() == historySavedSerial_ && h.size() == historySavedSize_) return;
  pruneFollows();
  Json j = Json::makeObject();
  j.object["format"] = Json::makeString("gridline-collab-history");
  j.object["version"] = Json::makeNumber(1);
  j.object["position"] = Json::makeNumber(static_cast<double>(h.position()));
  Json steps = Json::makeArray();
  for (size_t i = 0; i < h.size(); ++i) {
    Json s = Json::makeObject();
    s.object["label"] = Json::makeString(h.labelAt(i));
    if (auto* st = dynamic_cast<const CollabStep*>(doc_.stepNote(i, NoteSlot::Collab))) {
      s.object["madeAt"] = stampJson(st->madeAt);
      s.object["ms"] = Json::makeNumber(static_cast<double>(st->madeAtMs));
      s.object["state"] = Json::makeNumber(static_cast<double>(static_cast<int>(st->state)));
      if (!follows_.empty()) s.object["fol"] = Json::makeNumber(static_cast<double>(st->followed));
      Json gs = Json::makeArray();
      for (const auto& g : st->groups) {
        Json x = Json::makeObject();
        x.object["p"] = pathJson(g.path);
        x.object["c"] = Json::makeNumber(g.cls);
        if (!g.unit.empty()) x.object["u"] = Json::makeString(g.unit);
        if (g.cls == 0 || (g.cls == 2 && !g.fwdVal.is(Json::Type::Null))) x.object["f"] = g.fwdVal;
        if (g.cls == 0) x.object["b"] = g.backVal;
        if (g.undone) x.object["un"] = boolJson(true);  // K-688
        if (g.tookTo.is(Json::Type::String)) x.object["tf"] = g.tookFrom, x.object["tt"] = g.tookTo;
        if (g.cls == 1) {
          x.object["bp"] = Json::makeString(g.backPos);
          x.object["fp"] = Json::makeString(g.fwdPos);
        }
        if (g.cls == 2) {
          x.object["bv"] = boolJson(g.backPres);
          x.object["fv"] = boolJson(g.fwdPres);
          if (!g.backContent.is(Json::Type::Null)) x.object["bc"] = g.backContent;
          if (!g.kids.empty()) x.object["k"] = pathJson(g.kids);
        }
        x.object["m"] = stampJson(g.mine);
        gs.array.push_back(std::move(x));
      }
      s.object["groups"] = std::move(gs);
    }
    steps.array.push_back(std::move(s));
  }
  j.object["steps"] = std::move(steps);
  if (!follows_.empty()) {  // K-699 (older versions leave it out)
    Json fs = Json::makeArray();
    for (const auto& f : follows_) {
      Json x = Json::makeObject();
      x.object["s"] = Json::makeNumber(static_cast<double>(f->seq));
      x.object["k"] = Json::makeString(f->key);
      x.object["f"] = f->text(false);
      x.object["t"] = f->text(true);
      fs.array.push_back(std::move(x));
    }
    j.object["follows"] = std::move(fs);
  }
  const std::string file = (fs::path(cfg_.folder) / kDir / ("history-" + siteHex(me_) + ".json")).string();
  if (disk_) {  // FRZ-1118 (0.7.8)
    std::string text = jsonCompact(j);
    disk_->post([file, text = std::move(text)] { writeFileDurable(file, text); });
    historySavedSerial_ = h.stateSerial();
    historySavedSize_ = h.size();
  } else if (writeFileDurable(file, jsonCompact(j))) {
    historySavedSerial_ = h.stateSerial();
    historySavedSize_ = h.size();
  }
}

void Session::loadHistory() {
  const std::string file = (fs::path(cfg_.folder) / kDir / ("history-" + siteHex(me_) + ".json")).string();
  std::string text;
  Json j;
  if (!readFileText(file, text) || !jsonParse(text, j) || j.text("format") != "gridline-collab-history") return;
  const Json* steps = j.find("steps");
  if (!steps || !steps->is(Json::Type::Array)) return;
  std::vector<std::string> labels;
  std::vector<StepNotePtr> notes;
  for (const auto& s : steps->array) {
    labels.push_back(s.text("label"));
    auto st = std::make_shared<CollabStep>();
    st->madeAt = stampFrom(s.find("madeAt") ? *s.find("madeAt") : Json());
    st->madeAtMs = static_cast<uint64_t>(s.num("ms", 0));
    st->state = static_cast<CollabStep::State>(std::clamp(static_cast<int>(s.num("state", 0)), 0, 6));
    if (const double n = s.num("fol", 0); n > 0 && n < 1e15) st->followed = static_cast<uint64_t>(n);
    if (const Json* gs = s.find("groups"); gs && gs->is(Json::Type::Array))
      for (const auto& x : gs->array) {
        CollabStep::Group g;
        if (const Json* p = x.find("p"); p && p->is(Json::Type::Array))
          for (const auto& e : p->array) g.path.push_back(e.str);
        g.cls = std::clamp(static_cast<int>(x.num("c", 0)), 0, 2);
        g.key = regKey(g.path, g.cls);
        g.unit = x.text("u");
        if (const Json* f = x.find("f")) g.fwdVal = *f;
        if (const Json* b = x.find("b")) g.backVal = *b;
        if (const Json* u = x.find("un")) g.undone = u->boolean;
        if (const Json *f = x.find("tf"), *t = x.find("tt"); f && t) g.tookFrom = *f, g.tookTo = *t;
        g.backPos = x.text("bp");
        g.fwdPos = x.text("fp");
        if (const Json* b = x.find("bv")) g.backPres = b->boolean;
        if (const Json* f = x.find("fv")) g.fwdPres = f->boolean;
        if (const Json* c = x.find("bc")) g.backContent = *c;
        if (const Json* k = x.find("k"); k && k->is(Json::Type::Array))
          for (const auto& e : k->array) g.kids.push_back(e.str);
        g.mine = stampFrom(x.find("m") ? *x.find("m") : Json());
        if (g.path.empty()) continue;
        st->index.emplace(g.key, st->groups.size());
        st->groups.push_back(std::move(g));
      }
    notes.push_back(std::move(st));
  }
  // K-699: all of them or, with one that cannot be right, none: undo then leaves such a plugin alone.
  follows_.clear();
  followSeq_ = 0;
  if (const Json* fs = j.find("follows"); fs && fs->is(Json::Type::Array)) {
    size_t bytes = 0;
    for (const Json& x : fs->array) {
      auto f = std::make_shared<Follow>();
      const double seq = x.num("s", 0);
      const Json *a = x.find("f"), *b = x.find("t");
      f->key = x.text("k");
      if (a && b) f->from = *a, f->to = *b;
      bytes += f->bytes();
      if (!(seq > static_cast<double>(followSeq_) && seq < 1e15) || f->key.empty() || !a || !b || !b->is(Json::Type::String) || bytes > 2 * followMaxBytes) {
        follows_.clear();
        break;
      }
      f->seq = followSeq_ = static_cast<uint64_t>(seq);
      follows_.push_back(std::move(f));
    }
  }
  for (const StepNotePtr& n : notes)
    if (auto* st = static_cast<CollabStep*>(n.get())) st->followed = std::min(st->followed, followSeq_);
  const size_t pos = std::min(static_cast<size_t>(std::max(0.0, j.num("position", 0))), labels.size());
  doc_.restoreHistory(labels, pos, std::move(notes));
  lastSerial_ = doc_.history().stateSerial();
  lastPush_ = doc_.pushCount();
  historySavedSerial_ = doc_.history().stateSerial();
  historySavedSize_ = doc_.history().size();
}

// ---------------------------------------------------------------- remote ----
SiteId Session::admin() const {
  const Json a = replica_.materialize({"meta", "admin"});
  return a.is(Json::Type::String) ? siteFromHex(a.str) : creator_;
}

std::vector<Member> Session::members() const {
  std::vector<Member> out;
  const Json m = replica_.materialize({"meta", "members"});
  if (!m.is(Json::Type::Object)) return out;
  for (const auto& [k, v] : m.object) {
    Member x;
    if (memberFrom(k, v, x)) out.push_back(std::move(x));
  }
  std::sort(out.begin(), out.end(), [](const Member& a, const Member& b) { return a.joinedMs != b.joinedMs ? a.joinedMs < b.joinedMs : a.site < b.site; });
  return out;
}

const Member* Session::member(SiteId s) const {
  static thread_local Member cache;
  const Json v = replica_.materialize({"meta", "members", siteHex(s)});
  if (!v.is(Json::Type::Object) || !memberFrom(siteHex(s), v, cache)) return nullptr;
  return &cache;
}

std::string Session::projectName() const {
  const Json n = replica_.materialize({"meta", "project", "name"});
  if (n.is(Json::Type::String))
    if (std::string c = cleanProjectName(n.str); !c.empty()) return c;
  // projects without a shared name (none was ever written): collab.json / the invite, then the file
  if (!cfg_.name.empty()) return cfg_.name;
  if (hasProjectExt(fileName_)) return stemOfProjectFile(fileName_);
  return "Project";
}

std::string Session::minAppVersion() const {
  const Json v = replica_.materialize({"meta", "versions"});
  update::Version best;
  std::string bestText;
  if (v.is(Json::Type::Object))
    for (const auto& [k, x] : v.object) {
      const update::Version pv = update::parseVersion(x.str);
      if (pv.valid && (!best.valid || update::compare(pv, best) > 0)) {
        best = pv;
        bestText = update::toString(pv);
      }
    }
  return bestText;
}

PeerView* Session::peer(SiteId s) {
  auto it = peers_.find(s);
  return it == peers_.end() ? nullptr : &it->second;
}

size_t Session::pendingBatches() const {
  size_t n = 0;
  for (const auto& [s, m] : pending_) n += m.size();
  return n;
}

bool Session::authorized(const Batch& b, std::string* why) const {
  crypto::Key key{};
  bool have = false;
  if (const Member* m = member(b.site)) {
    key = m->signPublic;
    have = true;
  } else if (b.site == creator_ && b.seq == 1) {
    key = creatorSign_;
    have = true;
  }
  if (!have) {
    if (why) *why = "unknown";
    return false;
  }
  if (!b.verify(key)) {
    if (why) *why = "signature";
    return false;
  }
  return true;
}

bool Session::heldByGesture(const Batch& b) const {
  if (!gesture_ || gestureObjects_.empty()) return false;
  for (const auto& op : b.ops)
    if (gestureObjects_.count(objectOf(op.path))) return true;
  return false;
}

bool Session::tryApply(const Batch& b, bool local) {
  const uint64_t have = vv_.count(b.site) ? vv_[b.site] : 0;
  if (b.seq != have + 1) return false;
  if (!vvCovers(vv_, b.deps, b.site)) return false;
  if (!local) {
    std::string why;
    if (!authorized(b, &why)) return false;
  }
  const SiteId adminNow = admin();
  const bool genesis = b.site == creator_ && b.seq == 1;
  hlc_.observe(b.lastT());
  // J-111e: a removed member's batches after the cut count no more (the batch
  // still advances the version vector, so later batches of others that depend
  // on it apply, and it is relayed like any other: it simply changes nothing)
  const bool counts = genesis || honoured(b);
  if (!counts) logging::info("collab", "batch " + std::to_string(b.seq) + " of removed member " + siteHex(b.site) + " dropped");
  for (const auto& op : b.ops) {
    if (!counts) break;
    if (op.path.empty()) continue;
    const std::string& top = op.path[0];
    if (top == "meta" && !genesis) {
      if (!metaAllowed(b, op, adminNow)) continue;
    } else if (top != "meta" && top != "song" && top != "flo") {
      continue;
    }
    Json was;  // K-141: what someone else's write replaces (see noteForeign)
    if (b.site != me_) {
      if (op.kind == OpKind::Set || op.kind == OpKind::Mov) {
        was = op.prev;
      } else {
        was.type = Json::Type::Bool;
        was.boolean = replica_.visible(op.path);
      }
    }
    replica_.apply(op, b.site);
    if (b.site != me_) noteForeign(op, b.site, was);
    if (top == "song") {
      remoteDirty_ = remoteDirty_ || !local;
      // what changed, for the incremental apply: elements of the five lists, a few scalars, else everything
      if (op.path.size() >= 3 && isList(op.path[1]) && !(op.path.size() == 3 && op.kind != OpKind::Set))
        dirty_.elems[op.path[1]].insert(op.path[2]);
      else if (op.path.size() == 2 && isScalar(op.path[1]) && op.kind == OpKind::Set)
        dirty_.scalars.insert(op.path[1]);
      else
        dirty_.full = true;
      if (!local) {
        const std::string obj = objectOf(op.path);
        if (!obj.empty()) {
          Path p = splitPath(obj);
          if (p.size() >= 3) flashes_.push_back(Flash{p[1] + "/" + p[2], b.site, now_});
        }
      }
    } else if (top == "flo") {
      floDirty_ = true;
      remoteDirty_ = remoteDirty_ || !local;
    } else {
      metaDirty_ = true;
      if (op.path.size() == 1 || (op.path.size() >= 2 && op.path[1].rfind("chat:", 0) == 0)) chatDirty_ = true;
    }
  }
  if (counts && b.site != me_ && !replaying_ && !genesis) {  // K-141: the history panel's greyed rows
    PeerEdit pe;
    pe.site = b.site;
    pe.name = b.name;
    pe.atMs = Hlc::msOf(b.lastT());
    pe.ops = b.ops.size();
    for (const auto& op : b.ops) {
      if (op.path.empty() || op.path[0] != "song" || isIdCounter(op.path)) continue;
      const std::string obj = objectOf(op.path);
      if (obj.empty() || std::find(pe.objects.begin(), pe.objects.end(), obj) != pe.objects.end()) continue;
      if (pe.objects.size() < 4) pe.objects.push_back(obj);
    }
    if (!pe.objects.empty()) {
      peerEdits_.push_back(std::move(pe));
      while (peerEdits_.size() > kPeerEditsKept) peerEdits_.pop_front();
    }
  }
  vv_[b.site] = b.seq;
  if (b.site == me_) mySeq_ = b.seq;
  std::string text = b.text();
  if (!replaying_) log_.append(text);
  batches_[b.site][b.seq] = std::move(text);
  opCount_ += b.ops.size();
  const size_t openBefore = conflicts_.openCount();
  if (counts) {
    honouredTop_[b.site] = std::max(honouredTop_[b.site], b.seq);
    conflicts_.onBatch(b, std::make_shared<const VersionVector>(b.deps));
  }
  if (metaDirty_) {
    refreshMembership();
    std::set<std::string> refs;
    const Json res = replica_.materialize({"meta", "resolutions"});
    if (res.is(Json::Type::Object))
      for (const auto& [k, r] : res.object)
        if (const Json* list = r.find("refs"); list && list->is(Json::Type::Array))
          for (const auto& x : list->array) refs.insert(x.str);
    conflicts_.setResolved(std::move(refs));
    metaDirty_ = false;
    updateReady();
    if (chatDirty_) {
      chatDirty_ = false;
      refreshChat(!replaying_ && !local && !genesis);
    }
  }
  if (!local && conflicts_.openCount() > openBefore && isAdmin()) reviewRequest_ = true;
  if (!local) {
    if (Hlc::msOf(b.lastT()) > wallNowMs() + 5000) peers_[b.site].clockApprox = true;
  }
  projectDirtyAt_ = projectDirtyAt_ < 0 ? now_ : projectDirtyAt_;
  return true;
}

void Session::updateReady() {
  if (ready_) return;
  if (replica_.visible({"song"}) && member(me_)) {
    ready_ = true;
    remoteDirty_ = true;
    // K-141 (C8): edits made before the project arrived were never shared and are replaced by it
    if (attached_ && !replaying_) {
      doc_.clearHistory();
      lastSerial_ = doc_.history().stateSerial();
      lastPush_ = doc_.pushCount();
    }
  }
}

void Session::drainPending() {
  if (pending_.empty()) return;
  // local changes are diffed against the replica as it was when they were
  // made: flush them before any remote op changes the replica
  if (!replaying_ && doc_.revision() != lastRev_) flushLocal();
  bool progress = true;
  while (progress) {
    progress = false;
    for (auto& [site, m] : pending_) {
      for (;;) {
        const uint64_t want = (vv_.count(site) ? vv_[site] : 0) + 1;
        // drop what we already have
        while (!m.empty() && m.begin()->first < want) m.erase(m.begin());
        auto it = m.find(want);
        if (it == m.end()) break;
        if (heldByGesture(it->second)) break;
        std::string why;
        if (!vvCovers(vv_, it->second.deps, site)) break;
        if (!authorized(it->second, &why)) {
          if (why == "signature") {
            logging::warning("collab", "dropped a batch with a bad signature from " + siteHex(site));
            m.erase(it);
          }
          break;
        }
        Batch b = std::move(it->second);
        m.erase(it);
        if (!tryApply(b, false)) break;
        progress = true;
        for (auto& [ps, pv] : peers_)
          if (pv.syncTotal > pv.syncDone && pv.connected) ++pv.syncDone;
        if (!replaying_) broadcastBatch(batches_[b.site][b.seq], b.site);
      }
    }
  }
  for (auto it = pending_.begin(); it != pending_.end();) it = it->second.empty() ? pending_.erase(it) : std::next(it);
}

void Session::broadcastBatch(const std::string& text, SiteId except) {
  if (!sendFn) return;
  // only to connected peers that do not have it yet (relay / store-and-forward)
  std::vector<SiteId> to;
  for (auto& [s, p] : peers_) {
    if (!p.connected || s == except) continue;
    const MemberState st = memberState(s);
    if (st == MemberState::Removed || st == MemberState::Left) continue;
    to.push_back(s);
  }
  if (to.empty()) return;
  Message m;
  m.head.object["m"] = Json::makeString("batches");
  Json list = Json::makeArray();
  list.array.push_back(Json::makeString(text));
  m.head.object["b"] = std::move(list);
  const std::string wire = m.encode();
  Batch b;
  const bool parsed = Batch::parse(text, b);
  for (SiteId s : to) {
    sendFn(s, kStreamControl, wire);
    // the link is reliable: count it as seen (their next version vector confirms it)
    if (parsed) {
      uint64_t& k = peers_[s].seen[b.site];
      if (k + 1 == b.seq) k = b.seq;
    }
  }
}

void Session::handleBatches(SiteId from, const Json& list) {
  if (!list.is(Json::Type::Array)) return;
  for (const auto& t : list.array) {
    if (!t.is(Json::Type::String)) continue;
    Batch b;
    if (!Batch::parse(t.str, b)) continue;
    const uint64_t have = vv_.count(b.site) ? vv_[b.site] : 0;
    if (b.seq <= have) continue;
    if (pending_[b.site].size() > 100000) continue;
    auto& pv = peers_[from];
    if (b.seq > (pv.seen.count(b.site) ? pv.seen[b.site] : 0)) pv.seen[b.site] = b.seq;
    pending_[b.site].emplace(b.seq, std::move(b));
  }
  drainPending();
}

bool Session::buildFullSong(Song& s, std::string* err) {
  Json song = replica_.materialize({"song"});
  if (!song.is(Json::Type::Object)) return false;
  refsToLocal(song);
  repairProjectJson(song);
  const standin::NoResolve keepPlugins;
  const NoRackLaneMigration sharedLanesOnly;  // (the lanes the shared document holds, the same on every computer)
  if (!songFromJson(song, s, err)) return false;
  keepSessionState(s, doc_.song());  // this computer's solo, arm, listen toggles ... stay as they are
  if (floDirty_) refreshFlOrigin();
  s.flOrigin = floCache_;
  s.collabChat = chatMessages_;
  const Member* m = member(me_);
  s.idSlot = m ? static_cast<uint32_t>(m->slot) : 0;
  s.idStride = kIdStride;
  s.nextId = std::max(s.nextId, doc_.song().nextId);  // keep ids we may already have handed out locally
  return true;
}

bool Session::applyIncremental() {
  if (dirty_.full || !shadowValid_ || floDirty_) return false;
  bool ok = true;
  Song& sh = shadow_;
  doc_.patchSong([&](Song& s) {
    for (const auto& k : dirty_.scalars) {
      const Json v = replica_.materialize({"song", k});
      if (!v.is(Json::Type::Number)) {
        ok = false;
        return;
      }
      if (k == "tempo") s.tempo = sh.tempo = std::clamp(v.number, 10.0, 522.0);
      if (k == "swing") s.swing = sh.swing = static_cast<float>(std::clamp(v.number, 0.0, 1.0));
      if (k == "masterPitch") s.masterPitch = sh.masterPitch = static_cast<float>(std::clamp(v.number, -12.0, 12.0));
    }
    for (const auto& [kind, ids] : dirty_.elems)
      for (const auto& id : ids) {
        Json j = replica_.materialize({"song", kind, id});
        if (!j.is(Json::Type::Object) || id.size() < 2 || id[0] != '#') {
          ok = false;
          return;
        }
        refsToLocal(j);
        const ObjectId oid = static_cast<ObjectId>(std::strtoul(id.c_str() + 1, nullptr, 10));
        auto place = [&](auto& list, auto& shadowList, auto&& build) {
          for (size_t i = 0; i < list.size(); ++i)
            if (list[i].id == oid) {
              auto e = list[i];
              e = {};
              e.id = oid;
              if (!build(e)) break;
              keepLocal(e, list[i]);
              list[i] = e;
              for (auto& x : shadowList)
                if (x.id == oid) x = e;
              return true;
            }
          return false;
        };
        bool done = false;
        if (kind == "channels") {
          done = place(s.channels, sh.channels, [&](Channel& c) {
            channelFromJson(j, c, s);
            std::vector<ObjectId> kids;  // the whole-project reader's layer / group checks
            for (ObjectId k : c.layer)
              if (k != c.id && s.channel(k) && std::find(kids.begin(), kids.end(), k) == kids.end()) kids.push_back(k);
            c.layer = std::move(kids);
            if (c.group >= static_cast<int>(s.channelGroups.size())) c.group = -1;
            return true;
          });
        } else if (kind == "patterns") {
          done = place(s.patterns, sh.patterns, [&](Pattern& p) { return patternFromJson(j, p, s); });
        } else if (kind == "playlist") {
          done = place(s.playlist, sh.playlist, [&](Clip& c) { return clipFromJson(j, c, s) == 0; });
        } else if (kind == "mixer") {
          done = place(s.mixer, sh.mixer, [&](MixerTrack& m) {
            mixerTrackFromJson(j, m);
            // sends: existing targets, no cycles (checked against the open song)
            std::vector<Send> keep;
            const int idx = s.mixerIndex(oid);
            if (idx < 0) return false;
            const std::vector<Send> saved = s.mixer[static_cast<size_t>(idx)].sends;
            s.mixer[static_cast<size_t>(idx)].sends.clear();
            for (const auto& sd : m.sends)
              if (sd.to != oid && s.mixerTrack(sd.to) && canRoute(s, oid, sd.to)) {
                keep.push_back(sd);
                s.mixer[static_cast<size_t>(idx)].sends.push_back(sd);
              }
            s.mixer[static_cast<size_t>(idx)].sends = saved;
            m.sends = std::move(keep);
            return true;
          });
        } else if (kind == "automations") {
          done = place(s.automations, sh.automations, [&](AutomationClip& a) {
            automationClipFromJson(j, a);
            return true;
          });
        }
        if (!done) {
          ok = false;
          return;
        }
      }
  });
  return ok;
}

void Session::materialize() {
  if (previewing_ || !ready_) return;
  if (doc_.revision() != lastRev_) flushLocal();
  const auto t0 = std::chrono::steady_clock::now();
  const std::vector<std::string> shapeBefore = trackShape(doc_.song());  // K-314 B-06
  if (applyIncremental()) {
    ++incApplies_;
    if (verifyAt_ < 0) verifyAt_ = now_ + 1.0;  // a whole-project check once things are quiet
  } else {
    ++fullApplies_;
    Song s;
    std::string err;
    if (!buildFullSong(s, &err)) {
      logging::error("collab", "merged project does not load: " + err);
      remoteDirty_ = false;
      dirty_ = Dirty();
      return;
    }
    floShadow_ = s.flOrigin;
    shadow_ = withoutOrigin(s);
    shadowValid_ = true;
    doc_.replaceSong(std::move(s));
    verifyAt_ = -1;
  }
  dirty_ = Dirty();
  lastRev_ = doc_.revision();
  remoteDirty_ = false;
  lastApplyMs_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  if (!flashes_.empty() && onRemoteChange) onRemoteChange(flashes_);
  flashes_.clear();
  lastFileScan_ = -1;  // look for new files now
  localShadow_ = sessionValues(doc_.song());  // objects that came or went
  // Checkpoint 58 (N57-01): a collaborator (or a version without kept sends) moved a track's output off
  // the return its kept send waits for: the send goes back. After lastRev_, so the next flush shares it
  // (every peer makes the same change from the same merged song, so they agree).
  if (!doc_.song().keptSends.empty() && trackmodes::keptSendsStale(doc_.song())) {
    doc_.patchSong([](Song& s) { trackmodes::restoreKeptSends(s); });
  }
  // K-314 B-06: tracks came, went or moved (a collaborator's edit, an undo or redo here): the tracks named
  // by their place ("3 Audio", "19 A1") take their numbers again, as after a move in any layout, so two
  // never show the same number. Every peer makes the same change from the same merged song.
  if (trackShape(doc_.song()) != shapeBefore && trackmodes::trackNumbersStale(doc_.song())) {
    doc_.patchSong([](Song& s) { trackmodes::renumberTrackNames(s); });
  }
}

void Session::verifyNow() {
  verifyAt_ = -1;
  if (!ready_ || previewing_) return;
  if (doc_.revision() != lastRev_) flushLocal();
  Song s;
  if (!buildFullSong(s)) return;
  Song cur = doc_.song();
  s.nextId = cur.nextId;
  if (s == cur) return;
  // the element-by-element apply differed from the whole project (references
  // changed meanwhile): the whole project wins, like on every other peer
  logging::info("collab", "incremental apply corrected by a whole-project check");
  ++corrections_;
  floShadow_ = s.flOrigin;
  shadow_ = withoutOrigin(s);
  doc_.replaceSong(std::move(s));
  lastRev_ = doc_.revision();
}

// ------------------------------------------------------------- messages ----
void Session::send(SiteId to, int stream, const Message& m) {
  if (sendFn) sendFn(to, stream, m.encode());
}

void Session::sendHello(SiteId to) {
  Message m;
  m.head.object["m"] = Json::makeString("hello");
  m.head.object["vv"] = vvToJson(vv_);
  m.head.object["ready"] = Json::makeNumber(ready_ ? 1 : 0);
  m.head.object["profile"] = profileWire(cfg_.profile);
  m.head.object["project"] = Json::makeString(projectId_);
  send(to, kStreamControl, m);
}

void Session::peerUp(SiteId peer) {
  if (stopped_) return;
  const MemberState st = memberState(peer);
  if (st == MemberState::Removed || st == MemberState::Left) return;  // never synced with again
  auto& p = peers_[peer];
  p.site = peer;
  p.connected = true;
  sendHello(peer);
  sendPlugins(peer);  // k078-collabplug
  if (onPeerConnected) onPeerConnected(peer);
}

void Session::peerDown(SiteId peer) {
  auto it = peers_.find(peer);
  if (it == peers_.end()) return;
  it->second.connected = false;
  it->second.presenceAt = -1;
  outgoing_.erase(std::remove_if(outgoing_.begin(), outgoing_.end(), [&](const Outgoing& o) { return o.to == peer; }), outgoing_.end());
  for (auto& [n, inc] : incoming_)
    if (inc.from == peer) inc.askedAt = -1;
}

void Session::setRtt(SiteId peer, double ms) { peers_[peer].rttMs = ms; }

int Session::admitMember(const Member& in) {
  if (openRemoval(in.site)) return -1;  // removed: only an admin's re-invite brings them back (readmit)
  if (const Member* have = member(in.site)) {
    const int slot = have->slot;
    if (left_.count(in.site)) {  // they left and are invited again: a member again
      Op op;
      op.kind = OpKind::Del;
      op.t = hlc_.tick();
      op.path = {"meta", "left:" + siteHex(in.site)};
      makeLocalBatch({op}, false, false);
    }
    return slot;
  }
  std::set<int> used;
  for (const auto& m : members()) used.insert(m.slot);
  int slot = 1;
  while (used.count(slot) && slot < static_cast<int>(kIdStride) - 1) ++slot;
  Member m = in;
  m.slot = slot;
  m.by = me_;
  m.joinedMs = wallNowMs();
  Op op;
  op.kind = OpKind::Ins;
  op.t = hlc_.tick();
  op.path = {"meta", "members", siteHex(m.site)};
  op.value = memberJson(m);
  makeLocalBatch({op}, false, false);
  return slot;
}

void Session::sendMissing(SiteId to, const VersionVector& theirs) {
  std::vector<std::pair<uint64_t, const std::string*>> list;
  bool gap = false;
  for (const auto& [site, m] : batches_) {
    const uint64_t has = theirs.count(site) ? theirs.at(site) : 0;
    const uint64_t mine = vv_.count(site) ? vv_.at(site) : 0;
    if (mine <= has) continue;
    if (m.empty() || m.begin()->first > has + 1) gap = true;  // compacted away: they need the snapshot
    for (auto it = m.upper_bound(has); it != m.end(); ++it) list.emplace_back(0, &it->second);
    // reliable link: counted as seen (their next version vector confirms it)
    if (!m.empty() && m.rbegin()->first > has && m.begin()->first <= has + 1) peers_[to].seen[site] = m.rbegin()->first;
  }
  for (const auto& [site, q] : vv_) {
    const uint64_t has = theirs.count(site) ? theirs.at(site) : 0;
    if (q > has && !batches_.count(site)) gap = true;
  }
  if (gap) {
    sendSnapshot(to);
    return;
  }
  if (list.empty()) return;
  Message begin;
  begin.head.object["m"] = Json::makeString("sync");
  begin.head.object["count"] = Json::makeNumber(static_cast<double>(list.size()));
  send(to, kStreamControl, begin);
  // in chunks of about 256 KB
  Message m;
  size_t bytes = 0;
  auto flush = [&] {
    if (!m.head.find("b")) return;
    send(to, kStreamBulk, m);
    m = Message();
    bytes = 0;
  };
  for (const auto& [k, text] : list) {
    if (!m.head.find("b")) {
      m.head.object["m"] = Json::makeString("batches");
      m.head.object["b"] = Json::makeArray();
    }
    m.head.object["b"].array.push_back(Json::makeString(*text));
    bytes += text->size();
    if (bytes > 256 * 1024) flush();
  }
  flush();
}

Json Session::snapshotJson() const {
  Json s = Json::makeObject();
  s.object["format"] = Json::makeString("gridline-collab-snapshot");
  s.object["project"] = Json::makeString(projectId_);
  s.object["replica"] = replica_.toJson();
  s.object["vv"] = vvToJson(vv_);
  s.object["conflicts"] = conflicts_.toJson();
  s.object["hlc"] = Json::makeString(siteHex(hlc_.last()));
  Json known = Json::makeObject();
  for (const auto& [site, p] : peers_) known.object[siteHex(site)] = vvToJson(p.known);
  s.object["known"] = std::move(known);
  Json hon = Json::makeObject();
  for (const auto& [site, q] : honouredTop_) hon.object[siteHex(site)] = Json::makeNumber(static_cast<double>(q));
  s.object["honoured"] = std::move(hon);
  return s;
}

void Session::sendSnapshot(SiteId to) {
  if (tainted_ || rebuildPending_) return;  // ours still holds edits a removal cut off: someone else sends it
  Message m;
  m.head.object["m"] = Json::makeString("snap");
  m.bin = jsonCompact(snapshotJson());
  send(to, kStreamBulk, m);
  peers_[to].seen = vv_;  // reliable link: everything we have is on its way
}

void Session::applySnapshot(const Message& m) {
  Json s;
  if (!jsonParse(m.bin, s) || s.text("project") != projectId_) return;
  const VersionVector theirs = vvFromJson(s.find("vv") ? *s.find("vv") : Json());
  // nothing new (a clean snapshot replaces ours while it holds edits a removal cut off)
  bool cleans = false;
  if (tainted_ && m.head.num("clean", 0) != 0) {
    cleans = true;
    const Json hon = s.find("honoured") ? *s.find("honoured") : Json();
    for (const auto& [site, upTo] : rebuildFor_)
      if (static_cast<uint64_t>(hon.num(siteHex(site), 0)) > upTo) cleans = false;
  }
  if (vvCovers(vv_, theirs) && !cleans) return;
  if (doc_.revision() != lastRev_) flushLocal();
  // our own batches that the snapshot does not include are re-applied on top
  std::vector<Batch> mine;
  for (const auto& [site, m2] : batches_)
    for (const auto& [seq, text] : m2) {
      const uint64_t has = theirs.count(site) ? theirs.at(site) : 0;
      if (seq > has) {
        Batch b;
        if (Batch::parse(text, b)) mine.push_back(std::move(b));
      }
    }
  if (!s.find("replica") || !replica_.fromJson(*s.find("replica"))) return;
  vv_ = theirs;
  honouredTop_.clear();
  if (const Json* h = s.find("honoured"); h && h->is(Json::Type::Object))
    for (const auto& [site, q] : h->object) honouredTop_[siteFromHex(site)] = static_cast<uint64_t>(q.number);
  if (cleans) {
    tainted_ = false;
    rebuildFor_.clear();
    ++rebuilds_;
  }
  refreshMembership();  // their removals decide what of ours still counts
  refreshChat(false);
  if (const Json* c = s.find("conflicts")) conflicts_.fromJson(*c);
  hlc_.observe(siteFromHex(s.text("hlc")));
  // the log restarts from this snapshot
  std::vector<std::string> keep;
  for (const auto& b : mine) keep.push_back(b.text());
  batches_.clear();
  log_.compact(snapshotJson(), {});
  for (auto& b : mine) pending_[b.site][b.seq] = std::move(b);
  mySeq_ = std::max(mySeq_, vv_.count(me_) ? vv_[me_] : 0);
  metaDirty_ = true;
  floDirty_ = true;
  remoteDirty_ = true;
  dirty_.full = true;
  {
    std::set<std::string> refs;
    const Json res = replica_.materialize({"meta", "resolutions"});
    if (res.is(Json::Type::Object))
      for (const auto& [k, r] : res.object)
        if (const Json* list = r.find("refs"); list && list->is(Json::Type::Array))
          for (const auto& x : list->array) refs.insert(x.str);
    conflicts_.setResolved(std::move(refs));
  }
  updateReady();
  drainPending();
  if (conflicts_.openCount() > 0 && isAdmin()) reviewRequest_ = true;
}

void Session::receive(SiteId from, int stream, const std::string& wire) {
  (void)stream;
  if (stopped_) return;
  const MemberState fromState = memberState(from);
  if (fromState == MemberState::Removed || fromState == MemberState::Left) return;  // J-111e: not synced with any more
  Message m;
  if (!Message::decode(wire, m)) return;
  const std::string type = m.type();
  auto& pv = peers_[from];
  pv.site = from;
  pv.lastSyncMs = wallNowMs();
  lastContact_ = pv.lastSyncMs;
  if (type == "hello") {
    if (m.head.text("project") != projectId_) return;
    pv.known = vvFromJson(m.head.find("vv") ? *m.head.find("vv") : Json());
    for (const auto& [k, q] : pv.known) pv.seen[k] = std::max(pv.seen[k], q);
    if (const Json* p = m.head.find("profile")) profileFromWire(*p, pv.profile);
    if (const Member* mem = member(from)) pv.fingerprint = mem->fingerprint();
    pv.avatarAskedAt = -1;
    askAvatar(from, pv);  // J-111g: their picture, by the hash the profile names
    sendMissing(from, pv.known);
    // they may have what we lack: ask by sending ours (hello is symmetric)
  } else if (type == "plugs") {  // k078-collabplug: which of the project's installed plugins they have
    pv.plugins.clear();
    if (const Json* h = m.head.find("have"); h && h->is(Json::Type::Object))
      for (const auto& [t, v] : h->object)
        if (isHostedType(t)) pv.plugins[t] = {true, v.is(Json::Type::String) ? v.str : std::string()};
    if (const Json* miss = m.head.find("miss"); miss && miss->is(Json::Type::Array))
      for (const auto& t : miss->array)
        if (t.is(Json::Type::String) && isHostedType(t.str)) pv.plugins[t.str] = {false, std::string()};
    pv.pluginsKnown = true;
  } else if (type == "batches") {
    if (const Json* b = m.head.find("b")) handleBatches(from, *b);
  } else if (type == "sync") {
    pv.syncTotal = static_cast<size_t>(m.head.num("count", 0));
    pv.syncDone = 0;
  } else if (type == "snap") {
    applySnapshot(m);
  } else if (type == "snapreq") {
    // a collaborator's replica holds edits a removal cut off: ours is clean if we know those removals
    bool ok = !tainted_ && !rebuildPending_;
    if (const Json* need = m.head.find("need"); ok && need && need->is(Json::Type::Object))
      for (const auto& [site, upTo] : need->object) {
        bool have = false;
        auto it = windows_.find(siteFromHex(site));
        if (it != windows_.end())
          for (const auto& w : it->second) have = have || w.upTo == static_cast<uint64_t>(upTo.number);
        ok = ok && have;
      }
    if (ok) {
      Message r;
      r.head.object["m"] = Json::makeString("snap");
      r.head.object["clean"] = Json::makeNumber(1);
      r.bin = jsonCompact(snapshotJson());
      send(from, kStreamBulk, r);
    }
  } else if (type == "vv") {
    pv.known = vvFromJson(m.head.find("vv") ? *m.head.find("vv") : Json());
    for (const auto& [k, q] : pv.known) pv.seen[k] = std::max(pv.seen[k], q);
  } else if (type == "pres") {
    Presence p;
    p.window = m.head.text("w");
    p.x = static_cast<float>(m.head.num("x", 0));
    p.y = static_cast<float>(m.head.num("y", 0));
    auto u32 = [&](const char* k) {
      const double v = m.head.num(k, 0);
      return v >= 0 && v < 4294967296.0 ? static_cast<uint32_t>(v) : 0u;
    };
    p.kind = static_cast<int>(u32("k") & 0xFF);
    p.a = u32("a");
    p.b = u32("b");
    p.cx = static_cast<float>(m.head.num("cx", 0));
    p.cy = static_cast<float>(m.head.num("cy", 0));
    p.plugin = u32("po");
    if (p.plugin) {
      const double ps = m.head.num("ps", -1);
      p.pluginSlot = ps >= 0 && ps < 64 ? static_cast<int>(ps) : -1;
    }
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.cx) || !std::isfinite(p.cy)) p = Presence();
    p.playing = m.head.num("pl", 0) != 0;
    p.songTick = m.head.num("st", 0);
    p.targetKind = static_cast<int>(u32("tk") & 0xFF);  // K-112 (older peers send none)
    if (p.targetKind) {
      p.targetId = u32("ti");
      p.targetSub = u32("ts");
    }
    p.editPattern = u32("ep");  // K-106: the edit cursor (older peers send none)
    if (p.editPattern) {
      auto tick = [&](const char* k) {
        const double v = m.head.num(k, 0);
        return std::isfinite(v) ? std::clamp(v, 0.0, 1e12) : 0.0;
      };
      p.editChannel = u32("ec");
      p.editTick = tick("et");
      p.selChannel0 = u32("c0");
      p.selChannel1 = u32("c1");
      p.selTick0 = tick("t0");
      p.selTick1 = tick("t1");
    }
    p.busyKind = u32("bk") & 0xFF;  // K-254: a render to audio in progress (older peers send none)
    if (p.busyKind) p.busyId = u32("bi");
    p.scribeObj = u32("so");  // K-84 phase 6: the Scribe editor's selection (older peers send none)
    if (p.scribeObj) p.scribeSel = m.head.text("ss").substr(0, 1024);
    pv.presence = p;
    pv.presenceAt = now_;
  } else if (type == "prof") {
    if (const Json* p = m.head.find("profile")) {
      Profile np;
      if (profileFromWire(*p, np)) {
        pv.profile = np;
        if (!np.avatar.empty()) avatars_[np.avatarHash()] = np.avatar;
        pv.avatarAskedAt = -1;
        askAvatar(from, pv);  // J-111g: a new picture: fetch it now
      }
    }
  } else if (type == "avreq") {
    if (m.head.text("h") == cfg_.profile.avatarHash() && !cfg_.profile.avatar.empty()) {
      Message r;
      r.head.object["m"] = Json::makeString("av");
      r.head.object["h"] = Json::makeString(cfg_.profile.avatarHash());
      r.bin = cfg_.profile.avatar;
      send(from, kStreamBulk, r);
    }
  } else if (type == "av") {
    if (m.bin.size() <= kMaxAvatarBytes) {
      Profile tmp;
      tmp.avatar = m.bin;
      if (tmp.avatarHash() == m.head.text("h")) {
        avatars_[tmp.avatarHash()] = m.bin;
        if (pv.profile.avatar.empty() && pv.profile.avatarRef == tmp.avatarHash()) pv.profile.avatar = m.bin;  // J-111g
      }
    }
  } else if (type == "fwant") {
    onFileWant(from, m);
  } else if (type == "fdata") {
    onFileData(from, m);
  } else if (type == "fnone") {
    auto it = incoming_.find(m.head.text("f"));
    if (it != incoming_.end() && it->second.from == from) it->second.askedAt = now_ - 9.0;  // ask someone else soon
  } else if (type == "notice") {
    if (const Json* n = m.head.find("n")) learnNotice(*n);
  } else if (type == "bye") {
    pv.connected = false;
    if (m.head.num("stop", 0) != 0 && from == creator_ && onNotice)
      onNotice(i18n::tr("The project owner stopped sharing this project. Your copy stays on this computer."), false);
  }
}

void Session::setProfile(const Profile& p) {
  cfg_.profile = p;
  Message m;
  m.head.object["m"] = Json::makeString("prof");
  m.head.object["profile"] = profileWire(p);
  for (auto& [s, pv] : peers_)
    if (pv.connected) send(s, kStreamControl, m);
}

// J-111g: profile messages name the picture by its hash; the bytes (up to 64 KB,
// more than one datagram) come on the reliable bulk stream when asked for. Until
// J-111g nobody asked, so collaborators' pictures never arrived. Asked when a
// profile names a picture not here, again every few seconds until it arrives.
void Session::askAvatar(SiteId to, PeerView& pv) {
  if (!pv.profile.avatar.empty() || pv.profile.avatarRef.empty()) return;  // here already (or no picture)
  const std::string& h = pv.profile.avatarRef;
  if (h.empty() || !pv.connected) return;
  if (const auto it = avatars_.find(h); it != avatars_.end()) {
    if (pv.profile.avatar.empty()) pv.profile.avatar = it->second;
    return;
  }
  if (pv.avatarAskedAt >= 0 && now_ - pv.avatarAskedAt < kAvatarRetrySec) return;
  pv.avatarAskedAt = now_;
  Message r;
  r.head.object["m"] = Json::makeString("avreq");
  r.head.object["h"] = Json::makeString(h);
  send(to, kStreamControl, r);
}

void Session::addAvatar(const std::string& bytes) {
  if (bytes.empty() || bytes.size() > kMaxAvatarBytes) return;
  Profile tmp;
  tmp.avatar = bytes;
  avatars_[tmp.avatarHash()] = bytes;
}

std::string Session::avatarFor(const std::string& hash) const {
  if (hash.empty()) return {};
  if (hash == cfg_.profile.avatarHash()) return cfg_.profile.avatar;
  auto it = avatars_.find(hash);
  return it == avatars_.end() ? std::string() : it->second;
}

void Session::sendPresence(double now) {
  if (now - lastPresence_ < kPresenceSec) return;
  if (localPresence_ == sentPresence_) return;
  lastPresence_ = now;
  sentPresence_ = localPresence_;
  Message m;
  m.head.object["m"] = Json::makeString("pres");
  m.head.object["w"] = Json::makeString(localPresence_.window);
  m.head.object["x"] = Json::makeNumber(localPresence_.x);
  m.head.object["y"] = Json::makeNumber(localPresence_.y);
  if (localPresence_.kind) {  // J-111d: the anchor (older peers read x, y only)
    m.head.object["k"] = Json::makeNumber(localPresence_.kind);
    m.head.object["a"] = Json::makeNumber(localPresence_.a);
    m.head.object["b"] = Json::makeNumber(localPresence_.b);
    m.head.object["cx"] = Json::makeNumber(localPresence_.cx);
    m.head.object["cy"] = Json::makeNumber(localPresence_.cy);
  }
  if (localPresence_.plugin) {  // J-111g: in a plugin editor (older peers ignore it)
    m.head.object["po"] = Json::makeNumber(localPresence_.plugin);
    m.head.object["ps"] = Json::makeNumber(localPresence_.pluginSlot);
  }
  if (localPresence_.playing) m.head.object["pl"] = Json::makeNumber(1);
  if (localPresence_.targetKind) {  // K-112: the object, by (kind, id) (older peers ignore it)
    m.head.object["tk"] = Json::makeNumber(localPresence_.targetKind);
    m.head.object["ti"] = Json::makeNumber(localPresence_.targetId);
    if (localPresence_.targetSub) m.head.object["ts"] = Json::makeNumber(localPresence_.targetSub);
  }
  if (localPresence_.editPattern) {  // K-106: the edit cursor and selection (older peers ignore them)
    m.head.object["ep"] = Json::makeNumber(localPresence_.editPattern);
    m.head.object["ec"] = Json::makeNumber(localPresence_.editChannel);
    m.head.object["et"] = Json::makeNumber(localPresence_.editTick);
    if (localPresence_.selTick1 > localPresence_.selTick0) {
      m.head.object["c0"] = Json::makeNumber(localPresence_.selChannel0);
      m.head.object["c1"] = Json::makeNumber(localPresence_.selChannel1);
      m.head.object["t0"] = Json::makeNumber(localPresence_.selTick0);
      m.head.object["t1"] = Json::makeNumber(localPresence_.selTick1);
    }
  }
  m.head.object["st"] = Json::makeNumber(localPresence_.songTick);
  if (localPresence_.busyKind) {  // K-254: rendering to audio (older peers ignore it)
    m.head.object["bk"] = Json::makeNumber(localPresence_.busyKind);
    m.head.object["bi"] = Json::makeNumber(localPresence_.busyId);
  }
  if (localPresence_.scribeObj) {  // K-84 phase 6: the Scribe editor's selection (older peers ignore it)
    m.head.object["so"] = Json::makeNumber(localPresence_.scribeObj);
    m.head.object["ss"] = Json::makeString(localPresence_.scribeSel);
  }
  for (auto& [s, pv] : peers_)
    if (pv.connected) send(s, kStreamUnreliable, m);
}

// ---------------------------------------------------------------- frame ----
void Session::frame(double now) {
  now_ = now;
  if (disk_) takeDiskResults();  // FRZ-1118 (0.7.8)
  if (exitPending_) finishExit();
  if (stopped_) return;
  const bool gestureEnded = wasGesture_ && !gesture_;
  if (doc_.revision() != lastRev_) {
    const bool due = doc_.pushCount() != lastPush_ || lastFlush_ < 0 || now - lastFlush_ >= kGestureFlushSec || gestureEnded ||
                     !gesture_;
    if (due) flushLocal();
  } else if (!unfiledOps_.empty() && doc_.groupDepth() == 0) {
    flushLocal();  // c080-clips-rdel: the group ended (its step is made, the song unchanged): file what it sent
  }
  if (gestureEnded) gestureObjects_.clear();
  wasGesture_ = gesture_;
  drainPending();
  if (breakMerge_) {  // K-141 (C2)
    breakMerge_ = false;
    doc_.endGesture();
  }
  if (exitPending_) {
    finishExit();
    return;
  }
  if (rebuildPending_) rebuild();
  if (tainted_ && (snapAskedAt_ < 0 || now - snapAskedAt_ >= 5.0)) requestCleanSnapshot();
  if (lastPluginCheck_ < 0 || now - lastPluginCheck_ >= kPluginCheckSec) checkPlugins();  // k078-collabplug
  if (remoteDirty_) materialize();
  if (lastContact_ && (contactSavedAt_ < 0 || now - contactSavedAt_ >= 60.0)) {
    contactSavedAt_ = now;
    Json c = Json::makeObject();
    c.object["last"] = Json::makeNumber(static_cast<double>(lastContact_));
    const std::string path = (fs::path(cfg_.folder) / kDir / "contact.json").string(), text = jsonCompact(c);
    onDisk([path, text] { writeFileDurable(path, text); });
  }
  checkName();  // a rename (live, caught up, from a snapshot, an undo, a review choice)
  if (verifyAt_ >= 0 && now >= verifyAt_ && !gesture_ && pending_.empty()) verifyNow();
  // files
  if (lastFileScan_ < 0 || now - lastFileScan_ >= 1.0) {
    lastFileScan_ = now;
    scanFiles();
  }
  requestFiles();
  pumpFileSends();
  sendPresence(now);
  for (auto& [site, pv] : peers_) {
    // Their hello can come before their member record (a joiner catching up): who they are (the
    // key their picture is kept under on this computer) is learnt once the record is here.
    if (pv.fingerprint.empty())
      if (const Member* mem = member(site)) pv.fingerprint = mem->fingerprint();
    askAvatar(site, pv);  // J-111g: pictures still missing
  }
  // version vectors: stability (compaction, conflict index) and "unseen" counts
  if (now - lastVvSend_ >= 5.0) {
    lastVvSend_ = now;
    Message m;
    m.head.object["m"] = Json::makeString("vv");
    m.head.object["vv"] = vvToJson(vv_);
    for (auto& [s, pv] : peers_)
      if (pv.connected) send(s, kStreamControl, m);
    conflicts_.prune([this](SiteId site, uint64_t seq) { return isStable(Batch{site, seq, {}, {}, {}, {}}); });
  }
  for (auto& [s, pv] : peers_) {
    size_t unseen = 0;
    if (const auto it = batches_.find(me_); it != batches_.end()) {
      const uint64_t has = pv.seen.count(me_) ? pv.seen[me_] : 0;
      unseen = static_cast<size_t>(std::distance(it->second.upper_bound(has), it->second.end()));
    }
    pv.unseen = unseen;
    // caught up: counted, or (batches that came live before the count) we hold all they reported
    bool haveAll = pending_.empty();
    for (const auto& [site, q] : pv.known)
      if (haveAll && (vv_.count(site) ? vv_.at(site) : 0) < q) haveAll = false;
    if (pv.connected && pv.syncTotal && (pv.syncDone >= pv.syncTotal || haveAll)) pv.syncTotal = pv.syncDone = 0;
  }
  if (cfg_.durable && now - lastLogSync_ >= kLogSyncSec) {
    lastLogSync_ = now;
    log_.sync();
  }
  if (projectDirtyAt_ >= 0 && now - projectDirtyAt_ >= kProjectWriteSec) writeProjectFile();
  if (marksDirty_ && (lastMarks_ < 0 || now - lastMarks_ >= 0.25)) {
    marksDirty_ = false;
    lastMarks_ = now;
    refreshStepMarks();
  }
  if (lastForeignPrune_ < 0 || now - lastForeignPrune_ >= 10.0) {
    lastForeignPrune_ = now;
    pruneForeign();
    writeHistory();  // K-141 (D9): your own history survives closing the project
  }
  maybeCompact();
}

bool Session::isStable(const Batch& b) const {
  // removed and departed members are not waited for (their queues are purged)
  for (const auto& m : activeMembers()) {
    if (m.site == me_) continue;
    auto it = peers_.find(m.site);
    if (it == peers_.end()) return false;
    const VersionVector& k = it->second.known;
    const uint64_t seen = k.count(b.site) ? k.at(b.site) : 0;
    if (seen < b.seq) return false;
    const uint64_t theirOwn = k.count(m.site) ? k.at(m.site) : 0;
    const uint64_t mine = vv_.count(m.site) ? vv_.at(m.site) : 0;
    if (mine < theirOwn) return false;
  }
  return true;
}

void Session::maybeCompact() {
  static thread_local double last = -1;
  if (last >= 0 && now_ - last < 10.0 && now_ >= last) return;
  last = now_;
  if (log_.bytes() > kCompactBytes || log_.records() > kCompactRecords) compactNow();
}

bool Session::compactNow(std::string* err) {
  std::vector<std::string> keep;
  for (auto& [site, m] : batches_)
    for (auto it = m.begin(); it != m.end();) {
      if (isStable(Batch{site, it->first, {}, {}, {}, {}})) {
        it = m.erase(it);
      } else {
        keep.push_back(it->second);
        ++it;
      }
    }
  // tombstones: only when everyone is fully in sync, and older than a day
  bool allSynced = true;
  for (const auto& mem : activeMembers())
    if (mem.site != me_) {
      auto it = peers_.find(mem.site);
      if (it == peers_.end() || !vvCovers(it->second.known, vv_)) allSynced = false;
    }
  if (allSynced) replica_.collectTombstones(Stamp{Hlc::fromMs(wallNowMs() - 24ull * 3600 * 1000), 0});
  return log_.compact(snapshotJson(), keep, err);
}

void Session::writeProjectFile() {
  projectDirtyAt_ = -1;
  if (!ready_) return;
  Song copy = doc_.song();
  copy.idSlot = 0;
  copy.idStride = 1;
  const std::string base = fs::path(cfg_.folder).lexically_normal().generic_string() + "/";
  forEachRef(copy, [&](std::string& p, bool) {
    const std::string g = fs::path(p).lexically_normal().generic_string();
    if (g.rfind(base, 0) == 0) p = g.substr(base.size());
  });
  nameAway(copy);
  const std::string text = projectToText(copy);
  if (disk_) {  // FRZ-1118 (0.7.8): the disk thread renames, writes and updates collab.json, in that order
    postFileWrite(&text);
    return;
  }
  syncFileName();  // first the file gets its name, then the content
  std::string err;
  if (writeFileAtomic(projectFile(), text, &err))
    writeFileDurable((fs::path(cfg_.folder) / kDir / "written.txt").string(), update::sha256Hex(text));
  writeCollabJson();
}

void Session::writeCollabJson() {
  // collab.json keeps the highest version that ever wrote here, the name (for lists of projects
  // that are not open) and which file in the folder is the project
  if (disk_) {
    postFileWrite(nullptr);
    return;
  }
  Json cj;
  if (!jsonParse(readCollabFileText(cfg_.folder), cj) || !cj.is(Json::Type::Object)) return;
  std::string minV = minAppVersion();
  const update::Version cur = update::parseVersion(cfg_.appVersion), have = update::parseVersion(cj.text("minAppVersion"));
  if (cur.valid && (!have.valid || update::compare(cur, have) > 0)) minV = update::toString(cur);
  else if (have.valid) minV = update::toString(have);
  const std::string name = ready_ ? projectName() : cj.text("name");
  if (cj.text("minAppVersion") != minV || cj.text("name") != name || cj.text("file") != fileName_) {
    cj.object["minAppVersion"] = Json::makeString(minV);
    cj.object["name"] = Json::makeString(name);
    cj.object["file"] = Json::makeString(fileName_);
    writeFileDurable((fs::path(cfg_.folder) / kDir / "collab.json").string(), jsonStringify(cj, 2));
  }
}

void Session::syncFileName() {
  if (!ready_ || stopped_) return;
  if (disk_) {
    postFileWrite(nullptr);
    return;
  }
  if (fileRetryAt_ >= 0 && now_ < fileRetryAt_) return;
  std::string err;
  const std::string got = renameProjectFileIn(cfg_.folder, fileName_, projectFileStem(projectName()), &err);
  if (!err.empty()) {
    if (fileRetryAt_ < 0) logging::warning("collab", "cannot rename the project file " + fileName_ + ": " + err);
    fileRetryAt_ = now_ + 30;  // tried again later (it may be open in another program)
  } else {
    fileRetryAt_ = -1;
  }
  if (got == fileName_) return;
  logging::info("collab", "project file renamed: " + fileName_ + " -> " + got);
  fileName_ = got;
  writeCollabJson();
}

void Session::checkName() {
  if (replaying_) return;
  const std::string n = projectName();
  if (n == shownName_ && nameReady_ == ready_) return;
  const std::string before = shownName_;
  // a join's first sync brings the name the project already had: not a rename
  const bool announce = nameReady_ && ready_ && n != before;
  shownName_ = n;
  nameReady_ = ready_;
  if (!ready_ || stopped_) return;
  syncFileName();
  writeCollabJson();
  if (announce && onRenamed) {
    const Node* node = replica_.find({"meta", "project", "name"});
    onRenamed(before, n, node ? node->valS.site : 0);
  }
}

bool Session::rename(const std::string& raw, std::string* err) {
  if (stopped_) {
    if (err) *err = i18n::tr("This project no longer syncs, so it can't be renamed for everyone.");
    return false;
  }
  if (!ready_) {
    if (err) *err = i18n::tr("The project hasn't arrived yet.");
    return false;
  }
  const std::string name = cleanProjectName(raw);
  if (name.empty()) {
    if (err) *err = i18n::tr("A project needs a name.");
    return false;
  }
  const Json cur = replica_.materialize({"meta", "project", "name"});
  if (cur.is(Json::Type::String) && cur.str == name) return true;  // the same name: nothing to send
  if (previewing_) endPreview();
  flushLocal();  // what was changed before is its own step
  // a history step of its own: undo / redo write the name back (another last-writer-wins write,
  // which leaves a newer rename by someone else alone, like every other undo)
  doc_.recordMark("Rename project");
  flushLocal();
  Op op;
  op.kind = OpKind::Set;
  op.t = hlc_.tick();
  op.path = {"meta", "project", "name"};
  op.value = Json::makeString(name);
  op.prev = cur.is(Json::Type::String) ? cur : Json();
  if (!makeLocalBatch({op}, true, true)) {
    if (err) *err = "cannot write the collaboration log";
    return false;
  }
  checkName();
  return true;
}

void Session::saveNow() {
  if (stopped_) return;
  flushLocal();
  log_.sync();
  writeProjectFile();
  writeHistory();
}

void Session::leave(bool stopSharing) {
  if (stopped_) return;
  saveNow();
  Message m;
  m.head.object["m"] = Json::makeString("bye");
  m.head.object["stop"] = Json::makeNumber(stopSharing ? 1 : 0);
  for (auto& [s, pv] : peers_)
    if (pv.connected) send(s, kStreamControl, m);
  onDisk([folder = cfg_.folder] {
    Json cj;
    if (jsonParse(readCollabFileText(folder), cj)) {
      cj.object["left"] = Json::makeNumber(1);
      writeFileDurable((fs::path(folder) / kDir / "collab.json").string(), jsonStringify(cj, 2));
    }
  });
  detach();
  stopped_ = true;
}

// ------------------------------------------------------------- conflicts ----
bool Session::takeReviewRequest() {
  const bool r = reviewRequest_;
  reviewRequest_ = false;
  return r;
}

bool Session::resolve(const std::string& object, SiteId keepSite, std::string* err) {
  if (!isAdmin()) {
    if (err) *err = i18n::tr("Only the project admin can resolve conflicts.");
    return false;
  }
  if (previewing_) endPreview();
  flushLocal();
  auto it = conflicts_.all().find(object);
  if (it == conflicts_.all().end()) {
    if (err) *err = "no such conflict";
    return false;
  }
  std::vector<Op> ops = conflicts_.keepOps(object, keepSite, replica_, [this] { return hlc_.tick(); });
  bool anyOpen = false;
  for (const auto& o : it->second.ops)
    if (!conflicts_.isResolved(o)) anyOpen = true;
  Json refs = Json::makeArray();
  for (const auto& o : it->second.ops)
    if (!anyOpen || !conflicts_.isResolved(o)) refs.array.push_back(Json::makeString(o.ref()));
  Op rec;
  rec.kind = OpKind::Ins;
  rec.t = hlc_.tick();
  rec.path = {"meta", "resolutions", siteHex(me_) + "-" + siteHex(rec.t)};
  Json r = Json::makeObject();
  r.object["o"] = Json::makeString(object);
  r.object["keep"] = Json::makeString(siteHex(keepSite));
  r.object["refs"] = std::move(refs);
  r.object["at"] = Json::makeNumber(static_cast<double>(wallNowMs()));
  rec.value = std::move(r);
  ops.push_back(std::move(rec));
  if (!makeLocalBatch(std::move(ops), false, false)) return false;
  remoteDirty_ = true;
  dirty_.full = true;
  materialize();
  return true;
}

bool Session::preview(const std::string& object, SiteId keepSite) {
  if (conflicts_.all().find(object) == conflicts_.all().end()) return false;
  flushLocal();
  Replica tmp;
  if (!tmp.fromJson(replica_.toJson())) return false;
  uint64_t t = hlc_.last();
  const auto ops = conflicts_.keepOps(object, keepSite, replica_, [&t] { return ++t; });
  for (const auto& op : ops) tmp.apply(op, me_);
  Json song = tmp.materialize({"song"});
  refsToLocal(song);
  repairProjectJson(song);
  Song s;
  const standin::NoResolve keepPlugins;
  const NoRackLaneMigration sharedLanesOnly;  // (the lanes the shared document holds, the same on every computer)
  if (!songFromJson(song, s)) return false;
  keepSessionState(s, doc_.song());
  s.flOrigin = floCache_;
  s.idSlot = doc_.song().idSlot;
  s.idStride = kIdStride;
  if (!previewing_) previewBase_ = doc_.history().size();
  previewing_ = true;
  doc_.replaceSong(std::move(s));
  lastRev_ = doc_.revision();
  return true;
}

void Session::endPreview() {
  if (!previewing_) return;
  previewing_ = false;
  // K-141 (C8): steps made on the preview were never part of the project
  if (doc_.history().size() > previewBase_) {
    doc_.discardStepsFrom(previewBase_);
    lastSerial_ = doc_.history().stateSerial();
    lastPush_ = doc_.pushCount();
    if (onNotice) onNotice(i18n::tr("Edits made while previewing a side were not kept."), false);
  }
  remoteDirty_ = true;
  dirty_.full = true;
  lastRev_ = doc_.revision();
  materialize();
}

bool Session::transferAdmin(SiteId to) {
  if (!isAdmin() || !isActive(to) || stopped_) return false;
  Op op;
  op.kind = OpKind::Set;
  op.t = hlc_.tick();
  op.path = {"meta", "admin"};
  op.value = Json::makeString(siteHex(to));
  op.prev = Json::makeString(siteHex(me_));
  return makeLocalBatch({op}, false, false);
}

// ------------------------------------------------------------ membership ----
// J-111e. Records live as flat keys under meta (each written once, by its one
// allowed author, so concurrent writers never clear each other's records):
//   meta/"removal:<site>:<id>"  admin: {by, byName, name, reason, at, upTo}
//   meta/"readd:<site>:<id>"    admin: {by, seq, at} (the batch that re-added them)
//   meta/"left:<site>"          the member themselves: {at, name}; deleted by whoever invites them back
//   meta/"ended"                admin: {by, byName, at} (stop sharing)
// Only the admin's signature is honoured for removals: the admin role is a chain
// of signed transfers, each made by the admin of its moment, and batches apply in
// causal order, so "the author is the admin" means the same on every peer.

bool safeMediaName(const std::string& rel) { return safeAudioName(rel); }

void audioRefsIn(const std::string& t, std::set<std::string>& out) {
  size_t at = 0;
  while ((at = t.find("Audio/", at)) != std::string::npos) {
    at += 6;
    if (at + 64 > t.size()) break;
    bool hex = true;
    for (size_t i = 0; i < 64 && hex; ++i) {
      const char c = t[at + i];
      hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    }
    if (!hex) continue;
    size_t end = at + 64;
    if (end < t.size() && t[end] == '.') {
      size_t e = end + 1;
      while (e < t.size() && e - end <= 12 && std::isalnum(static_cast<unsigned char>(t[e]))) ++e;
      end = e;
    }
    out.insert("Audio/" + t.substr(at, end - at));
    at = end;
  }
}

bool Session::honoured(const Batch& b) const {
  auto it = windows_.find(b.site);
  if (it == windows_.end()) return true;
  for (const Window& w : it->second) {
    if (b.seq <= w.upTo) continue;
    // after a re-add, their batches made after seeing it count again
    if (w.readd) {
      auto d = b.deps.find(w.readdBy);
      if (d != b.deps.end() && d->second >= w.readdSeq) continue;
    }
    return false;
  }
  return true;
}

bool Session::metaAllowed(const Batch& b, const Op& op, SiteId adminNow) const {
  if (op.path.size() < 2) return false;
  const std::string& sub = op.path[1];
  if (sub == "admin") {
    if (b.site != adminNow) return false;
    // never to someone removed (the admin's own earlier ops decide that: deterministic)
    return !(op.kind == OpKind::Set && op.value.is(Json::Type::String) && openRemoval(siteFromHex(op.value.str)));
  }
  if (sub == "resolutions") return b.site == adminNow;
  if (sub == "project") {
    // J-111f: the name: any member, a valid name (or none: back to the file name); the rest of it: the admin
    if (op.path.size() == 3 && op.path[2] == "name")
      return op.kind == OpKind::Set && (op.value.is(Json::Type::Null) || (op.value.is(Json::Type::String) && validProjectName(op.value.str)));
    return b.site == adminNow;
  }
  if (sub == "versions") return op.path.size() >= 3 && siteFromHex(op.path[2]) == b.site;
  if (sub == "members") {
    if (op.path.size() < 3) return false;
    if (op.path.size() == 3 && op.kind == OpKind::Del) return false;  // removal is a record, never an erase
    // a removed member's record is the admin's to touch (no re-admission through someone else's invite)
    return !(openRemoval(siteFromHex(op.path[2])) && b.site != adminNow);
  }
  if (sub.rfind("removal:", 0) == 0) {
    const size_t c = sub.find(':', 8);
    return op.path.size() == 2 && op.kind == OpKind::Ins && b.site == adminNow && c != std::string::npos &&
           siteFromHex(sub.substr(8, c - 8)) != b.site;
  }
  if (sub.rfind("readd:", 0) == 0)
    return op.path.size() == 2 && op.kind == OpKind::Ins && b.site == adminNow && siteFromHex(op.value.text("by")) == b.site &&
           static_cast<uint64_t>(op.value.num("seq", 0)) == b.seq;
  if (sub.rfind("left:", 0) == 0) {
    if (op.path.size() != 2) return false;
    if (op.kind == OpKind::Ins) return siteFromHex(sub.substr(5)) == b.site;  // only they leave
    return op.kind == OpKind::Del;                                          // invited back by a member
  }
  if (sub.rfind("chat:", 0) == 0) {
    if (op.path.size() != 2 || op.kind != OpKind::Ins) return false;
    // A message is its author's own (site), under the id its stamp gives (no one writes over another's
    // message under a made-up id), and of a sane size (text and labels are capped when read; the raw
    // value is what every member stores and replays).
    if (jsonCompact(op.value).size() > kChatMaxRawBytes) return false;
    ChatMessage m;
    if (!chatMessageFromJson(op.value, m)) return false;
    return m.site == b.site && m.id == makeChatMessageId(m.hlc, m.site) && sub == "chat:" + m.id;
  }
  if (sub == "ended") return op.path.size() == 2 && op.kind == OpKind::Ins && b.site == adminNow;
  return true;
}

MemberState Session::memberState(SiteId s) const {
  if (!member(s)) return MemberState::Unknown;
  if (openRemoval(s)) return MemberState::Removed;
  if (left_.count(s)) return MemberState::Left;
  return MemberState::Active;
}

std::vector<Member> Session::activeMembers() const {
  std::vector<Member> out;
  for (auto& m : members())
    if (!openRemoval(m.site) && !left_.count(m.site)) out.push_back(m);
  return out;
}

std::vector<Removal> Session::removals() const {
  std::vector<Removal> out;
  for (const auto& [site, list] : removals_) out.insert(out.end(), list.begin(), list.end());
  std::sort(out.begin(), out.end(), [](const Removal& a, const Removal& b) { return a.at != b.at ? a.at < b.at : a.id < b.id; });
  return out;
}

const Removal* Session::openRemoval(SiteId s) const {
  auto it = removals_.find(s);
  if (it == removals_.end()) return nullptr;
  for (auto r = it->second.rbegin(); r != it->second.rend(); ++r)
    if (!r->readded) return &*r;
  return nullptr;
}

void Session::refreshMembership() {
  const Json meta = replica_.materialize({"meta"});
  std::map<SiteId, std::vector<Removal>> rem;
  std::map<std::string, const Json*> readds;
  std::set<SiteId> left;
  bool ended = false;
  EndInfo end;
  if (meta.is(Json::Type::Object))
    for (const auto& [k, v] : meta.object) {
      if (k.rfind("removal:", 0) == 0) {
        const size_t c = k.find(':', 8);
        if (c == std::string::npos) continue;
        Removal r;
        r.site = siteFromHex(k.substr(8, c - 8));
        r.id = k.substr(c + 1);
        r.by = siteFromHex(v.text("by"));
        r.byName = v.text("byName");
        r.name = v.text("name");
        r.reason = v.text("reason");
        r.at = static_cast<uint64_t>(v.num("at", 0));
        r.upTo = static_cast<uint64_t>(v.num("upTo", 0));
        rem[r.site].push_back(r);
      } else if (k.rfind("readd:", 0) == 0) {
        readds[k.substr(6)] = &v;
      } else if (k.rfind("left:", 0) == 0) {
        left.insert(siteFromHex(k.substr(5)));
      } else if (k == "ended" && v.is(Json::Type::Object)) {
        ended = true;
        end.by = siteFromHex(v.text("by"));
        end.byName = v.text("byName");
        end.at = static_cast<uint64_t>(v.num("at", 0));
      }
    }
  for (auto& [site, list] : rem) {
    for (auto& r : list) {
      auto it = readds.find(siteHex(site) + ":" + r.id);
      if (it == readds.end()) continue;
      r.readded = true;
      r.readdBy = siteFromHex(it->second->text("by"));
      r.readdSeq = static_cast<uint64_t>(it->second->num("seq", 0));
      r.readdAt = static_cast<uint64_t>(it->second->num("at", 0));
    }
    std::sort(list.begin(), list.end(), [](const Removal& a, const Removal& b) { return a.at != b.at ? a.at < b.at : a.id < b.id; });
  }
  removals_ = std::move(rem);
  left_ = std::move(left);
  if (!windowsFrozen_) {
    windows_.clear();
    for (const auto& [site, list] : removals_)
      for (const auto& r : list) windows_[site].push_back(Window{r.upTo, r.readded, r.readdBy, r.readdSeq});
  }
  for (const auto& [site, list] : removals_)
    for (const auto& r : list) {
      if (seenRemovals_.insert(r.id).second && !r.readded) {
        if (site == me_) {
          if (!cfg_.expectReadmit && exit_ == ExitKind::None) {
            myRemoval_ = r;
            exit_ = ExitKind::Removed;
            exitPending_ = true;
          }
        } else {
          // what we applied of theirs after the cut goes again (replayed without it)
          if (!windowsFrozen_ && honouredTop_.count(site) && honouredTop_[site] > r.upTo) {
            rebuildFor_[site] = r.upTo;
            rebuildPending_ = true;
          }
          // never synced with again: no link, no files to or from them. If they are
          // online they are told first (with the admin's signed record), so their
          // open session shows it at once.
          auto pv = peers_.find(site);
          if (pv != peers_.end() && pv->second.connected && !replaying_ && !windowsFrozen_) {
            Message n;
            n.head.object["m"] = Json::makeString("notice");
            n.head.object["n"] = noticeFor(site);
            send(site, kStreamControl, n);
          }
          if (pv != peers_.end()) {
            pv->second.connected = false;
            pv->second.presenceAt = -1;
          }
          const SiteId gone = site;
          outgoing_.erase(std::remove_if(outgoing_.begin(), outgoing_.end(), [gone](const Outgoing& o) { return o.to == gone; }), outgoing_.end());
          for (auto& [n, inc] : incoming_)
            if (inc.from == gone) inc.askedAt = -1;
        }
      }
      if (r.readded && seenReadds_.insert(r.id).second && site == me_ && cfg_.expectReadmit) {
        cfg_.expectReadmit = false;
        // what we made while removed was dropped everywhere: our copy follows
        if (!windowsFrozen_ && honouredTop_.count(me_) && honouredTop_[me_] > r.upTo) {
          rebuildFor_[me_] = r.upTo;
          rebuildPending_ = true;
        }
      }
    }
  // departed members: nothing goes to them any more
  for (SiteId s : left_) {
    auto pv = peers_.find(s);
    if (pv != peers_.end()) pv->second.connected = false;
  }
  if (ended && !ended_) {
    ended_ = true;
    end_ = end;
    if (end.by != me_ && exit_ == ExitKind::None) {
      exit_ = ExitKind::Ended;
      exitPending_ = true;
    }
  }
}

bool Session::sendChatMessage(const std::string& text, const ChatAttachment& att, std::string* err) {
  if (stopped_ || !ready_) {
    if (err) *err = i18n::tr("Not connected to a collaborative project.");
    return false;
  }
  if (!isActive(me_)) {
    if (err) *err = i18n::tr("You are no longer a member of this project.");
    return false;
  }
  const std::string body = cleanChatText(text);
  if (body.empty() && !att.valid()) {
    if (err) *err = i18n::tr("Message is empty.");
    return false;
  }
  ChatMessage msg;
  msg.hlc = hlc_.tick();
  msg.site = me_;
  msg.id = makeChatMessageId(msg.hlc, msg.site);
  // Keep displayed wall timestamp causally monotonic with HLC even when peer clocks are skewed.
  msg.atMs = std::max(wallNowMs(), Hlc::msOf(msg.hlc));
  msg.author = cleanChatLabel(nameOf(me_), kChatMaxAuthorBytes);
  msg.color = cfg_.profile.color & 0xFFFFFFu;
  msg.text = body;
  msg.att = att;
  msg.att.label = cleanChatLabel(msg.att.label);
  msg.att.detail = cleanChatLabel(msg.att.detail);

  Op op;
  op.kind = OpKind::Ins;
  op.t = msg.hlc;
  op.path = {"meta", "chat:" + msg.id};
  op.value = chatMessageToJson(msg);
  seenChatIds_.insert(msg.id);
  if (!makeLocalBatch({std::move(op)}, false, false)) {
    if (err) *err = i18n::tr("Could not send the message.");
    return false;
  }
  return true;
}

void Session::refreshChat(bool notifyNew) {
  const Json meta = replica_.materialize({"meta"});
  std::vector<ChatMessage> msgs;
  if (meta.is(Json::Type::Object)) {
    for (const auto& [k, v] : meta.object) {
      if (k.rfind("chat:", 0) != 0) continue;
      ChatMessage m;
      if (!chatMessageFromJson(v, m)) continue;
      if (m.site == me_) {
        const std::string nm = cleanChatLabel(nameOf(me_), kChatMaxAuthorBytes);
        if (!nm.empty()) m.author = nm;
        if (cfg_.profile.color != 0) m.color = cfg_.profile.color & 0xFFFFFFu;
      } else {
        auto pv = peers_.find(m.site);
        if (pv != peers_.end()) {
          const std::string nm = cleanChatLabel(pv->second.profile.name, kChatMaxAuthorBytes);
          if (!nm.empty()) m.author = nm;
          if (pv->second.profile.color != 0) m.color = pv->second.profile.color & 0xFFFFFFu;
        }
        if (m.author.empty()) m.author = cleanChatLabel(nameOf(m.site), kChatMaxAuthorBytes);
      }
      msgs.push_back(std::move(m));
    }
  }
  std::sort(msgs.begin(), msgs.end(), chatMessageLess);
  std::vector<ChatMessage> incoming;
  for (const auto& m : msgs) {
    if (seenChatIds_.insert(m.id).second && notifyNew && m.site != me_) {
      ++unreadChat_;
      incoming.push_back(m);
    }
  }
  chatMessages_ = std::move(msgs);
  doc_.setCollabChat(chatMessages_);
  if (onChatMessage) {
    for (const auto& m : incoming) onChatMessage(m);
  }
}

void Session::writeCollabFlag(const char* keyIn, const Json& value) {
  onDisk([folder = cfg_.folder, key = std::string(keyIn), value] {
    Json cj;
    if (!jsonParse(readCollabFileText(folder), cj) || !cj.is(Json::Type::Object)) return;
    if (value.is(Json::Type::Null)) cj.object.erase(key);
    else cj.object[key] = value;
    writeFileDurable((fs::path(folder) / kDir / "collab.json").string(), jsonStringify(cj, 2));
  });
}

void Session::finishExit() {
  exitPending_ = false;
  if (stopped_ || exit_ == ExitKind::None) return;
  // the local work is safe: the log and the plain project file are current
  log_.sync();
  writeProjectFile();
  Json info = Json::makeObject();
  if (exit_ == ExitKind::Removed) {
    info.object["by"] = Json::makeString(siteHex(myRemoval_.by));
    info.object["byName"] = Json::makeString(myRemoval_.byName);
    info.object["at"] = Json::makeNumber(static_cast<double>(myRemoval_.at));
    info.object["reason"] = Json::makeString(myRemoval_.reason);
    writeCollabFlag("removed", info);
  } else {
    info.object["by"] = Json::makeString(siteHex(end_.by));
    info.object["byName"] = Json::makeString(end_.byName);
    info.object["at"] = Json::makeNumber(static_cast<double>(end_.at));
    writeCollabFlag("ended", info);
  }
  logging::info("collab", exit_ == ExitKind::Removed ? "removed from the project: the session stops" : "the admin stopped sharing: the session stops");
  detach();
  stopped_ = true;
  for (auto& [site, pv] : peers_) pv.connected = false;
}

std::string Session::batchHolding(SiteId author, const Path& path) const {
  auto it = batches_.find(author);
  if (it == batches_.end()) return {};
  for (auto b = it->second.rbegin(); b != it->second.rend(); ++b) {
    if (b->second.find(path.back()) == std::string::npos) continue;
    Batch x;
    if (!Batch::parse(b->second, x)) continue;
    for (const auto& op : x.ops)
      if (op.path == path) return b->second;
  }
  return {};
}

Json Session::noticeFor(SiteId peer) const {
  Json n = Json::makeObject();
  n.object["project"] = Json::makeString(projectId_);
  n.object["name"] = Json::makeString(projectName());
  if (ended_) {
    n.object["reason"] = Json::makeString("ended");
    n.object["by"] = Json::makeString(siteHex(end_.by));
    n.object["byName"] = Json::makeString(end_.byName);
    n.object["at"] = Json::makeNumber(static_cast<double>(end_.at));
    const std::string b = batchHolding(end_.by, {"meta", "ended"});
    if (!b.empty() && b.size() < 16384) n.object["batch"] = Json::makeString(b);
    return n;
  }
  const Removal* r = openRemoval(peer);
  if (!r) return Json();
  n.object["reason"] = Json::makeString("removed");
  n.object["who"] = Json::makeString(siteHex(peer));
  n.object["by"] = Json::makeString(siteHex(r->by));
  n.object["byName"] = Json::makeString(r->byName);
  n.object["at"] = Json::makeNumber(static_cast<double>(r->at));
  n.object["why"] = Json::makeString(r->reason);
  n.object["upTo"] = Json::makeNumber(static_cast<double>(r->upTo));
  n.object["id"] = Json::makeString(r->id);
  const std::string b = batchHolding(r->by, {"meta", "removal:" + siteHex(peer) + ":" + r->id});
  if (!b.empty() && b.size() < 16384) n.object["batch"] = Json::makeString(b);
  return n;
}

bool Session::learnNotice(const Json& n) {
  if (!n.is(Json::Type::Object) || n.text("project") != projectId_ || exit_ != ExitKind::None) return false;
  const std::string reason = n.text("reason");
  if (reason != "removed" && reason != "ended") return false;
  if (reason == "removed" && siteFromHex(n.text("who")) != me_) return false;
  const SiteId by = siteFromHex(n.text("by"));
  // the signed proof, when they still hold it: it must verify and say what the notice says
  const std::string bt = n.text("batch");
  if (!bt.empty()) {
    Batch b;
    if (!Batch::parse(bt, b) || b.site != by) return false;
    // (an admin who joined after we were last online is not known here: the refusal stands anyway)
    const Member* m = member(by);
    if (m || by == creator_) {
      if (!b.verify(m ? m->signPublic : creatorSign_)) return false;
      const Path want = reason == "ended" ? Path{"meta", "ended"} : Path{"meta", "removal:" + siteHex(me_) + ":" + n.text("id")};
      bool found = false;
      for (const auto& op : b.ops) found = found || op.path == want;
      if (!found) return false;
    }
  }
  if (reason == "removed") {
    myRemoval_ = Removal();
    myRemoval_.site = me_;
    myRemoval_.by = by;
    myRemoval_.byName = cleanName(n.text("byName"));
    myRemoval_.reason = n.text("why").substr(0, 300);
    myRemoval_.at = static_cast<uint64_t>(n.num("at", 0));
    myRemoval_.upTo = static_cast<uint64_t>(n.num("upTo", 0));
    myRemoval_.id = n.text("id");
    exit_ = ExitKind::Removed;
  } else {
    end_.by = by;
    end_.byName = cleanName(n.text("byName"));
    end_.at = static_cast<uint64_t>(n.num("at", 0));
    ended_ = true;
    exit_ = ExitKind::Ended;
  }
  exitPending_ = true;
  return true;
}

bool Session::removeMember(SiteId s, const std::string& reason, std::string* err) {
  auto fail = [&](const char* t) {
    if (err) *err = i18n::tr(t);
    return false;
  };
  if (stopped_) return fail("The project is not shared any more.");
  if (!isAdmin()) return fail("Only the project admin can remove people.");
  if (s == me_) return fail("You can't remove yourself. Use Leave project instead.");
  const Member* m = member(s);
  if (!m) return fail("They are not a member of this project.");
  if (openRemoval(s)) return fail("They were already removed.");
  std::string name = m->name;
  if (auto pv = peers_.find(s); pv != peers_.end() && !pv->second.profile.name.empty()) name = pv->second.profile.name;
  flushLocal();
  Op op;
  op.kind = OpKind::Ins;
  op.t = hlc_.tick();
  const std::string id = siteHex(me_) + "-" + siteHex(op.t);
  op.path = {"meta", "removal:" + siteHex(s) + ":" + id};
  Json v = Json::makeObject();
  v.object["by"] = Json::makeString(siteHex(me_));
  v.object["byName"] = Json::makeString(cleanName(cfg_.profile.name));
  v.object["name"] = Json::makeString(cleanName(name));
  std::string why = reason;
  for (char& c : why)
    if (static_cast<unsigned char>(c) < 0x20 && c != '\n') c = ' ';
  v.object["reason"] = Json::makeString(why.substr(0, 300));
  v.object["at"] = Json::makeNumber(static_cast<double>(wallNowMs()));
  // the cut: what we hold of theirs stays; anything later is dropped everywhere
  v.object["upTo"] = Json::makeNumber(static_cast<double>(vv_.count(s) ? vv_.at(s) : 0));
  op.value = std::move(v);
  return makeLocalBatch({op}, false, false);
}

bool Session::readmit(SiteId s) {
  if (stopped_ || !isAdmin()) return false;
  const Removal* r = openRemoval(s);
  if (!r) return true;
  const std::string id = r->id;
  flushLocal();
  Op op;
  op.kind = OpKind::Ins;
  op.t = hlc_.tick();
  op.path = {"meta", "readd:" + siteHex(s) + ":" + id};
  Json v = Json::makeObject();
  v.object["by"] = Json::makeString(siteHex(me_));
  v.object["seq"] = Json::makeNumber(static_cast<double>(mySeq_ + 1));  // the batch this record travels in
  v.object["at"] = Json::makeNumber(static_cast<double>(wallNowMs()));
  op.value = std::move(v);
  return makeLocalBatch({op}, false, false);
}

size_t Session::unackedBatches() const {
  uint64_t best = 0;
  bool anyone = false;
  for (const auto& m : activeMembers()) {
    if (m.site == me_) continue;
    anyone = true;
    auto it = peers_.find(m.site);
    if (it == peers_.end()) continue;
    auto k = it->second.known.find(me_);
    if (k != it->second.known.end()) best = std::max(best, k->second);
  }
  if (!anyone) return 0;
  return mySeq_ > best ? static_cast<size_t>(mySeq_ - best) : 0;
}

bool Session::announceLeave() {
  if (stopped_) return false;
  flushLocal();
  Op op;
  op.kind = OpKind::Ins;
  op.t = hlc_.tick();
  op.path = {"meta", "left:" + siteHex(me_)};
  Json v = Json::makeObject();
  v.object["at"] = Json::makeNumber(static_cast<double>(wallNowMs()));
  v.object["name"] = Json::makeString(cleanName(cfg_.profile.name));
  op.value = std::move(v);
  return makeLocalBatch({op}, false, false);
}

bool Session::stopSharing() {
  if (stopped_ || !isAdmin()) return false;
  flushLocal();
  Op op;
  op.kind = OpKind::Ins;
  op.t = hlc_.tick();
  op.path = {"meta", "ended"};
  Json v = Json::makeObject();
  v.object["by"] = Json::makeString(siteHex(me_));
  v.object["byName"] = Json::makeString(cleanName(cfg_.profile.name));
  v.object["at"] = Json::makeNumber(static_cast<double>(wallNowMs()));
  op.value = std::move(v);
  return makeLocalBatch({op}, false, false);
}

void Session::requestCleanSnapshot() {
  snapAskedAt_ = now_;
  Message m;
  m.head.object["m"] = Json::makeString("snapreq");
  Json need = Json::makeObject();
  for (const auto& [site, upTo] : rebuildFor_) need.object[siteHex(site)] = Json::makeNumber(static_cast<double>(upTo));
  m.head.object["need"] = std::move(need);
  for (auto& [s, pv] : peers_)
    if (pv.connected) send(s, kStreamControl, m);
}

// A removal cut off batches we had applied: the replica is rebuilt from the
// snapshot on disk with every removal known (their batches then change
// nothing), so we converge with everyone who never applied them. When the
// snapshot itself already holds them, a clean snapshot is asked for instead.
void Session::rebuild() {
  rebuildPending_ = false;
  if (rebuildFor_.empty() || stopped_) return;
  if (attached_) flushLocal();
  Json snap;
  {
    std::string t;
    if (readFileText((fs::path(cfg_.folder) / kDir / "snapshot.json").string(), t)) jsonParse(t, snap);
  }
  std::map<SiteId, uint64_t> hon;
  if (snap.is(Json::Type::Object))
    if (const Json* h = snap.find("honoured"); h && h->is(Json::Type::Object))
      for (const auto& [site, q] : h->object) hon[siteFromHex(site)] = static_cast<uint64_t>(q.number);
  bool clean = true;
  for (const auto& [site, upTo] : rebuildFor_)
    if (hon.count(site) && hon[site] > upTo) clean = false;
  if (snap.is(Json::Type::Object) && !snap.find("honoured")) {
    // an older snapshot: clean when it holds none of their batches past the cut
    const VersionVector svv = vvFromJson(snap.find("vv") ? *snap.find("vv") : Json());
    for (const auto& [site, upTo] : rebuildFor_)
      if (svv.count(site) && svv.at(site) > upTo) clean = false;
  }
  if (!clean) {
    logging::info("collab", "a removal cut off edits already in the snapshot: asking a collaborator for a clean one");
    tainted_ = true;
    requestCleanSnapshot();
    return;
  }
  // every batch we hold, replayed on the snapshot with the removals frozen in
  std::vector<Batch> held;
  for (const auto& [site, m] : batches_)
    for (const auto& [seq, text] : m) {
      Batch b;
      if (Batch::parse(text, b)) held.push_back(std::move(b));
    }
  if (snap.is(Json::Type::Object) && snap.find("replica")) {
    if (!replica_.fromJson(*snap.find("replica"))) return;
    vv_ = vvFromJson(snap.find("vv") ? *snap.find("vv") : Json());
    if (const Json* c = snap.find("conflicts")) conflicts_.fromJson(*c);
    else conflicts_.clear();
  } else {
    replica_.clear();
    vv_.clear();
    conflicts_.clear();
  }
  honouredTop_ = hon;
  for (auto& b : held) {
    const uint64_t have = vv_.count(b.site) ? vv_[b.site] : 0;
    if (b.seq > have) pending_[b.site][b.seq] = std::move(b);
  }
  const bool g = gesture_;
  gesture_ = false;
  windowsFrozen_ = true;
  replaying_ = true;
  drainPending();
  replaying_ = false;
  windowsFrozen_ = false;
  gesture_ = g;
  refreshMembership();
  {
    std::set<std::string> refs;
    const Json res = replica_.materialize({"meta", "resolutions"});
    if (res.is(Json::Type::Object))
      for (const auto& [k, r] : res.object)
        if (const Json* list = r.find("refs"); list && list->is(Json::Type::Array))
          for (const auto& x : list->array) refs.insert(x.str);
    conflicts_.setResolved(std::move(refs));
  }
  rebuildFor_.clear();
  ++rebuilds_;
  floDirty_ = true;
  remoteDirty_ = true;
  dirty_.full = true;
  compactNow();  // the snapshot on disk is clean from now on
  logging::info("collab", "replica rebuilt without a removed member's late edits");
}

std::vector<std::pair<std::string, uint64_t>> Session::unusedAudio() const {
  std::set<std::string> refs;
  // the project, everything the replica still holds (deleted content too: undo
  // and restores bring it back), every batch held, undo / redo records, the review
  audioRefsIn(jsonCompact(replica_.toJson()), refs);
  audioRefsIn(jsonCompact(songToJson(doc_.song(), false)), refs);
  for (const auto& [site, m] : batches_)
    for (const auto& [seq, text] : m) audioRefsIn(text, refs);
  for (const auto& [site, m] : pending_)
    for (const auto& [seq, b] : m) audioRefsIn(b.text(), refs);
  for (size_t i = 0; i < doc_.history().size(); ++i)
    if (auto* st = dynamic_cast<const CollabStep*>(doc_.stepNote(i, NoteSlot::Collab)))
      for (const auto& g : st->groups) {
        audioRefsIn(jsonCompact(g.backVal), refs);
        audioRefsIn(jsonCompact(g.fwdVal), refs);
        audioRefsIn(jsonCompact(g.backContent), refs);
      }
  for (const auto& f : follows_) audioRefsIn(jsonCompact(f->text(true)), refs);
  audioRefsIn(jsonCompact(conflicts_.toJson()), refs);
  for (const auto& [name, inc] : incoming_) refs.insert(name);
  // What a map or a folder manifest in use names beside it is in use too.
  {
    std::set<std::string> members;
    for (const auto& r : refs)
      for (const auto& n : bundleMembers(localPath(r))) members.insert("Audio/" + n);
    refs.insert(members.begin(), members.end());
  }
  std::vector<std::pair<std::string, uint64_t>> out;
  std::error_code ec;
  const fs::path dir = fs::path(cfg_.folder) / "Audio";
  if (!fs::is_directory(dir, ec)) return out;
  for (const auto& e : fs::directory_iterator(dir, ec)) {
    if (!e.is_regular_file(ec)) continue;
    const std::string rel = "Audio/" + e.path().filename().string();
    if (refs.count(rel)) continue;
    out.emplace_back(rel, static_cast<uint64_t>(e.file_size(ec)));
  }
  std::sort(out.begin(), out.end());
  return out;
}

uint64_t Session::cleanUnusedAudio() {
  uint64_t freed = 0;
  for (const auto& [rel, size] : unusedAudio()) {
    std::error_code ec;
    if (fs::remove(localPath(rel), ec)) freed += size;
  }
  return freed;
}

// ----------------------------------------------------------------- files ----
std::vector<FileProgress> Session::transfers() const {
  std::vector<FileProgress> out;
  for (const auto& [n, inc] : incoming_) out.push_back(FileProgress{n, inc.have, inc.total, inc.failed});
  return out;
}

bool Session::fileLoading(const std::string& absPath, float* progress) const {
  const std::string base = (fs::path(cfg_.folder) / "Audio").lexically_normal().generic_string() + "/";
  const std::string g = fs::path(absPath).lexically_normal().generic_string();
  if (g.rfind(base, 0) != 0) return false;
  const std::string rel = "Audio/" + g.substr(base.size());
  auto it = incoming_.find(rel);
  if (it == incoming_.end()) {  // a map or a folder is still arriving while what it names is
    auto b = bundles_.find(rel);
    if (b == bundles_.end()) return false;
    for (const auto& m : b->second)
      if (auto in = incoming_.find(m); in != incoming_.end()) it = in;
    if (it == incoming_.end()) return false;
  }
  if (progress) *progress = it->second.total ? static_cast<float>(it->second.have) / static_cast<float>(it->second.total) : 0.0f;
  return true;
}

namespace {

// The media files a song names that this folder lacks (`wanted`), with what a partial download of
// each already has, and partial downloads nobody needs any more, older than 7 days, removed.
// `members` lists what a map or a folder names beside it.
void scanMedia(const std::string& folder, const std::vector<std::string>& rels, const std::function<std::vector<std::string>(const std::string&)>& members,
               const std::set<std::string>& keep, std::set<std::string>& wanted, std::map<std::string, uint64_t>& have) {
  auto local = [&](const std::string& rel) { return (fs::path(folder) / fs::path(rel)).lexically_normal().string(); };
  for (const std::string& rel : rels) {
    std::error_code ec;
    if (!fs::exists(local(rel), ec) || (lowerExt(rel) == ".glstate" && !isItsName(local(rel)))) {  // (only states not loaded yet are listed)
      wanted.insert(rel);
    } else {  // a map or a folder: what it names beside it comes too
      for (const auto& m : members(rel))
        if (!fs::exists(local(m), ec)) wanted.insert(m);
    }
  }
  for (const auto& w : wanted) {
    std::error_code ec;
    const fs::path part = fs::path(folder) / kDir / "partial" / (fs::path(w).filename().string() + ".part");
    if (fs::exists(part, ec)) have[w] = fs::file_size(part, ec);
  }
  std::error_code ec;
  const fs::path pdir = fs::path(folder) / kDir / "partial";
  if (fs::exists(pdir, ec))
    for (const auto& e : fs::directory_iterator(pdir, ec)) {
      const std::string rel = "Audio/" + e.path().stem().string();
      if (wanted.count(rel) || keep.count(rel)) continue;
      const auto age = fs::file_time_type::clock::now() - fs::last_write_time(e.path(), ec);
      if (!ec && age > std::chrono::hours(24 * 7)) fs::remove(e.path(), ec);
    }
}

}  // namespace

void Session::scanFiles() {
  if (!ready_) return;
  const std::string base = (fs::path(cfg_.folder) / "Audio").lexically_normal().generic_string() + "/";
  std::vector<std::string> rels;
  Song copy = doc_.song();
  forEachRef(copy, [&](std::string& p, bool) {
    const std::string g = fs::path(p).lexically_normal().generic_string();
    if (g.rfind(base, 0) != 0) return;
    const std::string rel = "Audio/" + g.substr(base.size());
    if (!safeAudioName(rel)) return;
    rels.push_back(rel);
  });
  // K-470 K0: Scribe's shared analysis files (Audio/<sha256>.glpitch) are named by project-relative text inside a
  // Scribe instrument's model and an audio clip's Scribe link, not by a file path, so forEachRef does not see them:
  // without this a collaborator never asks for them (test_scribe_collab_files).
  {
    std::set<std::string> scribeRefs;
    for (const Channel& ch : copy.channels)
      if (!ch.plugin.model.empty()) audioRefsIn(ch.plugin.model, scribeRefs);
    auto clips = [&](const std::vector<Clip>& v) {
      for (const Clip& c : v)
        if (!c.scribe.empty()) audioRefsIn(c.scribe, scribeRefs);
    };
    clips(copy.playlist);
    for (const Arrangement& ar : copy.arrangements) clips(ar.playlist);
    for (const std::string& rel : scribeRefs)
      if (safeAudioName(rel)) rels.push_back(rel);
  }
  // k078-collabplug: big plugin states still on their way
  for (const std::string& d : pendingStates(copy))
    if (const std::string rel = d.substr(std::char_traits<char>::length(kPendingStatePrefix)); safeAudioName(rel)) rels.push_back(rel);
  std::set<std::string> keep;
  for (const auto& [rel, inc] : incoming_) keep.insert(rel);
  if (disk_) {  // FRZ-1118 (0.7.8): a folder on a web or network drive is looked at by the disk thread
    std::shared_ptr<ScanResult> res = scanResult_;
    {
      std::lock_guard<std::mutex> lk(res->mu);
      if (res->busy) return;  // (the last look is not back yet)
      res->busy = true;
    }
    disk_->post([res, folder = cfg_.folder, rels = std::move(rels), keep = std::move(keep)] {
      std::set<std::string> wanted;
      std::map<std::string, uint64_t> have;
      auto members = [&](const std::string& rel) {
        std::vector<std::string> names;
        for (const auto& n : bundleMembers((fs::path(folder) / fs::path(rel)).lexically_normal().string()))
          if (safeAudioName("Audio/" + n)) names.push_back("Audio/" + n);
        return names;
      };
      scanMedia(folder, rels, members, keep, wanted, have);
      std::lock_guard<std::mutex> lk(res->mu);
      res->wanted = std::move(wanted);
      res->have = std::move(have);
      res->set = true;
      res->busy = false;
    });
    return;
  }
  std::set<std::string> wanted;
  std::map<std::string, uint64_t> have;
  scanMedia(cfg_.folder, rels, [this](const std::string& rel) { return membersOf(rel); }, keep, wanted, have);
  applyScan(wanted, have);
}

void Session::applyScan(const std::set<std::string>& wanted, const std::map<std::string, uint64_t>& have) {
  for (const auto& w : wanted)
    if (!incoming_.count(w)) {
      Incoming inc;
      if (auto it = have.find(w); it != have.end()) inc.have = it->second;
      incoming_[w] = inc;
    }
  for (auto it = incoming_.begin(); it != incoming_.end();)
    it = wanted.count(it->first) || it->second.verifying ? std::next(it) : incoming_.erase(it);
}

void Session::requestFiles() {
  for (auto& [name, inc] : incoming_) {
    if (inc.failed || inc.verifying) continue;
    if (inc.askedAt >= 0 && now_ - inc.askedAt < 10.0) continue;
    // round robin over connected peers
    std::vector<SiteId> conn;
    for (const auto& [s, pv] : peers_)
      if (pv.connected) conn.push_back(s);
    if (conn.empty()) continue;
    size_t k = 0;
    for (size_t i = 0; i < conn.size(); ++i)
      if (conn[i] == inc.from) k = (i + 1) % conn.size();
    inc.from = conn[k];
    inc.askedAt = now_;
    Message m;
    m.head.object["m"] = Json::makeString("fwant");
    m.head.object["f"] = Json::makeString(name);
    m.head.object["off"] = Json::makeNumber(static_cast<double>(inc.have));
    send(inc.from, kStreamBulk, m);
  }
}

void Session::onFileWant(SiteId from, const Message& m) {
  const std::string name = m.head.text("f");
  if (!safeAudioName(name)) return;
  std::error_code ec;
  const std::string p = localPath(name);
  if (!sendable(p)) {
    Message r;
    r.head.object["m"] = Json::makeString("fnone");
    r.head.object["f"] = Json::makeString(name);
    send(from, kStreamBulk, r);
    return;
  }
  Outgoing o;
  o.to = from;
  o.name = name;
  o.size = fs::file_size(p, ec);
  o.offset = std::min<uint64_t>(static_cast<uint64_t>(std::max(0.0, m.head.num("off", 0))), o.size);
  // one transfer per (peer, file)
  for (auto& x : outgoing_)
    if (x.to == from && x.name == name) {
      x.offset = o.offset;
      return;
    }
  outgoing_.push_back(o);
}

void Session::pumpFileSends() {
  size_t budget = fileBudget;  // per frame
  while (!outgoing_.empty() && budget > 0) {
    const size_t chunkSize = std::min(kFileChunk, budget);
    Outgoing& o = outgoing_.front();
    if (bulkQueuedFn && bulkQueuedFn(o.to) > (1u << 20)) {
      // this peer's link is full: try the next transfer
      if (outgoing_.size() > 1) {
        outgoing_.push_back(o);
        outgoing_.pop_front();
      }
      break;
    }
    std::ifstream f(localPath(o.name), std::ios::binary);
    if (!f || !sendable(localPath(o.name))) {
      outgoing_.pop_front();
      continue;
    }
    f.seekg(static_cast<std::streamoff>(o.offset));
    std::string chunk(chunkSize, '\0');
    f.read(&chunk[0], static_cast<std::streamsize>(chunk.size()));
    chunk.resize(static_cast<size_t>(f.gcount()));
    Message m;
    m.head.object["m"] = Json::makeString("fdata");
    m.head.object["f"] = Json::makeString(o.name);
    m.head.object["off"] = Json::makeNumber(static_cast<double>(o.offset));
    m.head.object["total"] = Json::makeNumber(static_cast<double>(o.size));
    m.bin = std::move(chunk);
    const size_t n = m.bin.size();
    send(o.to, kStreamBulk, m);
    o.offset += n;
    budget = budget > n ? budget - n : 0;
    if (n == 0 || o.offset >= o.size) outgoing_.pop_front();
  }
}

void Session::onFileData(SiteId from, const Message& m) {
  const std::string name = m.head.text("f");
  auto it = incoming_.find(name);
  if (it == incoming_.end() || !safeAudioName(name)) return;
  Incoming& inc = it->second;
  if (inc.verifying) return;
  const uint64_t off = static_cast<uint64_t>(std::max(0.0, m.head.num("off", 0)));
  inc.total = static_cast<uint64_t>(std::max(0.0, m.head.num("total", 0)));
  inc.from = from;
  inc.askedAt = now_;
  std::error_code ec;
  const fs::path pdir = fs::path(cfg_.folder) / kDir / "partial";
  if (fs::path(name).extension() == ".glstate" && (inc.total > kMaxStateFileBytes || off + m.bin.size() > kMaxStateFileBytes)) {
    // k078-collabplug: a plugin state over the limit is refused (never written here)
    fs::remove(pdir / (fs::path(name).filename().string() + ".part"), ec);
    inc.failed = true;
    return;
  }
  fs::create_directories(pdir, ec);
  const fs::path part = pdir / (fs::path(name).filename().string() + ".part");
  const uint64_t have = fs::exists(part, ec) ? fs::file_size(part, ec) : 0;
  if (off != have) {
    inc.have = have;
    return;  // out of step (a resend from an older request): the next request resumes at `have`
  }
  {
    std::ofstream f(part, std::ios::binary | std::ios::app);
    f.write(m.bin.data(), static_cast<std::streamsize>(m.bin.size()));
  }
  inc.have = have + m.bin.size();
  if (inc.total > 0 && inc.have >= inc.total) finishFile(name);
}

void Session::finishFile(const std::string& name) {
  auto it = incoming_.find(name);
  if (it == incoming_.end()) return;
  Incoming& inc = it->second;
  std::error_code ec;
  const fs::path part = fs::path(cfg_.folder) / kDir / "partial" / (fs::path(name).filename().string() + ".part");
  const std::string stem = fs::path(name).filename().string().substr(0, 64);
  const std::string h = update::sha256File(part.string());
  if (h != stem || (inc.total && fs::file_size(part, ec) != inc.total)) {
    fs::remove(part, ec);
    inc.have = 0;
    inc.askedAt = -1;
    if (++inc.tries >= 3) {
      inc.failed = true;
      // a notice, never an alert sound: it comes from a collaborator's file, not from what you did
      if (onNotice) onNotice(i18n::tr("A file of the project arrived damaged three times and was not used") + std::string(": ") + name, false);
    }
    return;
  }
  const std::string dst = localPath(name);
  fs::create_directories(fs::path(dst).parent_path(), ec);
  fs::rename(part, dst, ec);
  if (ec) {
    fs::copy_file(part, dst, fs::copy_options::overwrite_existing, ec);
    fs::remove(part, ec);
  }
  incoming_.erase(it);
  sampleCache().forget(dst);
  if (fs::path(name).extension() == ".glstate") {  // k078-collabplug: a plugin's state arrived: it loads now
    dirty_.full = true;
    remoteDirty_ = true;
  }
}

}  // namespace gl::collab
