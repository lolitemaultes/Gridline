// Gridline — K-98: Visual Project History Timeline & Checkpoints window.
#pragma once

namespace gl {
class App;
namespace historyui {

// Draws the Project History Timeline window when App::showHistoryTimeline is true.
void draw(App& a);

// K-472 V4: opens the window on its Versions filter (File > Versions..., the protection glyph).
void openVersions(App& a);
// Dev (tests, shots): the window opened on its All filter.
void openAll(App& a);
// Whether the window is open on its Versions filter (dev prints).
bool onVersions(App& a);
// Dev (tests, shots): the window takes this size on its next frame.
void devSize(float w, float h);

// Dev/visual-proof helper: populates realistic session history steps and named checkpoints.
void populateDemo(App& a);

}  // namespace historyui
}  // namespace gl
