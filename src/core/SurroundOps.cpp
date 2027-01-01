// Gridline — K-480 surround edits (see SurroundOps.h).
#include "SurroundOps.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include "ClampSafe.h"
#include "Document.h"
#include "I18n.h"
#include "StageMap.h"
#include "StageRoomOps.h"

namespace gl::surround {

const char* layoutKey(SurroundLayout l) {
  switch (l) {
    case SurroundLayout::S51: return "5.1";
    case SurroundLayout::S71: return "7.1";
    default: return "off";
  }
}

SurroundLayout layoutOfKey(const std::string& key) {
  if (key == "5.1") return SurroundLayout::S51;
  if (key == "7.1") return SurroundLayout::S71;
  return SurroundLayout::Off;
}

double wrapDeg(double a) {
  if (!std::isfinite(a)) return 0.0;
  double r = std::fmod(a + 180.0, 360.0);
  if (r < 0) r += 360.0;
  return r - 180.0;
}

double arcDelta(double from, double to) { return wrapDeg(to - from); }

double arcLerp(double from, double to, double x) { return wrapDeg(from + arcDelta(from, to) * x); }

std::string directionWords(double az) {
  const long r = std::lround(std::fabs(wrapDeg(az)));
  if (r == 0) return "in front";
  if (r >= 180) return "behind";
  return std::to_string(r) + "\xC2\xB0 " + (wrapDeg(az) > 0 ? "right" : "left");
}

std::string angleCode(double az) {
  const double w = wrapDeg(az);
  const long r = std::lround(std::fabs(w));
  if (r == 0) return "C";
  if (r >= 180) return "180";
  return (w > 0 ? "R" : "L") + std::to_string(r);
}

int seedFromPan(Song& s) {
  int n = 0;
  for (size_t i = 1; i < s.mixer.size(); ++i) {  // [0] is the master: never placed
    MixerTrack& m = s.mixer[i];
    if (m.placed) continue;
    ++n;
    if (roomops::isSpaceTrack(s, m.id)) {
      placeSpaceTrack(m);
      continue;
    }
    m.az = static_cast<float>(clampSafe(static_cast<double>(m.pan), -1.0, 1.0) * kSeedDegPerPan);
    m.placed = true;
    if (m.stereoSep <= -1.0f) m.spread = 0.0f;  // a mono track: one point
  }
  return n;
}

void placeSpaceTrack(MixerTrack& m) {
  m.az = kSpaceAz;
  m.spread = kSpaceSpread;
  m.placed = true;
}

bool setLayout(Document& d, SurroundLayout layout) {
  if (d.song().surround.layout == layout) return false;
  const std::string label = layout == SurroundLayout::Off ? std::string("Surround off") : std::string("Surround: ") + layoutKey(layout);
  d.editSong(label, [layout](Song& s) {
    s.surround.layout = layout;
    if (layout != SurroundLayout::Off) seedFromPan(s);
  });
  return true;
}

// The insert track `id` (never the master), or -1.
static int insertIndex(const Song& s, ObjectId id) {
  const int i = s.mixerIndex(id);
  return i >= 1 ? i : -1;
}

bool place(Document& d, ObjectId track, double az, double depth) {
  const int i = insertIndex(d.song(), track);
  if (i < 0 || !std::isfinite(az) || !std::isfinite(depth)) return false;
  const MixerTrack& m = d.song().mixer[static_cast<size_t>(i)];
  const float a = static_cast<float>(az >= -180.0 && az <= 180.0 ? az : wrapDeg(az));
  const float dp = static_cast<float>(clampSafe(depth, 0.0, 1.0));
  if (m.placed && m.az == a && m.depth == dp) return false;
  std::string far = i18n::contextFree(stage::distanceWord(dp));  // undo labels are English: drop the C_ context
  if (!far.empty()) far[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(far[0])));
  const std::string label = "Place " + mixerTrackName(d.song(), static_cast<size_t>(i)) + " " + directionWords(a) + ", " + far;
  return d.editMixerTrack(track, label, [a, dp](MixerTrack& t) {
    t.az = a;
    t.placed = true;
    t.depth = dp;
  });
}

bool setSurroundBus(Document& d, ObjectId track, bool on) {
  const int i = insertIndex(d.song(), track);
  if (i < 0 || d.song().mixer[static_cast<size_t>(i)].sbus == on) return false;
  const std::string name = mixerTrackName(d.song(), static_cast<size_t>(i));
  return d.editMixerTrack(track, "Make " + name + (on ? " a surround bus" : " a stereo track"), [on](MixerTrack& t) { t.sbus = on; });
}

bool setSubSend(Document& d, ObjectId track, double level) {
  const int i = insertIndex(d.song(), track);
  if (i < 0 || !std::isfinite(level)) return false;
  const float v = static_cast<float>(clampSafe(level, 0.0, 1.0));
  if (d.song().mixer[static_cast<size_t>(i)].sub == v) return false;
  return d.editMixerTrack(track, "Sub send: " + mixerTrackName(d.song(), static_cast<size_t>(i)), [v](MixerTrack& t) { t.sub = v; });
}

bool setFileFolded(Document& d, const std::string& path, bool on) {
  if (path.empty() || d.song().surround.folds(path) == on) return false;
  std::string name = path;  // the file's own name for the label
  if (const auto slash = name.find_last_of("/\\"); slash != std::string::npos) name = name.substr(slash + 1);
  d.editSong(on ? "Fold " + name + " to stereo" : "Play " + name + " as its front pair", [&path, on](Song& s) {
    auto& v = s.surround.foldFiles;
    const auto at = std::lower_bound(v.begin(), v.end(), path);
    if (on)
      v.insert(at, path);
    else if (at != v.end() && *at == path)
      v.erase(at);
  });
  return true;
}

}  // namespace gl::surround
