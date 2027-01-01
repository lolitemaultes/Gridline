// K-535 (A6): FL export keeps an audio clip channel's root note and fine tune.
// A playlist audio clip plays its sound as its channel plays C5 (K-444): the channel's root note and fine tune
// move the clip's pitch. The FL export wrote the root note for sampler channels only and left both out for audio
// clip channels, so a clip whose channel had a root of D5 came back from FL a whole tone higher. Now the export
// carries them in each clip's pitch (FL's per-clip pitch, which the import reads back), and the clip sounds the
// same after FL export and import.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>
#include "Check.h"
#include "../src/core/ClipRate.h"
#include "../src/core/Document.h"
#include "../src/core/PluginInfo.h"
#include "../src/core/PluginParams.h"
#include "../src/core/Project.h"
#include "../src/core/WavWriter.h"
#include "../src/core/flp/Flp.h"
#include "../src/core/flp/FlpExport.h"
#include "../src/engine/ClipOps.h"
#include "../src/engine/Sample.h"

using namespace gl;
namespace fs = std::filesystem;

namespace {

constexpr double kSr = 44100.0;

std::string writeSource() {
  const size_t n = static_cast<size_t>(1.0 * kSr);
  AudioBuffer b(2, n);
  for (size_t i = 0; i < n; ++i) b.at(0, i) = b.at(1, i) = static_cast<float>(0.3 * std::sin(2 * 3.14159265358979 * 220.0 * static_cast<double>(i) / kSr));
  const std::string path = (fs::temp_directory_path() / "gl_k535_root_src.wav").string();
  writeWav(path, b, static_cast<int>(kSr), 24);
  sampleCache().clear();
  return path;
}

Song clipSong(const std::string& path, int mode) {
  Song s = makeEmptySong();
  s.tempo = 120;
  Channel ch;
  ch.id = s.allocateId();
  ch.name = "Tone";
  ch.plugin = defaultPluginState("gl.sampler");
  ch.plugin.data = path;
  ch.plugin.params[pp::SmpStretchMode] = static_cast<float>(mode);
  ch.mixerTrack = s.masterId();
  ch.audioClip = true;
  s.channels.push_back(ch);
  Clip c;
  c.id = s.allocateId();
  c.kind = ClipKind::Audio;
  c.source = ch.id;
  c.start = 0;
  c.length = audioClipNaturalLength(s, c);
  s.playlist.push_back(c);
  return s;
}

// The heard pitch of the song's audio clip, in cents against its source.
bool heardCents(const Song& s, double& out) {
  for (const Clip& c : s.playlist)
    if (c.kind == ClipKind::Audio)
      if (const Channel* ch = s.channel(c.source)) {
        out = 1200.0 * std::log2(clipRate(*ch, c).pitch);  // the heard frequency ratio against the source
        return true;
      }
  return false;
}

}  // namespace

int main() {
  const std::string path = writeSource();
  struct Case {
    int mode, root;
    float fine, clipPitch;
  };
  const Case cases[] = {{1, 62, 0, 0}, {1, 55, 0, 0}, {1, 60, 30, 0}, {1, 64, -20, 300}, {0, 62, 0, 0}, {0, 57, 40, -200}};
  for (const Case& k : cases) {
    Song g = clipSong(path, k.mode);
    g.channels[0].plugin.params[pp::SmpRoot] = static_cast<float>(k.root);
    g.channels[0].plugin.params[pp::SmpFine] = k.fine;
    g.playlist[0].pitch = k.clipPitch;
    double before = 0, after = 0;
    heardCents(g, before);

    flp::ExportOptions opt;
    opt.useOrigin = false;
    opt.projectDir = fs::temp_directory_path().string();
    std::vector<uint8_t> bytes;
    flp::ExportReport rep;
    Song in;
    flp::Report ir;
    std::string err;
    const bool ok = flp::exportFlp(g, bytes, rep, opt) && importFlpBytes(bytes, in, ir, &err, "", opt.projectDir, false);
    const bool found = ok && heardCents(in, after);
    char name[220];
    std::snprintf(name, sizeof name, "%s clip, root %d, fine %+.0f ct, clip %+.0f ct: %+.1f ct before FL export, %+.1f ct after import",
                  k.mode == 0 ? "Resample" : "Stretch", k.root, static_cast<double>(k.fine), static_cast<double>(k.clipPitch), before,
                  found ? after : 1e9);
    expect(found && std::fabs(after - before) < 1.0, name);
  }
  return finish();
}
