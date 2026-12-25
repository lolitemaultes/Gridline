// Gridline - K-542 (dev and tests): the toggle draw-log. Every shared button-face helper notes, for the frame the
// dev command "togglelog" asks for, how it drew each face: on or off, whether it drew a coloured underline or a lit
// border (the old toggle-on look, which K-542 removes), and whether an "on" face is the theme's soft tint. After the
// frame is rendered one report line is printed:
//   togglelog <label>: faces N on M underlines U litedges E untinted T cut C focus F [who:N ...]
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui.h"

namespace gl::togglelog {

// True while this frame records (only on a frame the dev command asked for).
bool armed();
// One face: `who` names the helper ("TextButton", "dusk::tintSeg", ...). `tinted`: an "on" face drawn in the K-542
// tint (theme::onTint); ignored when `on` is false.
void note(const char* who, bool on, bool underline, bool litEdge, bool tinted);
// K-542: an On/Off control's name beside its pair: whether it fits whole (a site that does not needs its section
// laid out again). Printed as "  fit <who> <label> ok|cut" lines under the report. `form` (optional, printed last): "tight" =
// the pair at its compact width, "word" = the name alone on a face; a full pair prints nothing more.
void noteFit(const char* who, const char* label, bool fits, const char* form = nullptr);
// Records this frame; the report is printed after it is rendered.
// K-542: an On/Off control's spoken name ("Delay on/off"): printed as "  name <who> \"<name>\"" lines.
void noteName(const char* who, const char* name);
// K-542: a keyboard focus ring drawn this frame (counted as "focus N" in the report line).
void noteFocus();
// K-544: a value field drew a level span (fill or bar) from x0 to x1 (screen px). A span under half a pixel wide is a
// sliver (the old zero stub through the value text) and is counted as "slivers N" on the report line.
void noteSpan(const char* who, float x0, float x1);
// K-544: a field's text baseline (screen px) and the field's top and bottom: printed as "  base <who> <y0> <y1> <baseline>"
// lines, so a test can hold every field of one row to one baseline.
void noteBase(const char* who, float y0, float y1, float baseline);
// K-544: a segment of a choice track drew its label `pad` px (screen) from the nearer side of its face. Under 3 px
// it is crowded (an ellipsised label touching the next segment): counted as "segcrowd N", listed as "  segcrowd" lines.
void noteSegLabel(const char* who, const char* label, float pad);
// K-545: a field with its name at the left and its value at the right: the room (design px) between the name and the
// LONGEST value the field can show, and between the value and the drop-down arrow (under 0: no arrow). Printed as
// "  field <who> \"<name>\" <name gap> <arrow gap>" lines.
void noteField(const char* who, const char* label, float nameGap, float arrowGap = -1.0f);
// K-536: an [Off | On] pair's height in screen px, printed as "  pairheight <who> <height>" lines (one height in one section).
void notePairHeight(const char* who, float h);
// K-542: a named [Off | On] pair and the card that holds it (screen px; zeros: no card): printed as
// "  pair \"<name>\" card <x0> <y0> <x1> <y1> tight|full" lines, so a scan finds a card with pairs of two widths.
void notePair(const char* name, ImVec2 card0, ImVec2 card1, bool tight);
// K-539: where a named part was drawn (screen px): printed as "  box <who> \"<label>\" <x0> <y0> <x1> <y1>" lines, so a test
// can hold two parts apart, centre one in another, or read the pixels of one.
void noteBox(const char* who, const char* label, ImVec2 p0, ImVec2 p1);
// K-576: a switch or a choice of parameter `name` (one per plugin instance: `key`) was drawn at p0..p1 (its name and its
// pair, or two calls for one item, count as one when they touch on one row): a parameter with two of
// them in one frame prints "  twice \"<name>\" <x> <y> | <x> <y>", so a scan finds a setting drawn by two switches.
void noteSwitch(unsigned long long key, const char* name, ImVec2 p0, ImVec2 p1);
// The switches of this frame drawn in more than one place, for the editor crawl (collectSwitches(true) while it runs).
struct Twice {
  std::string name;
  std::vector<ImVec4> at;  // x0 y0 x1 y1 each, screen px
};
void collectSwitches(bool on);
bool wantsSwitches();
std::vector<Twice> twice();
void request(const std::string& label);
// Called once after ImGui::Render(): prints the waiting report.
void afterRender();

}  // namespace gl::togglelog
