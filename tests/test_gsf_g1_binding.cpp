// Gridline - GSF G1 (K-530): the value model of GSF controls (core/GsfBinding.h), headless. A param binding edits
// the document (clamped, one undo step per click, drags merge until endGesture); a ref binding edits UI state through
// its description and never touches the document; toggles and choices step the way their controls do.
#include <cstdio>
#include <string>
#include "Check.h"
#include "core/Document.h"
#include "core/GsfBinding.h"

using namespace gl;

int main() {
  Document doc(makeEmptySong());
  const ObjectId lead = doc.addChannel("lead", "gl.synth");
  const ObjectId master = doc.song().mixer[0].id;
  const size_t steps0 = doc.history().position();

  // ---- param, toggle: the master's mute
  const gsf::Binding mute = gsf::Binding::param(mixerParam(master, MixerParam::Mute));
  expect(mute.isParam() && mute.valid(doc.song()), "a param binding resolves its parameter");
  expect(!mute.on(doc.song()), "the master starts unmuted");
  expect(mute.flip(doc) && mute.on(doc.song()), "flip turns a toggle on");
  expect(doc.history().position() == steps0 + 1, "a flip is one undo step");
  expect(mute.flip(doc) && !mute.on(doc.song()), "flip turns it off again");
  expect(doc.history().position() == steps0 + 2, "a second flip is a step of its own");
  expect(!mute.set(doc, 0.0), "setting the value it has changes nothing (no undo step)");
  expect(doc.history().position() == steps0 + 2, "no step for an unchanged value");
  expect(mute.count(doc.song()) == 2, "a toggle counts two states");

  // ---- param, continuous: the master's volume; a drag merges into one step until endGesture
  const gsf::Binding vol = gsf::Binding::param(mixerParam(master, MixerParam::Volume));
  const size_t before = doc.history().position();
  vol.set(doc, 0.5, true);
  vol.set(doc, 0.6, true);
  vol.set(doc, 0.7, true);
  vol.endGesture(doc);
  expect(doc.history().position() == before + 1, "a drag (merged sets) is one undo step");
  vol.set(doc, 99.0, false);
  const auto vd = vol.describe(doc.song());
  expect(vd && vol.get(doc.song()) && *vol.get(doc.song()) == vd->max, "a value past the range is clamped to it");
  expect(!vol.text(doc.song()).empty(), "the value has its display text");
  doc.undo();
  expect(*vol.get(doc.song()) > 0.69 && *vol.get(doc.song()) < 0.71, "undo puts the drag's end value back");

  // ---- param, choice: the first Choice parameter of the synth
  int k = -1;
  for (int i = 0; i < 64 && k < 0; ++i)
    if (const auto d = describeParam(doc.song(), channelPluginParam(lead, i)); d && d->kind == ParamKind::Choice && d->choices.size() >= 3) k = i;
  expect(k >= 0, "the synth has a choice parameter with three or more choices");
  if (k >= 0) {
    const gsf::Binding ch = gsf::Binding::param(channelPluginParam(lead, k));
    const int n = ch.count(doc.song());
    expect(n >= 3, "a choice counts its choices");
    const size_t s0 = doc.history().position();
    expect(ch.choose(doc, n - 1) && ch.index(doc.song()) == n - 1, "choose picks the last choice");
    expect(ch.choose(doc, 1) && ch.index(doc.song()) == 1, "choose picks the second");
    expect(doc.history().position() == s0 + 2, "each choice is one undo step");
    expect(!ch.choose(doc, n) && !ch.choose(doc, -1), "an index outside the choices is refused");
    expect(ch.text(doc.song()) == describeParam(doc.song(), channelPluginParam(lead, k))->choices[1], "the text is the chosen label");
  }

  // ---- ref: UI state, never the document
  ParamDesc zoom;
  zoom.name = "View";
  zoom.kind = ParamKind::Choice;
  zoom.choices = {"Bars", "Beats", "Time"};
  double view = 0;
  const gsf::Binding vb = gsf::Binding::ref(&view, zoom);
  const size_t s1 = doc.history().position();
  expect(!vb.isParam() && vb.valid(doc.song()), "a ref binding resolves by its description");
  expect(vb.choose(doc, 2) && view == 2.0, "choose writes the UI value");
  expect(vb.text(doc.song()) == "Time", "a ref binding's text is its choice label");
  vb.choose(doc, 0);
  expect(vb.set(doc, 7.0) && view == 2.0, "a ref value past its choices is clamped to the last");
  expect(doc.history().position() == s1, "a ref binding never adds an undo step");

  // ---- an unresolved binding
  const gsf::Binding gone = gsf::Binding::param({987654u, 0});
  expect(!gone.valid(doc.song()) && !gone.set(doc, 1.0) && gone.text(doc.song()).empty() && gone.index(doc.song()) == -1,
         "a binding to a missing parameter does nothing and reads empty");
  return finish();
}
