// Gridline — K-358 R1: markers as locations. A marker can carry a location number (1..99, unique per
// arrangement) and a range (Marker::rangeLen > 0: from the marker to pos + rangeLen). Recalling a location
// moves the song position to it; a range location also sets the time selection (the punch range).
// Edits are one undo step each; recall is local (no undo step), like going to a marker.
#pragma once
#include <string>
#include <vector>
#include "Song.h"

namespace gl {
class Document;

namespace locations {

inline constexpr int kMaxLocation = 99;

// The marker with location `number` in the current arrangement (-1: none).
int indexOf(const Song& s, int number);
// The lowest number not used yet (0: all 99 are used).
int firstFree(const Song& s);
// One marker per number: of several with the same one the first keeps it (a file written elsewhere, two people at once).
void makeUnique(std::vector<Marker>& markers);
// Gives marker `index` location `number` (0: none). A number another marker has moves to this one.
bool setNumber(Document& d, int index, int number);
// Makes marker `index` a range to `end` (end <= its position: a point again).
bool setRange(Document& d, int index, Tick end);
// Makes marker `index` a range to the next marker (false: it is the last one).
bool rangeToNext(Document& d, int index);
// Stores a location: the marker at `pos` gets the first free number (a new marker named "Location N" when
// none is there), a range to `end` when end > pos. Returns the marker's index (-1: no number free).
int store(Document& d, Tick pos, Tick end = -1);

// Where recalling a location goes: the song position, and the time selection for a range.
struct Recall {
  bool found = false;
  Tick pos = 0;
  Tick selStart = 0, selEnd = 0;  // selEnd > selStart: a range
};
Recall recall(const Song& s, int number);

// "3 Verse" / "3 Verse (4 bars)": the label lists use.
std::string label(const Song& s, const Marker& m);

}  // namespace locations
}  // namespace gl
