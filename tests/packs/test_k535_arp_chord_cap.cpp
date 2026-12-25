// Gridline - K-535: the Arpeggiator's Chord mode plays every held note in every octave of its range at each
// step (up to 32 notes x 4 octaves), but its store of sounding notes held 32: the note-ons past it were sent
// with no note-off ever following (stuck notes). The store now holds every note a step can play, and a note it
// could not track is never started.
#include <cstdio>
#include <map>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "engine/NoteFx.h"
#include "packs/modulation/modulation.h"

using namespace gl;
namespace mod = gl::packs::modulation;

int main() {
  PluginState st = defaultPluginState("gl.arp");
  st.params[mod::ArDirection] = mod::AdChord;
  st.params[mod::ArRange] = 3;  // 4 octaves
  auto fx = createNoteFx(st.type);
  expect(fx != nullptr, "arp chord: created");
  if (!fx) return finish();
  NoteFxAux aux;
  uint32_t ids = 1000;
  NoteBuffer in, out;
  std::map<uint32_t, int> open;  // note id -> on count - off count
  int ons = 0;
  for (int64_t pos = 0; pos < 120000; pos += 256) {
    in.clear(), out.clear();
    if (pos == 0)
      for (uint32_t k = 0; k < 10; ++k) {  // ten keys held
        NoteMsg m;
        m.kind = NoteMsg::On, m.id = k + 1, m.pitch = 48.f + static_cast<float>(k), m.velocity = 0.8f, m.offset = 0;
        in.push(m);
      }
    if (pos == 60160)
      for (uint32_t k = 0; k < 10; ++k) {
        NoteMsg m;
        m.kind = NoteMsg::Off, m.id = k + 1, m.offset = 0;
        in.push(m);
      }
    NoteFxContext ctx;
    ctx.sampleRate = 44100, ctx.tempo = 120, ctx.ppq = 96, ctx.from = 0, ctx.len = 256, ctx.anchorTick = 0, ctx.clock = pos;
    ctx.spt = 44100.0 * 60.0 / (120.0 * 96), ctx.playing = true, ctx.idCounter = &ids;
    fx->process(st, aux, ctx, in, out);
    for (int i = 0; i < out.count; ++i) {
      const NoteMsg& m = out.ev[i];
      if (m.kind == NoteMsg::On) ++open[m.id], ++ons;
      else if (m.kind == NoteMsg::Off) --open[m.id];
    }
  }
  int stuck = 0;
  for (const auto& [id, c] : open) stuck += c > 0 ? c : 0;
  std::printf("# chord over 10 keys x 4 octaves: %d note-ons, %d never ended\n", ons, stuck);
  expect(ons >= 40, "arp chord: a step plays the chord in every octave");
  expect(stuck == 0, "arp chord: every note it starts ends (no stuck notes)");
  return finish();
}
