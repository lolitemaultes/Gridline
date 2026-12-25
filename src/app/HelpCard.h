// Gridline — K-482 H5: the help card (HELP_PLAN §5.2). F1 (help.context) over any element opens a card beside it:
// title, summary, body, "How to use" (the control type's topic), keys, related topics and "Show me". With no named
// element under the pointer it shows the topic of the window under it. Esc, F1 again, or the pointer moving well
// away closes it. The card only reads: it never changes the song.
#pragma once
#include <string>

#include "imgui.h"

namespace gl {
class App;
namespace gsf::help {
struct Topic;
class TopicSet;
}  // namespace gsf::help
namespace helpcard {

// help.context: the card for the element under the pointer (resolved after the next named frame).
void openAtPointer();
// The card for a known path (a menu's Help row, a related topic, What's this), beside `anchor` (min, max).
void open(const std::string& path, ImVec2 anchorMin, ImVec2 anchorMax, const std::string& title = {});  // title: the element's
                                                                                                        // name when it has no topic
// The card with its element outlined at once ("Show me" in the Help window).
void showMe(const std::string& path, ImVec2 anchorMin, ImVec2 anchorMax);
void close();
bool isOpen();
// K-621: a plugin has a window per instance: the card and What's this? belong to the one they were opened in. Call it
// with that window's ImGui context current, before the context goes.
void windowGone();
// Once per frame right after ImGui::NewFrame (the frame just drawn is complete: F1 finds its element there).
void frameBegin();
// Once per frame, after the windows and before ImGui::Render.
void draw(App& a);

// What's this? (help.whatsThis, HELP_PLAN 5.3): a click on any element opens its card instead of acting; hovering
// outlines the element; a strip at the top says so. Esc closes an open card first, then leaves the mode.
void setWhatsThis(bool on);
bool whatsThis();

// HELP_PLAN 5.5: a control's right-click menu ends with "Help: <title>   F1". noteMenuOwner(min, max) when the menu
// opens on a control (its rectangle); menuRow() last in the menu draws the row (nothing when the control has no path).
void noteMenuOwner(ImVec2 itemMin, ImVec2 itemMax);
// The same for an owner known by its path (a clip on the playlist's canvas, which is not an item of its own); the
// card opens at the point where the menu was opened. Call it in the menu each frame (only a new path resets).
void noteMenuOwnerPath(const std::string& path);
void menuRow(const char* label = nullptr);  // label: the control's name as the menu header shows it ("Pan")
// Dev (tests): the menu's geometry on its first visible frame and now: "first x y w h now x y w h" ("none" before one).
std::string menuGeometry();

// Dev (tests): "open <path> | <title> | <chain>" or "closed".
std::string describe();

// The card's way of showing topic text, shared with the Help window (H6).
namespace text {
std::string nameOf(const std::string& path);  // "addFolder" -> "Add folder": a name for an element with no topic
std::string keepUnits(std::string s);         // "+24 dB" stays on one line
void paragraphGap();
// wrapped, at the current colour; #52: a numbered topic shown for the element at `path` names its numbers (fillNumbers)
void bodyText(const gsf::help::TopicSet& ts, const gsf::help::Topic& t, bool gapBefore, const std::string& path = {}, const std::string& plugin = {});
void caption(const char* text);                                                          // a section caption ("Keys")
}  // namespace text

}  // namespace helpcard
}  // namespace gl
