// Gridline — K-102: the melody generator's phrase card (core/Melody.h). A small window on the pattern
// and channel it was opened for: a few controls on one grid (range, rhythm, density, length, contour,
// phrase, chord tones, leaps, repeat, the seed); every change makes a new idea at once, shown in the
// card's strip and as outlined ghost notes in the piano roll over that pattern. Keep writes the idea
// into the pattern as one undo step; Discard (or closing) leaves the pattern as it was. Any layout:
// the card floats over Studio, Smooth, Clips and the Tracker alike (each in its own theme).
#pragma once
#include <string>
#include <vector>
#include "../core/Types.h"

namespace gl {
class App;
}

namespace gl::melodyui {

void open(App& a);  // on the current pattern and the selected channel
void close();
bool isOpen();
void drawWindow(App& a);  // (from drawDialogs)
// The idea waiting for Keep, when the card is open on this pattern and channel (pattern time).
const std::vector<Note>* ghosts(ObjectId pattern, ObjectId channel);
// Dev: "melody open|keep|discard|seed <n>|density <0..1>|state".
void devCommand(App& a, const std::vector<std::string>& args, int frame);

}  // namespace gl::melodyui
