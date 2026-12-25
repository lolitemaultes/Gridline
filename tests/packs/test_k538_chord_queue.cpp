// Gridline - K-538: Chord's strum queue held 128 notes: with a long strum and fast keys the strummed notes past
// it never sounded. Its note map held 512 notes and dropped the pair when full while the note-on still went
// out, so chords over many held keys left stuck notes. The queue now holds as many notes as the map, and a
// note the map cannot track is never started.
#include <cstdio>
#include <map>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "engine/NoteFx.h"
#include "packs/modulation/modulation.h"
#include "packs/modulation/modulation_dsp.h"

using namespace gl;
namespace mod = gl::packs::modulation;

namespace {

struct Run {
  int ons = 0, stuck = 0;
};

// Presses `keys` keys, `perBlock` per 256-sample block, holds them all until `releaseAt`, then lets go.
Run play(const PluginState& st, int keys, int perBlock, int64_t releaseAt) {
  Run r;
  auto fx = createNoteFx(st.type);
  if (!fx) return r;
  NoteFxAux aux;
  uint32_t ids = 100000;
  NoteBuffer in, out;
  std::map<uint32_t, int> open;
  int pressed = 0;
  bool released = false;
  for (int64_t pos = 0; pos < releaseAt + 44100; pos += 256) {
    in.clear(), out.clear();
    for (int k = 0; k < perBlock && pressed < keys; ++k, ++pressed) {
      NoteMsg m;
      m.kind = NoteMsg::On, m.id = static_cast<uint32_t>(pressed + 1), m.pitch = 36.f + static_cast<float>(pressed % 48);
      m.velocity = 0.8f, m.offset = k;
      in.push(m);
    }
    if (pos >= releaseAt && !released) {
      released = true;
      for (int k = 0; k < pressed; ++k) {
        NoteMsg m;
        m.kind = NoteMsg::Off, m.id = static_cast<uint32_t>(k + 1), m.offset = 0;
        in.push(m);
      }
    }
    NoteFxContext ctx;
    ctx.sampleRate = 44100, ctx.tempo = 120, ctx.ppq = 96, ctx.from = 0, ctx.len = 256, ctx.anchorTick = 0, ctx.clock = pos;
    ctx.spt = 44100.0 * 60.0 / (120.0 * 96), ctx.playing = true, ctx.idCounter = &ids;
    fx->process(st, aux, ctx, in, out);
    for (int i = 0; i < out.count; ++i) {
      const NoteMsg& m = out.ev[i];
      if (m.kind == NoteMsg::On) ++open[m.id], ++r.ons;
      else if (m.kind == NoteMsg::Off) --open[m.id];
    }
  }
  for (const auto& [id, c] : open) r.stuck += c > 0 ? c : 0;
  return r;
}

}  // namespace

int main() {
  PluginState st = defaultPluginState("gl.chord");
  float notes[8];
  const int cnt = mod::chordVoicing(st, notes);
  expect(cnt >= 3, "chord: the default shape has at least three notes");

  // Long strum, two keys per block: up to ~170 strummed notes wait at once.
  {
    PluginState s = st;
    s.params[mod::ChStrum] = 0.25f;
    const int keys = 160;
    const Run r = play(s, keys, 2, 3 * 44100);
    std::printf("# strum 0.25 s, %d keys: %d of %d note-ons, %d stuck\n", keys, r.ons, keys * cnt, r.stuck);
    expect(r.ons == keys * cnt, "strum: every strummed note of fast chords sounds");
    expect(r.stuck == 0, "strum: every note ends");
  }
  // No strum, 200 held keys: more chord notes than the note map holds.
  {
    const int keys = 200;
    const Run r = play(st, keys, 2, 2 * 44100);
    std::printf("# %d held keys: %d note-ons (map holds 512), %d stuck\n", keys, r.ons, r.stuck);
    expect(r.ons >= 500 && r.ons <= 512, "full map: it plays as many notes as it can end");
    expect(r.stuck == 0, "full map: no stuck notes");
  }
  // Key Splitter with every zone on and over 512 notes: same rule.
  {
    PluginState s = defaultPluginState("gl.split");
    if (!s.type.empty() && !s.params.empty()) {
      for (int z = 0; z < mod::kSplitZones; ++z) s.params[static_cast<size_t>(mod::splitParam(z, mod::SpOn))] = 1.f;
      const Run r = play(s, 300, 4, 2 * 44100);
      std::printf("# key splitter, 300 held keys x %d zones: %d note-ons, %d stuck\n", mod::kSplitZones, r.ons, r.stuck);
      expect(r.stuck == 0, "key splitter: no stuck notes with a full map");
    }
  }
  return finish();
}
