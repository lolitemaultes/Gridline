// Gridline — "modulation" pack: editor entry points used by the application
// (channel settings window, knob context menu) besides drawEditor().
#pragma once
#include "../../app/PluginUI.h"

namespace gl::packs::modulation {

// The channel's note effects (channel window, clip window, Tracker): the chain (add, order, switch, remove) with the
// chosen effect's editor, as one card of `width`; a row or, where it is narrow, a list (K-630, notefx_chain_ui.cpp).
// `framed` false: inside a module that has the title and the frame already (the Audio clip window).
void drawChannelNoteFx(App& a, ObjectId channel, float width = 648.0f, bool framed = true);
void drawNoteFxCard(App& a, ObjectId channel, float width, bool framed = true);
// Adds a note effect at `index` (-1: the end), chooses it and scrolls to it where the card shows; a notice when the
// chain is full. Every "add" in the app goes through it.
bool addNoteFxTo(App& a, ObjectId channel, const std::string& type, int index = -1);
void showNoteFx(ObjectId channel, int index);  // chooses it, scrolled into view
std::string noteFxFullText();                  // why no more can be added (translated)
// The list alone (one effect per line, the same rows), for a card with a header of its own: the Device chain. A click on
// a row opens its settings in the channel window. Returns the height drawn; 180 is the smallest width.
float drawNoteFxRows(App& a, ObjectId channel, float width);
// The add list for such a header's button (b0..b1), after ImGui::OpenPopup("##addnotefx") under the same ID.
void noteFxAddPopup(App& a, ObjectId channel, ImVec2 b0, ImVec2 b1);
void drawNoteFxDevRows(App& a);  // (dev)
bool noteFxChainDevCommand(App& a, const std::string& cmd, const std::vector<std::string>& args);  // "notefx"
// One note processor's editor (channel, index in Channel::noteFx).
void drawNoteFxEditor(App& a, ObjectId channel, int index, float width);
// Note processors that also open in their own window (notefx_popout_ui.cpp): open / close one, open it or bring it to the front,
// keep it on its processor when the chain is reordered, draw the open ones (every frame) and the dev command.
bool noteFxWindowOpen(ObjectId channel, int index);
void toggleNoteFxWindow(App& a, ObjectId channel, int index);
void openNoteFxWindow(App& a, ObjectId channel, int index);
void noteFxMoved(ObjectId channel, int from, int to);
void noteFxInserted(ObjectId channel, int at);
void noteFxRemoved(ObjectId channel, int at);
void drawNoteFxWindows(App& a);
bool noteFxDevCommand(App& a, const std::string& cmd, const std::vector<std::string>& args);

// Closes the "Voltage calibration" window (opened from Voltage Out and Voltage In); a running measurement stops.
void closeCalibration();

// The knob context menu's Modulate submenu (0.7.8: every source in one place: the LFO board's LFO,
// Chaos and Random, macros, controller plugins; the settings of what moves it now). Call inside
// an open popup; false when the parameter takes no modulation (nothing drawn).
bool drawLinkMenu(App& a, ParamId pid);
// Modulate's "Remove all modulation": every source's link to `pid`, one undo step.
void removeAllModulation(App& a, ParamId pid);
// The "<source> settings" submenu of the one macro or controller link `link` driving `pid`.
void drawLinkSettings(App& a, ParamId pid, const ModLink& link);
// Draws the live (modulated) value of a linked knob as a marker on its arc.
// `center`/`radius` describe the knob; does nothing for unlinked parameters.
void drawModulationMarker(App& a, ParamId pid, ImVec2 center, float radius);

}  // namespace gl::packs::modulation
