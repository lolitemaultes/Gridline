// Gridline - K-492: the ink audit (dev and tests). After a frame is rendered, every run of text a window drew is
// measured against what lies under it: the window's own shapes drawn before the text, composited at the run's centre
// (opaque fills replace, translucent ones blend), within each shape's clip rectangle. Text needs 4.5:1, large text
// (24 px and up) 3:1; text in the theme's faint colour (or an editor's own, theme::quietInk, or at ImGui's disabled
// alpha) is a disabled control's: 3:1, listed apart.
#pragma once
#include <cstdint>
#include <string>

namespace gl::inkaudit {

// Measures the windows whose name contains `window` (their child windows included) after this frame is rendered;
// `label` names the report line ("inkaudit <label>: ..."); one that starts with "list" also prints every run and its place. Several requests may wait for the same frame.
void request(const std::string& window, const std::string& label);
// Called once after ImGui::Render() (and after the editor zoom has scaled its vertices): prints the waiting reports.
void afterRender();

}  // namespace gl::inkaudit
