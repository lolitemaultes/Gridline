// Gridline — K-560 S9: which line or space of the drum staff each drum is written on, and with which head.
//
// One table over the General MIDI drum numbers (35..81), in the usual drum notation: the hands' stems up, the feet's
// down, crosses for cymbals and hats. No two drums of the table look the same. No interface code.
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace gl::notation {

enum class DrumHead : uint8_t { Round = 0, Cross, RingedCross, Triangle, Diamond };

struct DrumPlace {
  int step = 35;  // as Written::step on a treble staff (its lines are 30, 32, 34, 36 and 38)
  DrumHead head = DrumHead::Round;
  bool foot = false;
};

// A drum by its General MIDI number. Outside the table: below it on the bottom line, above it over the staff.
DrumPlace drumPlace(int drum);
const char* drumName(int drum);  // English, for i18n::tr; null outside the table
// The drum a pad's name says ("Closed Hat" is 42), -1: none that is known.
int drumOfName(const std::string& name);

// Which drum each key of a channel plays. By itself the General MIDI numbers; a kit with pads of its own names them.
class DrumKit {
 public:
  DrumKit();
  // A kit's pads, each with its key and its name (a second pad on a key is left out). A pad whose name says no drum gets a
  // place that no other pad has, so that two pads never look the same by accident.
  explicit DrumKit(const std::vector<std::pair<int, std::string>>& pads);
  bool operator==(const DrumKit& o) const { return drum_ == o.drum_ && names_ == o.names_; }

  DrumPlace place(int pitch) const { return drumPlace(drum_[clamped(pitch)]); }
  // The kit's own name of a key; empty: drumName's.
  const std::string& ownName(int pitch) const { return names_[clamped(pitch)]; }
  int drum(int pitch) const { return drum_[clamped(pitch)]; }
  // The key a new note on a line or space gets: the most used drum there, else the nearest line's or space's.
  int keyOn(int step) const;
  // From key to key as they stand on the staff, bottom to top: this one's position, and the key `by` positions on.
  int position(int pitch) const;
  int moved(int pitch, int by) const;
  int keys() const { return static_cast<int>(order_.size()); }

 private:
  static size_t clamped(int pitch) { return static_cast<size_t>(pitch < 0 ? 0 : pitch > 127 ? 127 : pitch); }
  void sort();
  std::array<int, 128> drum_{};          // (keys outside the kit: their own number)
  std::array<std::string, 128> names_{};
  std::vector<int> order_;               // the kit's keys, bottom to top
};

}  // namespace gl::notation
