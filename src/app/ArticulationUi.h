// Gridline - articulation maps in the app (core/Articulations.h): the map editor of a channel, and the
// rows in the piano roll that show and set each note's articulation.
#pragma once
#include <functional>
#include <set>
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../core/Remote.h"
#include "../core/Song.h"

namespace gl {
class App;
}

namespace gl::artui {

void openEditor(App& a, ObjectId channel);
void draw(App& a);  // per frame
// A message of a MIDI keyboard: a switch being learned takes it.
void midi(App& a, const MidiMessage& m);
// The articulation new notes of the channel get (an Articulation::id; 0: it has no map).
int current(ObjectId channel, const std::vector<Articulation>& map);
// The rows of the note menu ("Articulation" and its submenu).
void noteMenu(App& a, bool enabled);
// Gives a new channel the keyswitches of the SFZ file it plays: now, or once a file on a network drive has been read.
void fillNew(Channel& c);
void reset();  // another project is open

// The rows in the piano roll. Height 0: the channel has no map.
float stripHeight(App& a, const Channel* c, float canvasH);
bool stripScrolls(App& a, const std::vector<Articulation>& map, float height);  // the wheel over it is its own
struct StripView {
  ObjectId pattern = kNoId, channel = kNoId;
  const std::vector<Articulation>* map = nullptr;
  const std::vector<Note>* notes = nullptr;
  std::vector<float> x0, x1;  // each note's box
  const std::set<size_t>* selected = nullptr;
  float left = 0;             // the names start here
  ImVec2 min, max;            // the rows beside the grid
  bool hovered = false, active = false;
};
// Draws the rows and handles the pointer over them. `set(notes' indices, id, key)` changes notes (one
// undo step per key). True when the pointer is theirs this frame.
bool strip(App& a, ImDrawList* dl, const StripView& v, const std::function<void(const std::vector<size_t>&, int, uint64_t)>& set);

// Dev (UI checks): "artic open <channel>|channel <n>|learn <row>|fold|dump".
void devCommand(App& a, const std::vector<std::string>& args);

}  // namespace gl::artui
