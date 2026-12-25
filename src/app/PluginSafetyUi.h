// Gridline K-473: what the start tells the user about installed plugins that closed Gridline last time
// (host/PluginHealth.h): one moved to its own process (OK, or keep it inside Gridline), or one Gridline
// asks about (run it in its own process, leave it, or do not load it for now).
#pragma once
#include <string>
#include <vector>

namespace gl {
class App;
}

namespace gl::pluginsafetyui {

// After crashui::startup has collected the reports (UI thread).
void startup(App& a);
// At the root level, when no crash report pop-up is up (crashui::draw).
void draw(App& a);
// Notices waiting or showing (tests).
size_t pending();
// K-473 S5: starts Gridline again, in safe mode or normally (asks about unsaved work first).
void restart(App& a, bool safeMode);
// Dev input: "pluginsafety state | press <button> | prefs | report | plugins | safemode".
bool devCommand(App& a, const std::vector<std::string>& args, int frame);

}  // namespace gl::pluginsafetyui
