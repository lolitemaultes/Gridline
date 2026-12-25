// Gridline - "scribe" pack: where Scribe's audio sounds in the song. The clip window's time map (source
// seconds <-> song ticks, as the engine plays the clip) and the Scribe instrument's parameters for a clip
// sent to it ("Send to Scribe"). Shared by the editor and the tests; no interface code.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>
#include "../../core/Automation.h"
#include "../../core/ClipRate.h"
#include "../../core/Song.h"
#include "../../engine/ClipOps.h"
#include "scribe.h"

namespace gl::packs::scribe {

// Source seconds <-> song ticks: for a clip as the engine plays it (its start, source start, speed, or its
// tempo sync), for the instrument from its start beat and offset (speed 1).
struct SongTime {
  TempoMap map;
  double startTick = 0, sourceStart = 0, speed = 1;
  double secPerTick = 0;  // > 0: a tempo-synced clip (source seconds per tick, whatever the song tempo)
  double tickOf(double sec) const {
    if (secPerTick > 0) return startTick + (sec - sourceStart) / secPerTick;
    return map.tickAtSeconds(map.secondsAt(startTick) + (sec - sourceStart) / speed);
  }
  double secOf(double tick) const {
    if (secPerTick > 0) return sourceStart + (tick - startTick) * secPerTick;
    return sourceStart + (map.secondsAt(tick) - map.secondsAt(startTick)) * speed;
  }
};

inline SongTime clipTime(const Song& s, const Clip& c) {
  SongTime t;
  t.map.build(s);
  t.startTick = static_cast<double>(c.start);
  t.sourceStart = clipSourceStart(s, c);
  if (const Channel* ch = s.channel(c.source)) {
    const ClipRate r = clipRate(*ch, c);  // (the engine's own mapping, as engine/ClipOps clipSourceAt follows it)
    if (c.syncBpm > 0) t.secPerTick = 60.0 / (c.syncBpm * std::max(1, s.ppq)) / std::max(1e-6, r.timeFactor);
    else t.speed = r.speed > 1e-6 ? r.speed : 1.0;
  }
  return t;
}

inline SongTime pluginTime(const Song& s, double startBeat, double offset) {
  SongTime t;
  t.map.build(s);
  t.startTick = startBeat * std::max(1, s.ppq);
  t.sourceStart = offset;
  return t;
}

// "Send to Scribe": the instrument's start beat, audio offset and audio end for clip `c`, so it plays the
// clip's part of the file (trimmed at either end) where the clip plays it. Scribe plays the file at its own
// rate: a stretched, pitched or tempo-synced clip ends where the engine would have reached in the file.
inline void sendParams(const Song& s, const Clip& c, std::vector<float>& params) {
  if (params.size() < static_cast<size_t>(PCount)) params.resize(PCount, 0.f);
  TempoMap map;
  map.build(s);
  const double from = clipSourceStart(s, c);
  double to = clipSourceAt(s, c, map, static_cast<double>(c.start + c.length));
  if (c.audioEnd > from && !c.loop) to = std::min(to, c.audioEnd);  // (a clip longer than its audio window stops at the window's end)
  params[PStartBeat] = static_cast<float>(static_cast<double>(c.start) / std::max(1, s.ppq));
  params[POffset] = static_cast<float>(from);
  params[PEnd] = to > from ? static_cast<float>(to) : 0.f;
  // 0.8.0: the clip's fades (ms) and gain (dB) go with it
  params[PFadeIn] = static_cast<float>(std::clamp(c.fadeIn * 1000.0, 0.0, 10000.0));
  params[PFadeOut] = static_cast<float>(std::clamp(c.fadeOut * 1000.0, 0.0, 10000.0));
  params[PLevel] = c.gain > 0.f ? static_cast<float>(std::clamp(20.0 * std::log10(static_cast<double>(c.gain)), -24.0, 12.0)) : -24.f;
}

// 0.8.0: the indices sendParams sets (what a clip sent to Scribe carries).
inline constexpr int kSendParams[] = {PLevel, PStartBeat, POffset, PEnd, PFadeIn, PFadeOut};

// 0.8.0: a clip Scribe can play as it is (it plays the file forwards at its own rate): no stretch, pitch, speed,
// reverse, loop or warp. Any other clip is consolidated to a file first.
inline bool plainRate(const Song& s, const Clip& c) {
  const Channel* ch = s.channel(c.source);
  if (!ch || c.reverse || c.loop || !c.warp.empty() || !c.layers.empty()) return false;
  const ClipRate r = clipRate(*ch, c);
  if (std::fabs(r.pitch - 1.0) > 1e-6) return false;
  if (c.syncBpm > 0) {  // (synced: plain only while the song keeps the tempo it was made at)
    TempoMap map;
    map.build(s);
    const double tStart = map.secondsAt(static_cast<double>(c.start)), tEnd = map.secondsAt(static_cast<double>(c.start + c.length));
    const double src = clipSourceAt(s, c, map, static_cast<double>(c.start + c.length)) - clipSourceStart(s, c);
    return tEnd > tStart && std::fabs(src / (tEnd - tStart) - 1.0) < 1e-4;
  }
  return std::fabs(r.speed - 1.0) < 1e-6;
}

}  // namespace gl::packs::scribe
