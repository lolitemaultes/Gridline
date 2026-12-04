// Gridline — K-98: Visual Project History Timeline & Checkpoints window.
#pragma once

namespace gl {
class App;
namespace historyui {

// Draws the Project History Timeline window when App::showHistoryTimeline is true.
void draw(App& a);

// Dev/visual-proof helper: populates realistic session history steps and named checkpoints.
void populateDemo(App& a);

}  // namespace historyui
}  // namespace gl
