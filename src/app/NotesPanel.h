// Gridline - the Notes panel (View > Panels > Notes): the project's notes and the selected track's, each a
// rich page (K-534: moved out of app/SmoothPanels.cpp unchanged; Studio and the Tracker use it).
#pragma once
#include <string>
#include <vector>

namespace gl {
class App;
}

namespace gl::notespanel {

void drawNotes(App& a);
// parts notes focus | blur | tab | set <file> | projtext | dump <file> | trackset <file> | tracktext |
// trackdump <file> | state (k112_notes_app)
bool devCommand(App& a, const std::vector<std::string>& args);

}  // namespace gl::notespanel
