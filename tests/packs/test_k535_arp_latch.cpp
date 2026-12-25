// Gridline - K-535: switching the Arpeggiator's Latch off while it played latched notes (no key down) left
// them latched: the arpeggio ran on until a new note came. Latch off now lets go of the notes no key holds,
// as a release with Latch off would have: the arpeggio stops and its last note ends.
#include <cstdio>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "engine/NoteFx.h"
#include "packs/modulation/modulation.h"

using namespace gl;
namespace mod = gl::packs::modulation;

int main() {
  PluginState st = defaultPluginState("gl.arp");
  st.params[mod::ArLatch] = 1;
  auto fx = createNoteFx(st.type);
  expect(fx != nullptr, "arp latch: created");
  if (!fx) return finish();
  NoteFxAux aux;
  uint32_t ids = 1;
  NoteBuffer in, out;
  int onsBefore = 0, onsAfter = 0, offsAfter = 0, sounding = 0;
  const int block = 256;
  for (int64_t pos = 0; pos < 120000; pos += block) {
    in.clear(), out.clear();
    if (pos == 0) {  // C4 and E4 pressed, released 100 samples on: latched
      for (uint32_t id : {1u, 2u}) {
        NoteMsg m;
        m.kind = NoteMsg::On, m.id = id, m.pitch = id == 1 ? 60.f : 64.f, m.velocity = 0.8f, m.offset = 0;
        in.push(m);
      }
    } else if (pos == 256) {
      for (uint32_t id : {1u, 2u}) {
        NoteMsg m;
        m.kind = NoteMsg::Off, m.id = id, m.offset = 0;
        in.push(m);
      }
    }
    if (pos == 40192) st.params[mod::ArLatch] = 0;  // Latch off, no key down
    NoteFxContext ctx;
    ctx.sampleRate = 44100, ctx.tempo = 120, ctx.ppq = 96, ctx.from = 0, ctx.len = block, ctx.anchorTick = 0, ctx.clock = pos;
    ctx.spt = 44100.0 * 60.0 / (120.0 * 96), ctx.playing = true, ctx.idCounter = &ids;
    fx->process(st, aux, ctx, in, out);
    for (int i = 0; i < out.count; ++i) {
      const NoteMsg& m = out.ev[i];
      if (m.kind == NoteMsg::On) {
        ++sounding;
        if (pos < 40192) ++onsBefore;
        else if (pos >= 50000) ++onsAfter;
      } else if (m.kind == NoteMsg::Off) {
        --sounding;
        if (pos >= 40192) ++offsAfter;
      }
    }
  }
  std::printf("# latched steps before %d, steps after Latch off %d, note-offs after %d, still sounding %d\n", onsBefore, onsAfter,
              offsAfter, sounding);
  expect(onsBefore >= 4, "arp latch: latched notes keep arpeggiating after release");
  expect(onsAfter == 0, "arp latch: Latch off stops the arpeggio of released notes");
  expect(sounding == 0, "arp latch: its last note ends (no hanging note)");
  return finish();
}
