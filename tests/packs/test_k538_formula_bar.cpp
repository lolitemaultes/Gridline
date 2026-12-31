// Gridline - K-538: Formula Mod's `bar` counted bars of four beats whatever the song's meter. It now counts the
// song's bars: quarter notes per bar from the time signature, and across meter changes from the bar line the
// engine names. In 4/4 it is exactly as before (beat / 4).
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>
#include "../Check.h"
#include "core/Document.h"
#include "core/PluginParams.h"
#include "core/Project.h"
#include "engine/AudioEngine.h"
#include "packs/modulation/modulation.h"
using namespace gl;
namespace mod = gl::packs::modulation;

namespace {
// `seconds` of song playback at 120 BPM with Formula Mod ("bar / 8") on insert 1; its output.
float barOut(int num, int den, bool change, double seconds) {
  Document d(makeEmptySong());
  d.setParam(songParam(SongParam::Tempo), 120.0, false);
  d.setPatternLength(d.song().patterns[0].id, 16, 16);
  d.addClip(d.song().patterns[0].id, 0, 0);
  d.editSong("meter", [&](Song& s) {
    s.timeSigNum = num, s.timeSigDen = den;
    if (change) {  // 4/4 for two bars, then 3/4
      Marker m;
      m.pos = 2 * 4 * s.ppq;
      m.name = "3/4";
      m.timeSigNum = 3, m.timeSigDen = 4;
      s.markers.push_back(m);
    }
  });
  const ObjectId ins = d.song().mixer[1].id;
  d.setSlotPlugin(ins, 0, "gl.formulactl");
  d.editMixerTrack(ins, "formula", [](MixerTrack& m) { m.slots[0].plugin.data = "bar / 8"; });
  d.setParam(slotParam(ins, 0, mod::FmSmooth), 0.0);
  ProgramBuilder builder;
  auto eng = std::make_unique<AudioEngine>(44100.0);
  eng->setProgram(builder.build(d.song()));
  eng->setMode(PlayMode::Song);
  eng->play();
  std::vector<float> L(256), R(256);
  const int blocks = static_cast<int>(seconds * 44100.0 / 256.0);
  for (int b = 0; b < blocks; ++b) eng->process(L.data(), R.data(), 256);
  return builder.controllerOutput(ins, 0, 0);
}
}  // namespace

int main() {
  // 6 s at 120 BPM: 12 quarter notes.
  const double secs = 6.0 - 0.5 * 256.0 / 44100.0;
  const double q = 12.0 - 1.0 * 256.0 / 22050.0;  // (the last evaluation, about half a block earlier)
  struct Row {
    int num, den;
    bool change;
    double bars;
    const char* what;
  } rows[] = {{4, 4, false, q / 4.0, "4/4: beat / 4, as before"},
              {3, 4, false, q / 3.0, "3/4: three quarter notes a bar"},
              {6, 8, false, q / 3.0, "6/8: three quarter notes a bar"},
              {7, 8, false, q / 3.5, "7/8: three and a half quarter notes a bar"},
              {4, 4, true, 2.0 + (q - 8.0) / 3.0, "4/4 then 3/4 from bar 3: two bars, then bars of three"}};
  for (const Row& r : rows) {
    const float got = barOut(r.num, r.den, r.change, secs);
    char name[200];
    std::snprintf(name, sizeof name, "%s: bar %.4f (got %.4f)", r.what, r.bars, static_cast<double>(got) * 8.0);
    expect(std::fabs(static_cast<double>(got) - r.bars / 8.0) < 0.004, name);
  }
  return finish();
}
