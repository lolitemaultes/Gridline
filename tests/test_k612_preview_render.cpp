// Gridline - K-612: "In the song": a clip and a channel's sound rendered for the preview, against what the song itself plays.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include "Check.h"
#include "core/PluginInfo.h"
#include "core/Song.h"
#include "engine/ClipOps.h"
#include "engine/Export.h"
#include "engine/PreviewRender.h"
#include "engine/Render.h"

using namespace gl;

namespace {
constexpr int kRate = 44100;

struct Fix {
  Song song = makeEmptySong();
  ObjectId chan = kNoId, a = kNoId, b = kNoId;
};
// Two clips of one file: the first as it is, the second cut, reversed, quieter and faded.
Fix make(const std::string& wav) {
  Fix f;
  Song& s = f.song;
  s.tempo = 120;
  Channel ch;
  ch.id = s.allocateId();
  ch.name = "take";
  ch.plugin = defaultPluginState("gl.sampler");
  ch.plugin.data = wav;
  ch.mixerTrack = s.masterId();
  ch.audioClip = true;
  s.channels.push_back(ch);
  f.chan = ch.id;
  Clip k;
  k.kind = ClipKind::Audio, k.source = f.chan, k.track = 1;
  k.id = f.a = s.allocateId();
  k.start = 0, k.length = 2 * s.ppq;
  s.playlist.push_back(k);
  k.id = f.b = s.allocateId();
  k.start = 8 * s.ppq, k.length = s.ppq;
  k.gain = 0.5f, k.reverse = true, k.fadeIn = s.ppq / 4;
  s.playlist.push_back(k);
  return f;
}
// The largest difference between the sound and the song from `at`, the song's level taken from the first of the two clips.
double apart(const Sample& p, const AudioBuffer& song, size_t at) {
  double worst = 0;
  for (size_t i = 0; i < p.frames() && at + i < song.frames; ++i) worst = std::max(worst, std::fabs(static_cast<double>(p.left[i]) - static_cast<double>(song.at(0, at + i))));
  return worst;
}
double peak(const Sample& p) {
  double m = 0;
  for (float v : p.left) m = std::max(m, std::fabs(static_cast<double>(v)));
  return m;
}
}  // namespace

int main() {
  const std::string wav = "k612_render.wav";
  AudioBuffer src(1, kRate * 2);
  for (size_t i = 0; i < src.frames; ++i)
    src.data[i] = static_cast<float>(0.4 * std::sin(static_cast<double>(i) * 0.03 * (1.0 + static_cast<double>(i) / src.frames)) * (0.3 + 0.7 * static_cast<double>(i) / src.frames));
  expect(writeWavFile(wav, src, kRate, 32), "(the file is written)");
  Fix f = make(wav);
  RenderOptions opt;
  opt.sampleRate = kRate;
  const AudioBuffer whole = renderSong(f.song, opt);

  Song one;
  char name[200];
  for (const ObjectId id : {f.a, f.b}) {
    expect(previewSong(f.song, kNoId, id, one), "a clip has a preview");
    const SamplePtr p = renderPreview(one, kRate);
    const size_t at = static_cast<size_t>(std::llround((id == f.a ? 0.0 : 8.0) * 0.5 * kRate)), len = static_cast<size_t>((id == f.a ? 2.0 : 1.0) * 0.5 * kRate);
    expect(p && p->frames() == len, "exactly as long as the clip");
    const double d = p ? apart(*p, whole, at) : 1;
    std::snprintf(name, sizeof name, "%s: it is what the song plays (off by %.6f of %.2f)", id == f.a ? "a plain clip" : "cut, reversed, quieter, faded", d, p ? peak(*p) : 0.0);
    expect(d < 1e-5 && p && peak(*p) > 0.05, name);
  }
  {  // Effects, faders, mutes and automation of the song do not reach it.
    Fix g = make(wav);
    MixerTrack t;
    t.id = g.song.allocateId();
    t.volume = 0.1f;
    t.muted = true;
    g.song.mixer.push_back(t);
    g.song.channels[g.song.channels.size() - 1].mixerTrack = t.id;
    g.song.channels[g.song.channels.size() - 1].muted = true;
    g.song.playlist.back().muted = true;
    expect(previewSong(g.song, kNoId, g.b, one), "a muted clip on a muted track has one");
    const SamplePtr p = renderPreview(one, kRate);
    expect(p && apart(*p, whole, static_cast<size_t>(4 * kRate)) < 1e-5, "heard as if nothing were muted, without the mixer track");
  }
  {  // The channel: the whole sound with the channel's settings.
    Fix g = make(wav);
    expect(previewSong(g.song, g.chan, kNoId, one), "a channel's sound has one");
    SamplePtr p = renderPreview(one, kRate);
    expect(p && std::fabs(static_cast<double>(p->frames()) - 2.0 * kRate) < 0.02 * kRate, "all of its file");
    const double full = p ? peak(*p) : 0;
    g.song.channels.back().gain *= 0.5f;
    expect(previewSong(g.song, g.chan, kNoId, one), "(again)");
    p = renderPreview(one, kRate);
    expect(p && peak(*p) < 0.8 * full && peak(*p) > 0.1 * full, "at the channel's level");
  }
  {  // The tempo is the song's where the clip lies.
    Fix g = make(wav);
    g.song.tempo = 90;
    expect(previewSong(g.song, kNoId, g.a, one) && one.tempo == 90, "at the song's tempo");
    const SamplePtr p = renderPreview(one, kRate);
    expect(p && p->frames() == static_cast<size_t>(std::llround(2 * 60.0 / 90 * kRate)), "two beats at 90 BPM");
  }
  {  // What has none.
    Fix g = make(wav);
    expect(!previewSong(g.song, 4711, kNoId, one) && !previewSong(g.song, kNoId, 4711, one), "nothing for a channel or clip that is not there");
    expect(!previewSong(g.song, g.song.channels.front().id == g.chan ? 4711 : g.song.channels.front().id, kNoId, one), "nor for an instrument");
    g.song.channels.back().plugin.data = "/nowhere/gone.wav";
    expect(previewSong(g.song, g.chan, kNoId, one) && !renderPreview(one, kRate), "a missing file: silence is no sound");
  }
  std::remove(wav.c_str());
  return finish();
}
