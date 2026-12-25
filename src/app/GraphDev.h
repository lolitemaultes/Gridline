// Gridline - K-538 dev / test hook (--dev-input "dot <name>"): where a graph's live dot should be across, from the
// engine's own position (the x the engine reads its shape at, logical px of the editor): "dot" then also checks the
// drawn dot's x against it. Kept apart from PluginUI.h so a graph that reports it rebuilds alone.
#pragma once
#include <string>

namespace gl::pui {
void devDotWant(const std::string& name, float x);   // design px of the editor being drawn
bool devDotWanted(const std::string& name, float& x);  // where it shows on screen; false: none reported
// (--dev-input "devview <name> <a> <b>"): a view a test asks a graph to show (zoom / scroll), taken once by the graph
// on its next frame; what a and b mean is the graph's (Kerf's "kerf.wave": centre on marker a, b frames per pixel).
void devViewRequest(const std::string& name, double a, double b);
bool devViewTake(const std::string& name, double& a, double& b);
}  // namespace gl::pui
