// Gridline — K-128: the Score editor (Grand / Treble / Bass staff, vector notation, interactive editing).
// K-534: moved unchanged out of the Smooth panels; its home is a part in every layout (homes row N15).
#pragma once
#include <string>
#include <vector>

namespace gl {
class App;
}

namespace gl::scorepanel {

// The Score part (Grand / Treble / Bass staff, vector notation, interactive editing).
void drawScore(App& a);
// Opens it and brings it to the front (in the Tracker: its page).
void open(App& a);
// Its window where no layout draws one (the Gridline plugin).
void drawWindow(App& a);

// Dev commands ("parts score ..."). Returns true if handled.
bool devCommand(App& a, const std::vector<std::string>& args);

}  // namespace gl::scorepanel
