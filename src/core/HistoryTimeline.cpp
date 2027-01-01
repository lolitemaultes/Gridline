// Gridline — K-98: Project History Timeline & Named Checkpoints.
#include "HistoryTimeline.h"
#include "HeldFeatures.h"
#include "ProjectInterop.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <ctime>
#include "Json.h"
#include "Project.h"

namespace gl::history {

namespace {

std::string toLower(const std::string& s) {
  std::string out = s;
  for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return out;
}

bool containsAny(const std::string& hay, std::initializer_list<const char*> needles) {
  for (const char* n : needles) {
    if (hay.find(n) != std::string::npos) return true;
  }
  return false;
}

std::string signedCount(int delta, const char* singular, const char* plural) {
  char buf[64];
  const int mag = delta < 0 ? -delta : delta;
  std::snprintf(buf, sizeof buf, "%+d %s", delta, mag == 1 ? singular : plural);
  return buf;
}

std::string formatBpm(double bpm) {
  char buf[32];
  if (std::fabs(bpm - std::round(bpm)) < 0.05) {
    std::snprintf(buf, sizeof buf, "%.0f", std::round(bpm));
  } else {
    std::snprintf(buf, sizeof buf, "%.1f", bpm);
  }
  return buf;
}

bool gmtimeSafe(std::time_t t, std::tm& out) {
#if defined(_WIN32)
  return gmtime_s(&out, &t) == 0;
#else
  return gmtime_r(&t, &out) != nullptr;
#endif
}

bool localtimeSafe(std::time_t t, std::tm& out) {
#if defined(_WIN32)
  return localtime_s(&out, &t) == 0;
#else
  return localtime_r(&t, &out) != nullptr;
#endif
}

std::string makeCheckpointId(const std::string& iso) {
  static std::atomic<uint64_t> seq{1};
  std::string digits;
  for (char c : iso) {
    if (c >= '0' && c <= '9') digits += c;
  }
  if (digits.size() > 14) digits.resize(14);
  if (digits.empty()) digits = "0";
  return "cp-" + digits + "-" + std::to_string(seq.fetch_add(1, std::memory_order_relaxed));
}

}  // namespace

const char* domainName(Domain d) {
  switch (d) {
    case Domain::All: return "All";
    case Domain::Checkpoints: return "Checkpoints";
    case Domain::Notes: return "Notes";
    case Domain::Clips: return "Clips";
    case Domain::Mixer: return "Mixer";
    case Domain::Plugins: return "Plugins";
    case Domain::Project: return "Project";
    case Domain::Count: break;
  }
  return "Project";
}

Domain classifyEditLabel(const std::string& label) {
  const std::string low = toLower(label);
  if (containsAny(low, {"checkpoint"})) return Domain::Checkpoints;
  if (containsAny(low, {"note", "step", "piano", "chord", "bend", "vibrato", "quantize", "transpose", "strum", "arp",
                        "velocity", "scale", "pattern", "expression", "pressure", "timbre"}))
    return Domain::Notes;
  if (containsAny(low, {"clip", "playlist", "arrangement", "marker", "fade", "warp", "take", "region", "scene", "chop",
                        "slice", "crossfade"}))
    return Domain::Clips;
  if (containsAny(low, {"mixer", "send", "fader", "pan", "mute", "solo", "stage", "route", "volume", "strip", "insert",
                        "master", "bus", "aux", "arm", "monitor", "room"}))
    return Domain::Mixer;
  if (containsAny(low, {"plugin", "channel", "slot", "preset", "effect", "parameter", "lfo", "synth", "sampler",
                        "macro", "mod link", "controller", "instrument", "fx"}))
    return Domain::Plugins;
  return Domain::Project;
}

SongStats songStats(const Song& song) {
  SongStats st;
  st.channels = static_cast<int>(song.channels.size());
  st.patterns = static_cast<int>(song.patterns.size());
  st.clips = static_cast<int>(song.playlist.size());
  st.tempo = song.tempo;
  for (const auto& pat : song.patterns) {
    for (const auto& kv : pat.notes) st.notes += static_cast<int>(kv.second.size());
    for (const auto& kv : pat.steps) {
      for (uint8_t v : kv.second) {
        if (v > 0) ++st.notes;
      }
    }
  }
  for (const auto& m : song.mixer) {
    for (const auto& sl : m.slots) {
      if (!sl.plugin.empty()) ++st.effects;
    }
  }
  return st;
}

std::string diffSummary(const Song& a, const Song& b) {
  const SongStats sa = songStats(a);
  const SongStats sb = songStats(b);
  std::vector<std::string> parts;
  if (const int dc = sb.channels - sa.channels; dc != 0) parts.push_back(signedCount(dc, "channel", "channels"));
  if (const int dp = sb.patterns - sa.patterns; dp != 0) parts.push_back(signedCount(dp, "pattern", "patterns"));
  if (const int dn = sb.notes - sa.notes; dn != 0) parts.push_back(signedCount(dn, "note", "notes"));
  if (std::fabs(sb.tempo - sa.tempo) >= 0.05) {
    parts.push_back("tempo " + formatBpm(sa.tempo) + " -> " + formatBpm(sb.tempo) + " BPM");
  }
  if (a.timeSigNum != b.timeSigNum || a.timeSigDen != b.timeSigDen) {
    parts.push_back("meter " + std::to_string(a.timeSigNum) + "/" + std::to_string(a.timeSigDen) + " -> " +
                    std::to_string(b.timeSigNum) + "/" + std::to_string(b.timeSigDen));
  }
  if (const int dcl = sb.clips - sa.clips; dcl != 0) parts.push_back(signedCount(dcl, "clip", "clips"));
  if (const int dfx = sb.effects - sa.effects; dfx != 0) parts.push_back(signedCount(dfx, "effect", "effects"));
  if (a.mixer.size() != b.mixer.size()) {
    const int dm = static_cast<int>(b.mixer.size()) - static_cast<int>(a.mixer.size());
    parts.push_back(signedCount(dm, "mixer track", "mixer tracks"));
  }
  if (a.automations.size() != b.automations.size()) {
    const int da = static_cast<int>(b.automations.size()) - static_cast<int>(a.automations.size());
    parts.push_back(signedCount(da, "automation clip", "automation clips"));
  }
  if (std::string v = held::video() ? video::difference(a.video, b.video) : std::string(); !v.empty()) parts.push_back(std::move(v));  // K-94
  if (held::video() && a.timecode != b.timecode) parts.push_back("song timecode");
  if (parts.empty()) {
    Song ca = a, cb = b;
    ca.historyCheckpoints.clear();
    cb.historyCheckpoints.clear();
    if (ca == cb) return "No differences";
    return "Parameter or property edits";
  }
  std::string out;
  for (size_t i = 0; i < parts.size(); ++i) {
    if (i > 0) out += ", ";
    out += parts[i];
  }
  return out;
}

std::string currentTimestampIso() {
  const std::time_t now = std::time(nullptr);
  std::tm tm{};
  if (!gmtimeSafe(now, tm)) return "1970-01-01T00:00:00Z";
  char buf[80];
  std::snprintf(buf, sizeof buf, "%04d-%02d-%02dT%02d:%02d:%02dZ", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                tm.tm_hour, tm.tm_min, tm.tm_sec);
  return buf;
}

std::string formatTimeShort(int64_t epochSec) {
  if (epochSec <= 0) return "--:--:--";
  const std::time_t t = static_cast<std::time_t>(epochSec);
  std::tm tm{};
  if (!localtimeSafe(t, tm) && !gmtimeSafe(t, tm)) return "--:--:--";
  char buf[16];
  std::snprintf(buf, sizeof buf, "%02d:%02d:%02d", tm.tm_hour, tm.tm_min, tm.tm_sec);
  return buf;
}

std::string formatTimestampDisplay(const std::string& iso) {
  if (iso.size() >= 19 && iso[10] == 'T') {
    return iso.substr(0, 10) + " " + iso.substr(11, 8);
  }
  return iso;
}

HistoryCheckpoint captureCheckpoint(const Song& song, const std::string& name, const std::string& timestampIso) {
  HistoryCheckpoint cp;
  cp.timestampIso = timestampIso.empty() ? currentTimestampIso() : timestampIso;
  cp.id = makeCheckpointId(cp.timestampIso);
  cp.name = name.empty() ? "Checkpoint" : name;

  Song clean = song;
  clean.historyCheckpoints.clear();
  const SongStats st = songStats(clean);
  cp.channelCount = st.channels;
  cp.patternCount = st.patterns;
  cp.clipCount = st.clips;
  cp.noteCount = st.notes;
  cp.snapshot = std::make_shared<const std::string>(jsonCompact(songToJson(clean, false)));

  char sum[160];
  std::snprintf(sum, sizeof sum, "%d ch · %d pat · %d %s · %d %s · %s BPM", st.channels, st.patterns, st.clips,
                st.clips == 1 ? "clip" : "clips", st.notes, st.notes == 1 ? "note" : "notes", formatBpm(st.tempo).c_str());  // count-ok: a checkpoint's stored summary (English data), one/many already
  cp.summary = sum;
  return cp;
}

bool decodeCheckpointSong(const HistoryCheckpoint& cp, Song& out, std::string* err) {
  if (cp.snapshotJson().empty()) {
    if (err) *err = "checkpoint snapshot is empty";
    return false;
  }
  Json j;
  if (!jsonParse(cp.snapshotJson(), j)) {
    if (err) *err = "checkpoint snapshot is not valid JSON";
    return false;
  }
  return songFromJson(j, out, err);
}

bool saveCheckpoint(Document& doc, const std::string& name, const std::string& timestampIso) {
  HistoryCheckpoint cp = captureCheckpoint(doc.song(), name, timestampIso);
  const std::string label = "save checkpoint: " + cp.name;  // (before the lambda takes cp: argument order is unspecified)
  doc.editSong(label, [cp = std::move(cp)](Song& s) mutable {
    s.historyCheckpoints.push_back(std::move(cp));
  });
  return true;
}

bool restoreCheckpoint(Document& doc, const std::string& checkpointId, std::string* err, const std::string& projectFolder) {
  const auto& cps = doc.song().historyCheckpoints;
  auto it = std::find_if(cps.begin(), cps.end(), [&](const HistoryCheckpoint& c) { return c.id == checkpointId; });
  if (it == cps.end()) {
    if (err) *err = "checkpoint not found";
    return false;
  }
  Song restored;
  if (!decodeCheckpointSong(*it, restored, err)) return false;
  resolveRelativePaths(restored, projectFolder);
  const Document::PastLocks whole(doc);  // K-581
  const std::string label = "restore checkpoint: " + it->name;
  doc.editSong(label, [restored = std::move(restored)](Song& s) mutable {
    auto kept = std::move(s.historyCheckpoints);
    if (restored.flOrigin.empty()) restored.flOrigin = std::move(s.flOrigin);  // K-566 (a checkpoint does not hold it)
    s = std::move(restored);
    s.historyCheckpoints = std::move(kept);
  });
  return true;
}

bool deleteCheckpoint(Document& doc, const std::string& checkpointId) {
  const auto& cps = doc.song().historyCheckpoints;
  auto it = std::find_if(cps.begin(), cps.end(), [&](const HistoryCheckpoint& c) { return c.id == checkpointId; });
  if (it == cps.end()) return false;
  const std::string label = "delete checkpoint: " + it->name;
  doc.editSong(label, [&checkpointId](Song& s) {
    s.historyCheckpoints.erase(
        std::remove_if(s.historyCheckpoints.begin(), s.historyCheckpoints.end(),
                       [&](const HistoryCheckpoint& c) { return c.id == checkpointId; }),
        s.historyCheckpoints.end());
  });
  return true;
}

namespace {
std::atomic<uint64_t> gTimelineBuilds{0};
}  // namespace

uint64_t sessionTimelineBuilds() { return gTimelineBuilds.load(std::memory_order_relaxed); }

std::vector<TimelineEntry> buildSessionTimeline(const Document& doc, Domain filter) {
  gTimelineBuilds.fetch_add(1, std::memory_order_relaxed);
  std::vector<TimelineEntry> out;
  const UndoStack& h = doc.history();
  const size_t n = h.size();
  const size_t pos = h.position();

  if (filter == Domain::All || filter == Domain::Checkpoints) {
    for (const auto& cp : doc.song().historyCheckpoints) {
      TimelineEntry e;
      e.isCheckpoint = true;
      e.undoIndex = ~size_t{0};
      e.label = cp.name;
      e.timestamp = formatTimestampDisplay(cp.timestampIso);
      e.checkpointId = cp.id;
      e.domain = Domain::Checkpoints;
      e.applied = true;
      e.current = false;
      out.push_back(std::move(e));
    }
  }

  if (filter != Domain::Checkpoints) {
    if (filter == Domain::All) {
      TimelineEntry start;
      start.isCheckpoint = false;
      start.undoIndex = 0;
      start.label = "Start of session";
      start.timestamp = "--:--:--";
      start.domain = Domain::Project;
      start.applied = true;
      start.current = (pos == 0);
      out.push_back(std::move(start));
    }
    for (size_t i = 0; i < n; ++i) {
      const std::string lbl = h.labelAt(i);
      const Domain dom = classifyEditLabel(lbl);
      if (filter != Domain::All && dom != filter) continue;
      TimelineEntry e;
      e.isCheckpoint = false;
      e.undoIndex = i + 1;
      e.label = lbl;
      e.timestamp = formatTimeShort(h.timestampAt(i));
      e.domain = dom;
      e.applied = (i < pos);
      e.current = (i + 1 == pos);
      out.push_back(std::move(e));
    }
  }
  return out;
}

}  // namespace gl::history
