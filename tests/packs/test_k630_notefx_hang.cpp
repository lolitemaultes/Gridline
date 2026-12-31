// Gridline — K-630: no note hangs when a channel's note effects change while a key is held:
//  1. the first effect added (the key's note was started straight, its end goes into the new chain);
//  2. a Colour Router removed while the note it sent plays on another channel.
#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <vector>
#include "../Check.h"
#include "core/Document.h"
#include "core/PluginParams.h"
#include "core/Project.h"
#include "engine/AudioEngine.h"
#include "engine/NoteFx.h"
#include "packs/modulation/modulation.h"

using namespace gl;
namespace mod = gl::packs::modulation;

namespace {
// Holds a key on `ch`, makes the change, lets go: whether it sounded before and is silent three seconds after.
bool ends(Document& d, ObjectId ch, const std::function<void()>& change) {
  ProgramBuilder builder;
  auto eng = std::make_unique<AudioEngine>(44100.0);
  eng->setProgram(builder.build(d.song()));
  eng->setMode(PlayMode::Pattern);
  const auto peak = [&](int blocks) {
    float L[256], R[256], m = 0;
    for (int b = 0; b < blocks; ++b) {
      eng->process(L, R, 256);
      for (int i = 0; i < 256; ++i) m = std::max({m, std::fabs(L[i]), std::fabs(R[i])});
    }
    return m;
  };
  eng->noteOn(ch, 60, 0.9f);
  const float before = peak(32);
  change();
  eng->setProgram(builder.build(d.song()));
  peak(16);
  eng->noteOff(ch, 60);
  peak(516);
  return before > 0.001f && peak(18) < 1e-4f;
}
}  // namespace

int main() {
  {
    Document d(makeEmptySong());
    const ObjectId ch = d.addChannel("lead", "gl.synth");
    expect(ends(d, ch, [&] { d.addNoteFx(ch, "gl.arp"); }), "a held key: the first effect added, no note hangs");
  }
  {
    Document d(makeEmptySong());
    const ObjectId ch = d.addChannel("lead", "gl.synth"), other = d.addChannel("other", "gl.synth");
    d.addNoteFx(ch, "gl.colormap");
    PluginState st = d.song().channel(ch)->noteFx[0];
    for (int g = 0; g < 16; ++g) st.params[static_cast<size_t>(mod::CmMap + g)] = 1;
    st.data = makeNoteFxData({other}, "");
    d.setNoteFxState(ch, 0, st, "route");
    expect(ends(d, ch, [&] { d.removeNoteFx(ch, 0); }), "a held key: the Colour Router removed, its note on the other channel ends");
  }
  return finish();
}
