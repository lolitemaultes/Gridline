// Gridline - K-404: Studio inline Device chain panel.
//
// Draws the selected channel's instrument followed by its mixer track's effect slots (including
// Junction / Junction FX) in a horizontal, height-snapped scrollable row. Built-in editors scale
// crisply to fit the panel height; installed plugins show a compact card with Show its window
// (native view embedding is 0.8.0). Collapsed and off-screen devices execute zero editor draw calls.
#pragma once
#include <string>
#include <vector>
#include "../core/Types.h"

namespace gl {
class App;

namespace devchainui {

// Draws the Studio inline Device chain inside the current window/child region.
void draw(App& a);

// K-569: whether a click on `channel` in the rack, or adding it, shows its plugin here instead of in a window:
// "ui.pluginsInDeviceChain" is on, this is Studio with the chain in view in its Row view (not Braid, closed,
// folded or behind another tab), and the plugin can be drawn inside it.
bool takesChannel(App& a, ObjectId channel);
// Shows it: selects the channel, unfolds its card, brings the chain to the front and closes the plugin window
// that a click on the channel would have changed. False, with nothing done, when takesChannel says no. An
// installed plugin that turns out not to open inside Gridline gets its window.
bool showChannel(App& a, ObjectId channel);

// Dev/test commands (`parts chain stats|collapse|expand|add|remove|move|bypass|scroll ...`).
// Returns true if the command was handled.
bool devCommand(App& a, const std::vector<std::string>& args);

}  // namespace devchainui
}  // namespace gl
