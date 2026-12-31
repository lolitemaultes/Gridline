// Gridline — K-358 R3: record setups in the Record window's Inputs and monitoring page (core/RecordSetups.h):
// one row per saved setup (Recall, Rename, Delete) and "Save the current setup...".
#pragma once
#include <string>

namespace gl {
class App;

namespace recsetsui {

// The page's SETUPS section (in the Record window's form). While a take records, recalling waits (disabled).
void drawSection(App& a, bool recording);
// (dev) " <x> <x> ...": each row's Recall button left edge, last drawn.
std::string devRecallX();

}  // namespace recsetsui
}  // namespace gl
