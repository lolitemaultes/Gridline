// Gridline - K-94 V1: the song's video as project data (see VideoTrack.h).
#include "VideoTrack.h"
#include "ClampSafe.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace gl {
namespace {

// 100 days at 60 frames a second; with kMaxDen no product of a frame, a sample rate and a rate's divisor leaves 64 bits.
constexpr int64_t kMaxFrames = int64_t{1} << 29;
constexpr double kMaxDen = 10000;
constexpr int64_t kMaxBytes = int64_t{1} << 52;

Json flagOf(bool b) {
  Json j;
  j.type = Json::Type::Bool;
  j.boolean = b;
  return j;
}

bool same(const tc::Rate& a, const tc::Rate& b) { return a.num == b.num && a.den == b.den && a.drop == b.drop; }

int64_t whole(const Json& j, const char* key, int64_t lo, int64_t hi, int64_t fallback = 0) {
  const double v = j.num(key, static_cast<double>(fallback));
  if (!std::isfinite(v)) return fallback;
  return static_cast<int64_t>(clampSafe(std::floor(v), static_cast<double>(lo), static_cast<double>(hi)));
}

bool yes(const Json& j, const char* key, bool fallback) {
  const Json* b = j.find(key);
  return b && b->is(Json::Type::Bool) ? b->boolean : fallback;
}

void rateToJson(Json& j, const tc::Rate& r) {
  Json f = Json::makeArray();
  f.array.push_back(Json::makeNumber(static_cast<double>(r.num)));
  f.array.push_back(Json::makeNumber(static_cast<double>(r.den)));
  j.object["fps"] = std::move(f);
  if (r.drop) j.object["dropFrame"] = flagOf(true);
}

// A rate from 1 to 1000 frames a second, else 24.
tc::Rate rateFromJson(const Json& j) {
  tc::Rate r{24, 1, false};
  if (const Json* f = j.find("fps"); f && f->is(Json::Type::Array) && f->array.size() == 2 && f->array[0].is(Json::Type::Number) && f->array[1].is(Json::Type::Number)) {
    const double n = f->array[0].number, d = f->array[1].number;
    if (n >= 1 && d >= 1 && d <= kMaxDen && n / d >= 1 && n / d <= 1000) r.num = static_cast<int64_t>(n), r.den = static_cast<int64_t>(d);
  }
  r.drop = yes(j, "dropFrame", false) && tc::dropAllowed(r);
  return r;
}

// The file name alone, whichever system wrote the path.
std::string nameOf(const std::string& path) {
  const size_t at = path.find_last_of("/\\");
  return at == std::string::npos ? path : path.substr(at + 1);
}

}  // namespace

bool VideoSource::operator==(const VideoSource& o) const {
  return path == o.path && name == o.name && size == o.size && fingerprint == o.fingerprint && width == o.width && height == o.height && same(rate, o.rate) &&
         frames == o.frames && tcStart == o.tcStart && sounds == o.sounds;
}
bool SongVideo::operator==(const SongVideo& o) const {
  return sources == o.sources && active == o.active && startFrame == o.startFrame && locked == o.locked && muted == o.muted && gainDb == o.gainDb && sound == o.sound &&
         inExports == o.inExports;
}
bool SongTimecode::operator==(const SongTimecode& o) const { return set == o.set && (!set || (same(rate, o.rate) && startFrame == o.startFrame)); }

const VideoSound* SongVideo::heard() const {
  const VideoSource* s = shown();
  return s && sound >= 0 && sound < static_cast<int>(s->sounds.size()) ? &s->sounds[static_cast<size_t>(sound)] : nullptr;
}

