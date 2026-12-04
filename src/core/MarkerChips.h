// Gridline - c080-hype-bugs: where the ruler draws its marker chips. Markers at the same place (a key
// marker and a section marker both on bar 1) sit side by side instead of on top of each other, and no
// chip runs into the chip of the next place: a name that has no room is cut with an ellipsis (at least
// `minW` wide), and a chip with no room at all is left out (the drawn chips' tooltip names it).
// Pure layout in pixels, so every ruler (Studio, Smooth, Clips) shares it and tests can check it.
#pragma once
#include <vector>

namespace gl::markerchips {

struct Item {
  float x = 0;         // the marker's place on screen
  float want = 0;      // the chip's natural width (its name and padding)
  int order = 0;       // among markers at the same place: lower first (sections before keys)
  float extendTo = 0;  // a chip that reaches toward the next marker (Smooth's bands): its natural end; 0 = none
};

struct Chip {
  float x0 = 0, x1 = 0;
  bool shown = false;
  bool cut = false;   // narrower than it wants: its name is drawn with an ellipsis
  int group = -1;     // markers at the same place share a group (in place order)
  int groupSize = 0;  // how many markers are at that place
};

// One chip per item, in the items' order. `gap` separates chips; `rightLimit` bounds the last place's chips.
std::vector<Chip> layout(const std::vector<Item>& items, float minW, float gap, float rightLimit);

}  // namespace gl::markerchips
