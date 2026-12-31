// K-476 (0.8.0): what a whole-song edit replaces stays readable until the frame that is being drawn ends (Document::FrameScope):
// kept inside a frame, for undo and redo too, given back at its end, never outside one, and not more than the limit.
#include "../Check.h"
#include "core/Document.h"
#include <string>

using namespace gl;

namespace {
void rename(Document& d, const std::string& n) {
  d.editSong("rename", [&](Song& s) { s.channels[0].name = n; });
}
SongLfo named(const char* n) {
  SongLfo l;
  l.name = n;
  return l;
}
}  // namespace

int main() {
  Document d(makeEmptySong());
  while (d.song().channels.size() < 3) d.addChannel("a channel with a long name of its own", "gl.synth");
  rename(d, "the first channel, before anything");
  expect(d.replacedKept() == 0, "no frame: nothing is kept");
  const size_t patterns = d.song().patterns.size();
  const Pattern* const pat = patterns ? d.song().patterns.data() : nullptr;

  {
    const Document::FrameScope frame(d);
    size_t seen = 0;
    bool same = true;
    const Song& s = d.song();
    for (const Channel& c : s.channels) {  // as a menu that lists the channels and is clicked at its first row
      if (seen == 0) rename(d, "the first channel, renamed in the loop");
      same = same && !c.name.empty() && c.name != "the first channel, renamed in the loop";
      ++seen;
    }
    expect(seen == s.channels.size() && same, "the loop that edits goes on over the list it began with");
    expect(d.song().channels[0].name == "the first channel, renamed in the loop", "and the song has the edit");
    expect(d.replacedKept() == 1, "one edit is kept");
    expect(d.song().patterns.data() == pat && d.song().patterns.size() == patterns, "a list the edit left alone stays where it was");

    const Channel& atUndo = d.song().channels[0];
    expect(d.undo() && atUndo.name == "the first channel, renamed in the loop" && d.song().channels[0].name == "the first channel, before anything",
           "undo keeps what it replaced");
    const Channel& atRedo = d.song().channels[0];
    expect(d.redo() && atRedo.name == "the first channel, before anything" && d.replacedKept() == 3, "and redo");
    {
      const Document::FrameScope inner(d);
      rename(d, "inside a frame inside the frame");
    }
    expect(d.replacedKept() == 4, "an inner frame's end gives nothing back");

    // the LFO board: Duplicate in one LFO's menu
    const ObjectId id = d.addLfo(named("an LFO with a longer name"));
    const SongLfo* l = d.song().lfo(id);
    const size_t before = d.replacedKept();
    const ObjectId copy = d.addLfo(named("its copy"));
    expect(l && l->name == "an LFO with a longer name" && copy != kNoId && d.song().lfos.size() == 2 && d.replacedKept() == before + 1,
           "an LFO is readable after another is added");
    d.editLfo(id, "off", [](SongLfo& x) { x.on = false; });
    expect(d.replacedKept() == before + 1 && !d.song().lfo(id)->on && d.song().lfos.size() == 2, "an edit of one LFO is made in place");
    expect(d.undo() && d.undo() && d.song().lfos.size() == 1 && d.song().lfos[0].name == "an LFO with a longer name", "and undone");
  }
  expect(d.replacedKept() == 0, "the frame's end gives everything back");
  rename(d, "after the frame");
  expect(d.replacedKept() == 0, "and the next edit outside a frame keeps nothing");

  {
    const Document::FrameScope frame(d);
    for (size_t i = 0; i < Document::kReplacedMax * 3; ++i) rename(d, "name " + std::to_string(i));
    expect(d.replacedKept() == Document::kReplacedMax, "not more than the limit in one frame");
    expect(d.song().channels[0].name == "name " + std::to_string(Document::kReplacedMax * 3 - 1), "and every edit was made");
  }
  expect(d.replacedKept() == 0, "given back");
  {
    const Document::FrameScope frame(d);
    rename(d, "the next frame starts anew");
    expect(d.replacedKept() == 1, "kept again");
  }
  return finish();
}
