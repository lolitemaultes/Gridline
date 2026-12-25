// Gridline - Scribe's ways in (0.8.0, K-486 phases B and C), the pure parts: what a drop of one or more files
// does on a Scribe's window and channel row (the first file loads, each further one makes a new Scribe below
// it; Shift on the row: every file a new Scribe; MIDI and folders refused, never a Sampler in a Scribe's place).
// The app test c080_scribe_input_app drives the same drops in the running app in every layout.
#include <string>
#include <vector>
#include "../../src/core/BrowserIndex.h"
#include "../../src/core/ExternalDrop.h"
#include "../../src/core/HeldFeatures.h"
#include "../../src/packs/scribe/scribe.h"
#include "../Check.h"

namespace ps = gl::packs::scribe;
using namespace gl;
using browse::DropAction;
using browse::DropTarget;

namespace {

xdrop::Item file(const std::string& name, bool dir = false) {
  xdrop::Item it;
  it.path = "/x/" + name;
  it.name = name;
  it.dir = dir;
  return it;
}

browse::DropItem dropItem(const xdrop::Item& it) {
  browse::DropItem d;
  d.kind = xdrop::kindOf(it);
  return d;
}

xdrop::Plan planOn(const std::vector<xdrop::Item>& items, DropTarget target, bool shift = false) {
  std::vector<browse::DropItem> kinds;
  for (const xdrop::Item& it : items) kinds.push_back(dropItem(it));
  xdrop::Context ctx;
  ctx.target = target;
  ctx.targetType = ps::kType;
  ctx.targetUsesSample = target == DropTarget::PluginWindow ? xdrop::sampleSlot(ps::kType) != xdrop::SampleSlot::None : xdrop::rowTakesSample(ps::kType);
  ctx.onChannel = target == DropTarget::Rack;
  ctx.targetName = "Lead vocal";
  xdrop::Mods m;
  m.shift = shift;
  return xdrop::plan(items, kinds, ctx, m);
}

std::vector<DropAction> actions(const xdrop::Plan& p) {
  std::vector<DropAction> v;
  for (const xdrop::Step& s : p.steps) v.push_back(s.action);
  return v;
}

void testMultiFile() {
  const std::vector<xdrop::Item> three = {file("A.wav"), file("B.wav"), file("C.flac")};
  {
    const xdrop::Plan p = planOn(three, DropTarget::PluginWindow);
    expect(actions(p) == std::vector<DropAction>{DropAction::LoadSample, DropAction::NewScribeChannel, DropAction::NewScribeChannel},
           "window, three files: the first loads into the Scribe, each further one makes a new Scribe");
    expect(p.skipped.empty() && p.unsupported.empty(), "window, three files: none left out");
    expect(p.steps.size() == 3 && p.steps[1].item == 1 && p.steps[2].item == 2, "window, three files: in the drop's order");
    expect(p.label.find("2 new Scribes below Lead vocal") != std::string::npos, ("window, three files: the hint names the new Scribes (" + p.label + ")").c_str());
  }
  {
    const xdrop::Plan p = planOn(three, DropTarget::Rack);
    expect(actions(p) == std::vector<DropAction>{DropAction::ReplaceSample, DropAction::NewScribeChannel, DropAction::NewScribeChannel},
           "row, three files: the first loads into the Scribe, the others make new Scribes (never Samplers)");
  }
  {
    const xdrop::Plan p = planOn(three, DropTarget::Rack, true);
    expect(actions(p) == std::vector<DropAction>{DropAction::NewScribeChannel, DropAction::NewScribeChannel, DropAction::NewScribeChannel},
           "row with Shift: every file makes a new Scribe, the Scribe stays as it is");
  }
  {
    const xdrop::Plan p = planOn({file("A.wav")}, DropTarget::PluginWindow);
    expect(actions(p) == std::vector<DropAction>{DropAction::LoadSample}, "window, one file: it loads (no new Scribe)");
  }
  {  // a mixed drop: the MIDI file left out, the audio files as above
    const xdrop::Plan p = planOn({file("A.wav"), file("tune.mid"), file("B.wav")}, DropTarget::PluginWindow);
    expect(actions(p) == std::vector<DropAction>{DropAction::LoadSample, DropAction::NewScribeChannel} && p.skipped.size() == 1 && p.skipped[0] == 1,
           "window, audio + MIDI + audio: the MIDI file is left out, the second audio file makes a new Scribe");
  }
  {  // other instruments keep their own behaviour
    std::vector<browse::DropItem> kinds = {dropItem(three[0]), dropItem(three[1])};
    xdrop::Context ctx;
    ctx.target = DropTarget::PluginWindow;
    ctx.targetType = "gl.sampler";
    ctx.targetUsesSample = true;
    const xdrop::Plan p = xdrop::plan({three[0], three[1]}, kinds, ctx, xdrop::Mods{});
    expect(actions(p) == std::vector<DropAction>{DropAction::LoadSample} && p.skipped.size() == 1, "a Sampler's window still takes the first file only");
    ctx.target = DropTarget::Rack;
    ctx.onChannel = true;
    const xdrop::Plan r = xdrop::plan({three[0], three[1]}, kinds, ctx, xdrop::Mods{});
    expect(actions(r) == std::vector<DropAction>{DropAction::ReplaceSample, DropAction::NewSamplerChannel}, "a Sampler's row still makes a Sampler for the second file");
  }
}

void testRefused() {
  {
    const xdrop::Plan p = planOn({file("tune.mid")}, DropTarget::PluginWindow);
    expect(!p.accepted(), "window: a MIDI file is refused");
  }
  {
    const xdrop::Plan p = planOn({file("Vocals", true)}, DropTarget::PluginWindow);
    expect(!p.accepted(), "window: a folder is refused");
  }
  {
    const xdrop::Plan p = planOn({file("notes.txt")}, DropTarget::PluginWindow);
    expect(!p.accepted() && p.unsupported.size() == 1, "window: an unknown file is refused");
  }
  {  // a promised file (a download, a file another program is still writing): audio by its name, taken when here
    xdrop::Item it;
    it.name = "Take 3.wav";
    it.pending = true;
    const xdrop::Plan p = planOn({it, file("B.wav")}, DropTarget::PluginWindow);
    expect(actions(p) == std::vector<DropAction>{DropAction::LoadSample, DropAction::NewScribeChannel}, "window: a promised audio file loads like one on disk");
  }
}

void testLabels() {
  expect(std::string(browse::dropActionLabel(DropAction::NewScribeChannel)) == "New Scribe", "the new action has a name");
}

}  // namespace

int main() {
  gl::held::offerScribeForDevelopment();  // Scribe is held for 0.8.0: this test checks its drops
  testMultiFile();
  testRefused();
  testLabels();
  return finish();
}
