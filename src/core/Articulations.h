// Gridline - articulation maps (Channel::articulations): edits that keep the notes in step, copying
// notes between maps, map files, and the map an SFZ instrument describes.
#pragma once
#include <string>
#include <vector>
#include "Song.h"

namespace gl {
class Document;
namespace sfz {
struct Instrument;
}
}  // namespace gl

namespace gl::arts {

using Map = std::vector<Articulation>;

bool sameSwitch(const Articulation& a, const Articulation& b);
// Whether another entry of the map has the switch of entry `i`.
bool switchTaken(const Map& map, size_t i);
// "Key C-1 (0)" with the piano roll's names (60 = C4), "CC 32 = 56", "Program 5".
std::string switchText(const Articulation& a);
// A new entry for the map: the next free key after its last one, a colour of its own.
Articulation fresh(const Song& s, ObjectId channel);
// Changes a channel's map in one undo step; notes of an articulation that went play the first again.
bool edit(Document& d, ObjectId channel, const std::string& label, const Map& map, uint64_t mergeKey = 0);
// Notes copied from a channel with map `from`: the articulation of the same name in `to`, or the same entry
// renamed since, else its first.
void carry(std::vector<Note>& notes, const Map& from, const Map& to);
// A map read from a file put on a channel: entries of a name the channel has keep their id, so its notes keep theirs.
Map adopt(const Map& loaded, const Map& current);

// The keyswitches of an SFZ instrument, its default first. Empty when it has none.
Map fromSfz(const sfz::Instrument& ins);

bool saveMap(const std::string& presetRoot, const Map& map, const std::string& relName);
bool loadMap(const std::string& file, Map& out);

}  // namespace gl::arts
