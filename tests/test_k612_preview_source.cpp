// Gridline - K-612: the names of what a preview plays, and the numbers of its panel that need no drawing.
#include <string>
#include "Check.h"
#include "core/PreviewSource.h"

using namespace gl;
using namespace gl::preview;

int main() {
  // A key and back, for every kind; names with every awkward character.
  for (const Source& s : {fileSource("/drums/Kick: 1 #2 (\xC3\xA4).wav"), fileSource("C:\\Sounds\\a.wav"), fileSource("/b/Bank.sf2#patch=0:48"), channelSource(12), clipSource(4294967295u)})
    expect(sourceOf(keyOf(s)) == s && s, ("back from its key: " + keyOf(s)).c_str());
  expect(keyOf(fileSource("/a.wav")) == "file:/a.wav" && keyOf(channelSource(12)) == "channel:12" && keyOf(clipSource(48)) == "clip:48", "the keys as scripts write them");
  expect(channelSource(12) != clipSource(12) && !(channelSource(12) == fileSource("12")), "the same number is another thing in another kind");
  for (const char* bad : {"", "file:", "channel:", "channel:-3", "channel:3x", "channel: 3", "clip:99999999999", "clip:4294967296", "channel:0", "/a.wav", "sound:1", ":"})
    expect(!sourceOf(bad) && keyOf(sourceOf(bad)).empty(), (std::string("not a key: \"") + bad + "\"").c_str());
  expect(!fileSource("").ofSong() && channelSource(1).ofSong() && clipSource(1).ofSong() && !fileSource("/a").ofSong(), "which belong to the song");

  // Narrow or wide: no flicker at the border.
  expect(!wideFits(false, 700, 700) && !wideFits(false, 715, 700) && wideFits(false, 716, 700), "wide comes with 16 to spare");
  expect(wideFits(true, 700, 700) && !wideFits(true, 699.5f, 700), "and goes as soon as it does not fit");

  expect(changedOptions(false, 3, 0, 1) == 0, "as it comes: nothing changed");
  expect(changedOptions(true, 0, -2, 2) == (kSyncChanged | kStartChanged | kPitchChanged | kSpeedChanged), "everything changed");
  expect(changedOptions(false, 3, 2, 1) == kPitchChanged && changedOptions(false, 1, 0, 1) == kStartChanged, "one of them");
  return finish();
}
