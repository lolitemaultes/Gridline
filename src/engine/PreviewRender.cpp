#include "PreviewRender.h"
#include <algorithm>
#include <cmath>
#include "ClipOps.h"
#include "Render.h"
#include "../core/Automation.h"
#include "../core/ClipSources.h"

namespace gl {

bool previewSong(const Song& song, ObjectId channel, ObjectId clip, Song& out) {
  const Clip* from = nullptr;
  if (clip != kNoId) {
    for (const Clip& c : song.playlist)
      if (c.id == clip && c.kind == ClipKind::Audio) from = &c;
    if (!from) return false;
    channel = from->source;
  }
  const Channel* ch = song.channel(channel);
  if (!ch || !ops::isAudioClipSource(*ch) || ch->plugin.data.empty()) return false;
  TempoMap map;
  map.build(song);
  out = makeEmptySong();
  out.ppq = song.ppq;
  out.tempo = map.bpmAt(static_cast<double>(from ? from->start : 0));
  out.timeSigNum = song.timeSigNum, out.timeSigDen = song.timeSigDen;
  out.channels.clear();
  out.playlist.clear();
  Channel c = *ch;
  c.mixerTrack = out.masterId();
  c.muted = false;
  c.layer.clear();
  c.freeze = {};
  c.hibernate = false;
  out.channels.push_back(std::move(c));
  Clip k;
  if (from) k = *from;
  k.kind = ClipKind::Audio, k.source = channel;
  if (!from) k.id = channel + 1;
  k.track = 0, k.start = 0, k.muted = false, k.group = kNoId;
  if (!from) k.length = std::max<Tick>(1, audioClipNaturalLength(out, k));
  out.playlist.push_back(k);
  return k.length > 0;
}

SamplePtr renderPreview(const Song& one, int sampleRate, const std::atomic<bool>* cancel) {
  if (one.playlist.empty()) return nullptr;
  RenderOptions opt;
  opt.sampleRate = sampleRate;
  opt.cancel = cancel;
  const AudioBuffer buf = renderSong(one, opt);
  const double seconds = static_cast<double>(one.playlist[0].length) / one.ppq * 60.0 / one.tempo;
  const size_t n = std::min(buf.frames, static_cast<size_t>(std::llround(seconds * sampleRate)));
  if (n == 0 || buf.channels == 0 || (cancel && cancel->load())) return nullptr;
  auto s = std::make_shared<Sample>();
  s->path = one.channels.empty() ? std::string() : one.channels[0].plugin.data;
  s->sampleRate = sampleRate;
  s->left.assign(buf.data.begin(), buf.data.begin() + static_cast<std::ptrdiff_t>(n));
  const size_t r = buf.channels > 1 ? buf.frames : 0;
  s->right.assign(buf.data.begin() + static_cast<std::ptrdiff_t>(r), buf.data.begin() + static_cast<std::ptrdiff_t>(r + n));
  float peak = 0;
  for (size_t i = 0; i < n; ++i) peak = std::max({peak, std::fabs(s->left[i]), std::fabs(s->right[i])});
  return peak > 1e-6f ? s : nullptr;
}

}  // namespace gl
