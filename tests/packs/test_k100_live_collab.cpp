// Gridline - K-100: the Pads view's performance data in a collaboration session (tests/collab/CollabSim.h:
// two in-process collaborators, messages delayed and reordered in memory): the crossfader (shared as any
// fader), a track's crossfader side and curve, a performance macro (its value, name and a link), a loop
// layer recorded by one person, its mute and gain, Merge layers, and each undo, reach the other person
// both ways. "Make a clip grid" made by one reaches the other. No window is opened.
#include <cmath>
#include <string>
#include "../Check.h"
#include "../collab/CollabSim.h"
#include "core/Macros.h"
#include "core/Params.h"
#include "core/Perform.h"
#include "core/TrackModes.h"

using namespace gl;
using namespace gl::collab;
using namespace sim;

namespace {

struct Pair {
  Clock clock;
  Net net{9512};
  Peer a, b;
  ObjectId ch = kNoId, pat = kNoId, clip = kNoId;
  Pair() {
    a.label = "Alex", b.label = "Sam";
    a.id = crypto::Identity::generate();
    b.id = crypto::Identity::generate();
    a.doc.reset(makeEmptySong());
    ch = a.doc.addChannel("Keys", "gl.kick");
    pat = a.doc.song().patterns.front().id;
    a.doc.addNote(pat, ch, Note{0, 48, 60, 100});
    a.doc.editSong("grid", [&](Song& s) {
      Clip c;
      c.id = s.allocateId();
      c.pattern = pat;
      c.track = 0;
      c.start = 0;
      c.length = s.barTicks();
      s.playlist.push_back(c);
      clip = c.id;
      s.live.areaEnd = trackmodes::sceneTicksOf(s);
    });
    a.folder = tmpDir("k100_collab_a");
    b.folder = tmpDir("k100_collab_b");
    std::string err;
    a.s = Session::create(a.doc, config(a.folder, a.id, a.label, &clock), &err);
    net.add(&a);
    b.s = Session::join(b.doc, config(b.folder, b.id, b.label, &clock), ticketOf(*a.s), &err);
    a.s->admitMember(memberOf(b));
    net.add(&b);
    net.connect(&a, &b);
    sync();
  }
  std::vector<Peer*> all() { return {&a, &b}; }
  void sync() { settle(net, all(), clock); }
};

}  // namespace

int main() {
  Pair t;
  expect(t.b.doc.song().clip(t.clip) != nullptr && t.b.doc.song().live.areaEnd > 0, "the clip grid reaches the collaborator");

  // The crossfader: a drag (merged steps, then the gesture ends) by A reaches B; B's undo... is A's to undo.
  t.a.doc.setParam(perform::xfadeParam(), 0.3, true);
  t.a.doc.setParam(perform::xfadeParam(), 0.1, true);
  t.a.doc.endGesture();
  t.sync();
  expect(std::fabs(t.b.doc.song().perform.xfade - 0.1f) < 1e-5f, "the crossfader moved by one person moves for the other");
  t.b.doc.setParam(perform::xfadeParam(), 0.9, false);
  t.b.doc.endGesture();
  t.sync();
  expect(std::fabs(t.a.doc.song().perform.xfade - 0.9f) < 1e-5f, "and back the other way");
  t.b.doc.undo();
  t.sync();
  expect(std::fabs(t.a.doc.song().perform.xfade - 0.1f) < 1e-5f && std::fabs(t.b.doc.song().perform.xfade - 0.1f) < 1e-5f, "an undo takes it back on both");

  // Sides and the curve.
  perform::setTrackSide(t.a.doc, 0, 2);
  perform::setXfadeCurve(t.b.doc, 1);
  t.sync();
  expect(t.b.doc.song().tracks[0].xfade == 2 && t.a.doc.song().perform.xfadeCurve == 1 && t.b.doc.song().perform.xfadeCurve == 1, "a track's side and the curve reach both");

  // A performance macro: its value, its name and a link.
  t.b.doc.setParam(perform::macroParam(2), 0.65, false);
  t.b.doc.endGesture();
  perform::renameMacro(t.b.doc, 2, "Wash");
  macro::link(t.b.doc, channelParam(t.ch, ChannelParam::Pan), kSongId, 2);
  t.sync();
  expect(std::fabs(t.a.doc.song().perform.macros[2].value - 0.65f) < 1e-5f && perform::macroName(t.a.doc.song(), 2) == "Wash" &&
             perform::macroLinks(t.a.doc.song(), 2).size() == 1,
         "a macro's value, name and link reach the other person");

  // A loop layer recorded by A; B mutes it and lowers it; A merges; undo on B brings the layers back for both.
  perform::addMidiLayer(t.a.doc, t.clip, {{t.ch, {Note{96, 24, 64, 90}}}});
  t.sync();
  const Clip* cb = t.b.doc.song().clip(t.clip);
  expect(cb && cb->layers.size() == 1 && t.b.doc.song().pattern(cb->layers[0].source) != nullptr, "a recorded layer (and its notes) reaches the collaborator");
  perform::setLayerMuted(t.b.doc, t.clip, 0, true);
  perform::setLayerGain(t.b.doc, t.clip, 0, 0.5f);
  t.b.doc.endGesture();
  t.sync();
  const Clip* ca = t.a.doc.song().clip(t.clip);
  expect(ca && ca->layers.size() == 1 && ca->layers[0].muted && std::fabs(ca->layers[0].gain - 0.5f) < 1e-5f, "its mute and level reach the person who recorded it");
  perform::setLayerMuted(t.a.doc, t.clip, 0, false);
  perform::addMidiLayer(t.a.doc, t.clip, {{t.ch, {Note{192, 24, 67, 90}}}});
  t.sync();
  perform::mergeMidi(t.a.doc, t.clip);
  t.sync();
  cb = t.b.doc.song().clip(t.clip);
  expect(cb && cb->layers.empty() && t.b.doc.song().pattern(cb->pattern)->notes.at(t.ch).size() == 3, "Merge layers reaches the other person (the notes in the clip)");
  t.a.doc.undo();
  t.sync();
  cb = t.b.doc.song().clip(t.clip);
  expect(cb && cb->layers.size() == 2, "undoing the merge brings the layers back for both");

  // Make a clip grid (another project's state): B removes the grid area, A makes it again.
  t.b.doc.editSong("remove live area", [](Song& s) { s.live.areaEnd = 0; });
  t.sync();
  expect(perform::makeClipGrid(t.a.doc) >= 1, "Make a clip grid");
  t.sync();
  expect(t.b.doc.song().live.areaEnd > 0, "the grid made by one person reaches the other");
  expect(t.a.doc.song() == t.b.doc.song(), "both songs are the same at the end");
  return finish();
}
