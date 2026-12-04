// Gridline - K-405 Braid: the Device chain's graph view (option B, "Board").
//
// The same chain as Row view (the channel's instrument, then its mixer track's slots) drawn as one
// board of cards on a snapped grid with square cables: the channel zone left of a dashed seam, the
// mixer track zone right of it. Straight runs stay plain slots; each branched part is one Junction
// (packs/modulation/braid.h does every edit, one undo step each). Calm at rest: one quiet cable
// colour, modulation and sidechain cables hidden until a card is selected or Show turns them on.
// The right column shows the Front panel (6 of up to 16 knobs, snapshots), the board's figures, and
// the picked device's connections. Space opens the picked device on the board (the board makes
// room); built-ins draw their controls there, installed plugins keep their own window.
//
// Row / Braid is a per-person, per-layout choice (settings ui.braid.<layout>), never shared.
#pragma once
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../core/Types.h"

namespace gl {
class App;
struct ParamId;

namespace braidui {

// Braid is the chosen view in the layout on screen.
bool enabled(App& a);
void setEnabled(App& a, bool on);

// The Row | Braid switch at `p` (screen), `h` tall; returns its width. Its buttons are labelled
// "Row" and "Braid" (dev input "atitem").
float drawSwitch(App& a, ImDrawList* dl, ImVec2 p, float h);
float switchWidth();

// The whole Braid view (toolbar, board, right column, status line) in the region left at the
// cursor. `channel` may be kNoId (a bus or the master: its track zone only).
void draw(App& a, ObjectId channel, ObjectId track);

// Row view's "Edit graph" on a Junction card: switches to Braid with that island picked.
void editGraph(App& a, ObjectId track, int slot);

// "Add to Front panel" for a parameter's menu (PluginUI's paramMenu): shown when the parameter
// belongs to a chain device (a channel's instrument or a mixer slot). Returns true when it drew.
bool frontPanelMenuItem(App& a, const ParamId& pid);

// Dev / test commands: `parts braid on|off|state|select <key>|open <key>|add <type> [after]|
// wire <from> <port> <to> <port>|split <key> copy|bands2|bands3|layer <type>|tidy|fit|front <key> <param>|
// snapshot <name>|recall <i>|bypass <key>|remove <key>|show mod|sc on|off|save <name>|load <name>`.
bool devCommand(App& a, const std::vector<std::string>& args);

}  // namespace braidui
}  // namespace gl
