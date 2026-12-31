// K-480 Q6 (user decision 12-18): 5.1 / 7.1 audio files are NOT folded to stereo when a project loads.
// A project that plays a 6- or 8-channel file sounds exactly as it does today: the file's first two
// channels, bit for bit, whether the project's surround layout is off or on. (Folding such a file down
// is a separate, explicit user action, never done on load.) Silent; no audio device.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>
#include "../Check.h"
#include "core/PluginParams.h"
#include "core/Song.h"
#include "core/WavWriter.h"
#include "engine/Render.h"
#include "engine/Sample.h"

using namespace gl;

namespace {

constexpr int kRate = 44100;
constexpr size_t kFrames = kRate / 2;

// A file of `channels` channels; channel c is a sine at 200 + 150 c Hz, so every channel differs.
std::string writeFile(const std::string& name, int channels) {
  AudioBuffer b(static_cast<size_t>(channels), kFrames);
  for (size_t i = 0; i < kFrames; ++i)
    for (int c = 0; c < channels; ++c)
      b.at(static_cast<size_t>(c), i) = static_cast<float>(0.3 * std::sin(6.283185307179586 * (200.0 + 150.0 * c) * static_cast<double>(i) / kRate));
  const std::string path = (std::filesystem::temp_directory_path() / name).string();
  writeWav(path, b, kRate, 16);
  return path;
}

// One sampler channel holding `sample`, one audio clip of it, straight to the Master.
Song fileSong(const std::string& sample, SurroundLayout layout) {
  Song s = makeEmptySong();
  s.surround.layout = layout;
  Channel ch;
  ch.id = s.allocateId();
  ch.name = "File";
  ch.plugin = defaultPluginState("gl.sampler");
  ch.plugin.data = sample;
  ch.mixerTrack = s.masterId();
  s.channels.push_back(ch);
  Clip c;
  c.id = s.allocateId();
  c.kind = ClipKind::Audio;
  c.source = ch.id;
  c.start = 0;
  c.length = s.barTicks();
  s.playlist.push_back(c);
  return s;
}

AudioBuffer render(const Song& s) {
  sampleCache().clear();
  RenderOptions o;
  o.sampleRate = kRate;
  o.tail = 0;
  return renderSong(s, o);
}

void testFile(int channels) {
  const std::string tag = std::to_string(channels) + "-channel file";
  const std::string multi = writeFile("k480_q6_" + std::to_string(channels) + ".wav", channels);
  const std::string pair = writeFile("k480_q6_" + std::to_string(channels) + "_front.wav", 2);
  sampleCache().clear();
  const SamplePtr loaded = sampleCache().get(multi);
  expect(loaded && !loaded->left.empty(), (tag + ": loads").c_str());
  const AudioBuffer ref = render(fileSong(pair, SurroundLayout::Off));
  double peak = 0;
  for (size_t i = 0; i < ref.frames; ++i) peak = std::max(peak, static_cast<double>(std::fabs(ref.plane(0)[i])));
  expect(ref.frames > 0 && peak > 0.05, (tag + ": the reference plays").c_str());
  for (SurroundLayout lay : {SurroundLayout::Off, SurroundLayout::S51, SurroundLayout::S71}) {
    const AudioBuffer got = render(fileSong(multi, lay));
    const char* name = lay == SurroundLayout::Off ? "surround off" : lay == SurroundLayout::S51 ? "5.1" : "7.1";
    expect(got.channels == ref.channels && got.data == ref.data,
           (tag + ", " + name + ": plays its first two channels exactly as today (no fold-down on load)").c_str());
  }
  std::filesystem::remove(multi);
  std::filesystem::remove(pair);
}

}  // namespace

int main() {
  testFile(6);
  testFile(8);
  return finish();
}