namespace video {

int64_t sampleOf(const SongVideo& v, int64_t frame, int64_t sampleRate) {
  const VideoSource* s = v.shown();
  if (!s) return 0;
  const int64_t at = frame + v.startFrame;
  if (at >= 0) return tc::sampleAtFrame(s->rate, at, sampleRate);
  // ceil(at * sampleRate * den / num) below zero: minus the floor of the positive one
  return -(-at * sampleRate * s->rate.den / s->rate.num);
}

int64_t frameAt(const SongVideo& v, int64_t sample, int64_t sampleRate) {
  const VideoSource* s = v.shown();
  if (!s || sampleRate <= 0) return -1;
  int64_t at = 0;
  if (sample >= 0) at = tc::frameAtSample(s->rate, sample, sampleRate);
  else {  // floor of a negative
    const int64_t n = -sample * s->rate.num, d = sampleRate * s->rate.den;
    at = -((n + d - 1) / d);
  }
  const int64_t f = at - v.startFrame;
  return f >= 0 && f < s->frames ? f : -1;
}

Json toJson(const SongVideo& v) {
  Json j = Json::makeObject();
  Json list = Json::makeArray();
  for (const VideoSource& s : v.sources) {
    Json o = Json::makeObject();
    if (!s.path.empty()) o.object["path"] = Json::makeString(s.path);
    o.object["name"] = Json::makeString(s.name);
    o.object["size"] = Json::makeNumber(static_cast<double>(s.size));
    o.object["fingerprint"] = Json::makeString(s.fingerprint);
    o.object["width"] = Json::makeNumber(s.width);
    o.object["height"] = Json::makeNumber(s.height);
    rateToJson(o, s.rate);
    o.object["frames"] = Json::makeNumber(static_cast<double>(s.frames));
    if (s.tcStart) o.object["timecode"] = Json::makeNumber(static_cast<double>(s.tcStart));
    if (!s.sounds.empty()) {
      Json snd = Json::makeArray();
      for (const VideoSound& a : s.sounds) {
        Json e = Json::makeObject();
        if (!a.name.empty()) e.object["name"] = Json::makeString(a.name);
        e.object["channels"] = Json::makeNumber(a.channels);
        e.object["rate"] = Json::makeNumber(a.rate);
        snd.array.push_back(std::move(e));
      }
      o.object["sounds"] = std::move(snd);
    }
    list.array.push_back(std::move(o));
  }
  j.object["sources"] = std::move(list);
  if (v.active) j.object["active"] = Json::makeNumber(v.active);
  if (v.startFrame) j.object["start"] = Json::makeNumber(static_cast<double>(v.startFrame));
  if (v.locked) j.object["locked"] = flagOf(true);
  if (v.muted) j.object["muted"] = flagOf(true);
  if (v.gainDb != 0) j.object["gain"] = Json::makeNumber(static_cast<double>(v.gainDb));
  if (v.sound) j.object["sound"] = Json::makeNumber(v.sound);
  if (v.inExports) j.object["inExports"] = flagOf(true);
  return j;
}

SongVideo fromJson(const Json& j) {
  SongVideo v;
  if (const Json* list = j.find("sources"); list && list->is(Json::Type::Array))
    for (const Json& o : list->array) {
      if (v.sources.size() >= kMaxSources || !o.is(Json::Type::Object)) continue;
      VideoSource s;
      s.path = o.text("path");
      s.name = o.text("name");
      if (s.name.empty()) s.name = nameOf(s.path);
      if (s.name.empty()) continue;
      s.size = whole(o, "size", 0, kMaxBytes);
      s.fingerprint = o.text("fingerprint");
      s.width = static_cast<int>(whole(o, "width", 0, kMaxSide));
      s.height = static_cast<int>(whole(o, "height", 0, kMaxSide));
      s.rate = rateFromJson(o);
      s.frames = whole(o, "frames", 0, kMaxFrames);
      s.tcStart = whole(o, "timecode", 0, kMaxFrames);
      if (const Json* snd = o.find("sounds"); snd && snd->is(Json::Type::Array))
        for (const Json& e : snd->array) {
          if (s.sounds.size() >= kMaxSounds || !e.is(Json::Type::Object)) continue;
          VideoSound a;
          a.name = e.text("name");
          a.channels = static_cast<int>(whole(e, "channels", 1, kMaxChannels, 2));
          a.rate = static_cast<int>(whole(e, "rate", 1000, 768000, 48000));
          s.sounds.push_back(std::move(a));
        }
      v.sources.push_back(std::move(s));
    }
  if (v.sources.empty()) return SongVideo{};
  v.active = static_cast<int>(whole(j, "active", 0, static_cast<int64_t>(v.sources.size()) - 1));
  v.startFrame = whole(j, "start", -kMaxFrames, kMaxFrames);
  v.locked = yes(j, "locked", false);
  v.muted = yes(j, "muted", false);
  if (const double g = j.num("gain", 0); std::isfinite(g)) v.gainDb = static_cast<float>(std::clamp(g, static_cast<double>(kMinGainDb), static_cast<double>(kMaxGainDb)));
  v.sound = static_cast<int>(whole(j, "sound", 0, std::max<int64_t>(0, static_cast<int64_t>(v.shown()->sounds.size()) - 1)));
  v.inExports = yes(j, "inExports", false);
  return v;
}

Json toJson(const SongTimecode& t) {
  Json j = Json::makeObject();
  rateToJson(j, t.rate);
  if (t.startFrame) j.object["start"] = Json::makeNumber(static_cast<double>(t.startFrame));
  return j;
}

SongTimecode fromJson(const Json& j, const SongTimecode& unset) {
  if (!j.is(Json::Type::Object)) return unset;
  SongTimecode t;
  t.set = true;
  t.rate = rateFromJson(j);
  t.startFrame = whole(j, "start", 0, kMaxFrames);
  return t;
}

void dropFolders(SongVideo& v) {
  for (VideoSource& s : v.sources) s.path.clear();
}

void keepPlaces(SongVideo& in, const SongVideo& here) {
  for (VideoSource& s : in.sources) {
    s.path.clear();
    for (const VideoSource& h : here.sources)
      if (!h.path.empty() && !s.fingerprint.empty() && h.fingerprint == s.fingerprint) {
        s.path = h.path;
        break;
      }
  }
}

std::string difference(const SongVideo& a, const SongVideo& b) {
  if (a == b) return {};
  const VideoSource *va = a.shown(), *vb = b.shown();
  if (!va && vb) return "video added";
  if (va && !vb) return "video removed";
  if (va && vb && (va->fingerprint != vb->fingerprint || va->name != vb->name)) return "another video";
  if (const int64_t d = b.startFrame - a.startFrame; d != 0)
    return std::string("video moved by ") + (d > 0 ? "+" : "") + std::to_string(d) + (d == 1 || d == -1 ? " frame" : " frames");
  if (a.muted != b.muted) return b.muted ? "video muted" : "video unmuted";
  if (a.gainDb != b.gainDb) {
    if (b.gainDb <= kMinGainDb) return "video volume silent";
    char t[48];
    std::snprintf(t, sizeof t, "video volume %+.1f dB", static_cast<double>(b.gainDb));
    return t;
  }
  if (a.sound != b.sound) {
    const VideoSound* h = b.heard();
    return "video sound " + (h && !h->name.empty() ? "\"" + h->name + "\"" : std::to_string(b.sound + 1));
  }
  if (a.inExports != b.inExports) return b.inExports ? "video sound in exports" : "video sound left out of exports";
  return "video settings";
}

}  // namespace video
}  // namespace gl
