// Gridline - K-358 R4: comp versions in the interface (engine/CompVersions.h).
// One set of choices everywhere: the versions (a tick on the active one), New comp version, Rename...,
// Delete this version. Studio: a chip at the right of a take track's name line and the take lanes'
// menu; every layout: a Comp row per track on the Record window's Takes page. Each choice is one undo step.
#pragma once
#include <string>
#include <vector>
#include "imgui.h"
#include "../core/Types.h"

namespace gl {
class App;
struct Song;
}

namespace gl::compui {

// The take group whose versions a track shows (its first; kNoId: none).
ObjectId groupOf(const Song& s, int track);
// Menu rows for the track's take groups (one group: its rows; several: a submenu per group). On a locked track: shown, disabled.
void menuItems(App& a, int track);
// Why the row just drawn is disabled, in the status line while the pointer is on it ("This track is locked").
void lockedHint(App& a, bool locked);
// Flatten the comp of these groups, asking first when some keep other versions ("they go").
void flatten(App& a, const std::vector<ObjectId>& groups, const std::string& dir);

// Studio: the comp chip on a take track header's handle line, right after the "..." handle.
// The room the track's mode controls keep at the right of that line (arm and monitoring, or the note arm).
float controlsRoom(App& a, int track);
// Which chip fits in `room`: 0 none (no take lanes, or too narrow), 1 the version's name, 2 its number.
int chipForm(App& a, int track, float room);
float chipWidth(App& a, int track, bool number = false);
// Draws the chip in [x0, x1] with its text's top at `y`. True when the pointer is on it.
bool drawChip(App& a, ImDrawList* dl, int track, float x0, float x1, float y, bool hovHead, bool number = false);
// Opens the chip's menu for the track under `anchor`; chipMenu draws it (once per frame, after the playlist).
void openChipMenu(int track, ImVec2 anchor);
void chipMenu(App& a);

// The Record window's Takes page: the track's Comp row (versions as buttons, New, Rename..., Delete).
void takesRow(App& a, int track, bool recording);

// Commands: next (+1) or previous (-1) comp version of the selected clip's take group, else of the first
// take track with versions.
void stepCommand(App& a, int dir);

// Dev geometry for the "comps" report: whether the track's name was cut (Playlist), where the Takes page's
// take info column starts (RecordRowsUi).
void noteHeader(int track, bool nameCut);
void noteInfoX(float x);

// Dev input: "comps" prints every group's versions; "comps new|switch|step|rename|delete <track> [index|dir] [name]".
bool devCommand(App& a, const std::string& cmd, const std::vector<std::string>& args, int frame);

}  // namespace gl::compui
