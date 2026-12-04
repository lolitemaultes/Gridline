// Gridline — "modulation" pack: editor entry points shared by the pack's UI files.
#pragma once
#include "../../app/PluginSkin.h"
#include "modulation_widgets.h"

namespace gl::packs::modulation {

// Controllers (each in its own file, below).
// Peak Follower, X-Y Pad, X-Y-Z Pad, Formula Mod and Control Deck (modulation_g2ctl_ui.cpp: their own title band).
void peakEditorB(App& a, const PluginTarget& t, float width);
void xyEditorB(App& a, const PluginTarget& t, float width);
void xyzEditorB(App& a, const PluginTarget& t, float width);
void formulaEditorB(App& a, const PluginTarget& t, float width);
void surfaceEditorB(App& a, const PluginTarget& t, float width);
void envEditorB(App& a, const PluginTarget& t, float width);  // Envelope Mod, both engines (modulation_envctl_ui.cpp)
void keyEditorB(App& a, const PluginTarget& t, float width);  // Keyboard Mod (modulation_keyctl_ui.cpp)
// The Smoothing graph of Keyboard Mod: the engine's response law (KeyboardController::render).
void keyResponse(double attack, double releaseTime, double rest, double press, double release, double span, double onAt, double offAt, int n,
                 float* out);
void cvOutEditorB(App& a, const PluginTarget& t, float width);  // Voltage Out (modulation_cvout_ui.cpp)
// K-170: Voltage In and the voltage tools (modulation_cvin_ui.cpp).
void cvInEditorB(App& a, const PluginTarget& t, float width);
void openCalibration(App& a, ObjectId channel, bool input);
void tickVoltage(App& a);  // per frame: calibration window, checks, clock follow
// Routing / surface / sidechain (modulation_route_ui.cpp).
// Mixer Send, Bus Send and Bus Return (modulation_g2route_ui.cpp: their own title band).
void sendEditorB(App& a, const PluginTarget& t, float width);
void busEditorB(App& a, const PluginTarget& t, float width, bool send);
void duckEditorB(App& a, const PluginTarget& t, float width);  // Sidechain Ducker (modulation_duck_ui.cpp)
// Patch host (modulation_patcher_ui.cpp).
bool drawPatchHostEditor(EditTarget& e);

}  // namespace gl::packs::modulation
