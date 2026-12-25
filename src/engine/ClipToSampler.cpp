// Gridline - audio dropped on the channel rack becomes a Sampler channel (ClipToSampler.h).
#include "ClipToSampler.h"
#include <algorithm>
#include <cmath>
#include "../core/Automation.h"
#include "../core/ClipGain.h"
#include "../core/PluginParams.h"
#include "ClipOps.h"
#include "ClipSource.h"
#include "TimeStretch.h"
#include "../core/ClampSafe.h"

namespace gl::cliptosampler {

namespace {

float par(const PluginState& st, int i, float def) {
  return static_cast<size_t>(i) < st.params.size() && std::isfinite(st.params[static_cast<size_t>(i)]) ? st.params[static_cast<size_t>(i)] : def;
}
void set(PluginState& st, int i, double v) {
  if (static_cast<size_t>(i) >= st.params.size()) return;
  st.params[static_cast<size_t>(i)] = static_cast<float>(v);
}

// The sampler state a channel's instrument gives the new channel: its own when it is a Sampler,
// else a fresh Sampler holding the same file.
PluginState baseState(const Channel& src) {
  PluginState st;
  if (src.plugin.type == "gl.sampler") {
    st = src.plugin;
  } else {
    st = defaultPluginState("gl.sampler");
    st.data = src.plugin.data.substr(0, src.plugin.data.find('\n'));
  }
  normalizePluginState(st);
  return st;
}

}  // namespace

Window fileWindow(double a, double b, double seconds, bool reversed) {
  Window w;
  w.seconds = seconds;
  w.reversed = reversed;
  if (reversed) {  // the clip's window is mirrored over the file (ClipSource.h)
    w.start = std::max(0.0, seconds - b);
    w.end = std::max(0.0, seconds - a);
  } else {
    w.start = a;
    w.end = b;
  }
  w.start = gl::clampSafe(w.start, 0.0, seconds);
  w.end = gl::clampSafe(w.end, w.start, seconds);
  return w;
}

bool clipWindowOf(const Song& song, const Clip& c, Window& w) {
  if (c.kind != ClipKind::Audio) return false;
  const Channel* ch = song.channel(c.source);
  if (!ch) return false;
  ClipSource src;
  double a = 0, b = 0;
  if (!clipWindow(song, c, &src, a, b) || !src.ok()) return false;
  // A clip cut short on the right plays less than its window: up to where its end is.
  const Tick len = song.clipLength(c);
  if (!c.loop && len > 0) {
    const double a0 = clipSourceStart(song, c);  // (a clip trimmed on the left starts later in its window)
    if (std::isfinite(a0) && a0 > a && a0 < b) a = a0;
    TempoMap map;
    map.build(song);
    const double endAt = clipSourceAt(song, c, map, static_cast<double>(c.start + len));
    if (std::isfinite(endAt) && endAt > a && endAt < b) b = endAt;
  }
  w = fileWindow(a, b, src.seconds(), clipPlaysReversed(*ch, c));
  return w.end > w.start;
}

void applyWindow(PluginState& st, const Window& w) {
  if (st.type != "gl.sampler" || !(w.seconds > 0)) return;
  const double s = std::clamp(w.start / w.seconds, 0.0, 1.0);
  double e = std::clamp(w.end / w.seconds, 0.0, 1.0);
  if (e <= s) e = std::min(1.0, s + 0.001);
  set(st, pp::SmpStart, s);
  set(st, pp::SmpEnd, e);
  set(st, pp::SmpReverse, w.reversed ? 1.0 : 0.0);
}

PluginState samplerForSource(const Channel& src) { return baseState(src); }

PluginState samplerFor(const Clip& c, const Channel& src, const Window& w) {
  PluginState st = baseState(src);
  applyWindow(st, w);
  const bool resamples = !stretch::keepsPitch(stretch::modeOf(par(st, pp::SmpStretchMode, 0)));
  bool keepPitch = false;
  // The clip's pitch (cents) on top of the channel's own pitch shift; a Gridline clip's pitch never
  // changes its timing, so a resampling sampler switches to stretching for it.
  if (std::fabs(c.pitch) > 1e-4f) {
    set(st, pp::SmpPitchShift, std::clamp(static_cast<double>(par(st, pp::SmpPitchShift, 0)) + c.pitch, -1200.0, 1200.0));
    keepPitch = true;
  }
  // The clip's time factor and tempo sync. A tempo-locked clip on a resampling channel keeps
  // resampling (its pitch follows its speed); others keep their pitch.
  const double ts = std::isfinite(c.stretch) && c.stretch > 0 ? c.stretch : 1.0;
  if (std::fabs(ts - 1.0) > 1e-6) {
    set(st, pp::SmpTimeStretch, std::clamp(static_cast<double>(par(st, pp::SmpTimeStretch, 1)) * ts, 0.25, 4.0));
    keepPitch = keepPitch || !c.tempoLock;
  }
  if (c.syncBpm > 0 && std::isfinite(c.syncBpm)) {
    set(st, pp::SmpFitTempo, std::clamp(c.syncBpm, 1.0, 1000.0));
    keepPitch = keepPitch || !c.tempoLock;
  }
  if (keepPitch && resamples) set(st, pp::SmpStretchMode, 1);
  return st;
}

void applyLevels(Channel& ch, float gain, float pan, const Song& song, const Clip& c, const Window& w) {
  ch.gain = std::clamp(gain * clipgain::playGain(c.gain), 0.0f, 2.0f);
  ch.pan = std::clamp(pan + (std::isfinite(c.pan) ? c.pan : 0.0f), -1.0f, 1.0f);
  double seconds = w.end - w.start;  // how long it plays: the clip's length (a looping clip: one pass)
  const Tick len = song.clipLength(c);
  if (!c.loop && len > 0) {
    TempoMap map;
    map.build(song);
    seconds = map.secondsAt(static_cast<double>(c.start + len)) - map.secondsAt(static_cast<double>(c.start));
  }
  if (!(seconds > 0)) return;
  if (c.fadeIn > 0) set(ch.plugin, pp::SmpFadeIn, std::min(0.5, c.fadeIn / seconds));
  if (c.fadeOut > 0) set(ch.plugin, pp::SmpFadeOut, std::min(0.5, c.fadeOut / seconds));
}

void applyOutput(Channel& ch, const Song& song, ObjectId track) {
  if (song.mixerTrack(track)) ch.mixerTrack = track;
}

std::string channelName(const Song& song, const Clip& c) {
  if (!c.name.empty()) return c.name;
  if (const Channel* ch = song.channel(c.source)) return ch->name;
  return "Sampler";
}

}  // namespace gl::cliptosampler
