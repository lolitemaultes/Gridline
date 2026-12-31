// Gridline — K-358 R1: locations in the app (core/Locations.h): recall (it waits while a take records),
// the ruler marker menu's Location items, the time selection's "New range location", the Record window's
// Locations page and the key commands location.recall1..9 / location.store (no default keys).
#pragma once
#include <string>

namespace gl {
class App;

namespace locui {

// Recalls location `number`: the song position (Song mode) and, for a range, the time selection (the punch
// range). While a take records, it waits until the take stops (and says so).
void recall(App& a, int number);
// Stores a location: the time selection as a range when there is one, else at the song position.
void store(App& a);
// Once a frame: a recall that waited for the take runs when it stops.
void tick(App& a);
// The ruler marker menu's items for marker `index` (Location number, range).
void markerMenuItems(App& a, int index);
// The time selection's item: "New range location from the selection".
void selectionMenuItem(App& a);
// The Record window's Locations page.
void drawPage(App& a, bool recording);
// The location recalled last (0: none, or it was removed); the next / previous location number from `from` in
// direction `dir` (0: none).
int lastRecalled(App& a);
int stepFrom(App& a, int from, int dir);
// Dev report: "pending <n> take <0|1> sel <a>-<b> locations <number>@<pos>[-<end>] ... recallx <x> ..." (the Locations
// page rows' Recall button left edges, last drawn).
std::string devReport(App& a);

}  // namespace locui
}  // namespace gl
