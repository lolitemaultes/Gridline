// Gridline - K-475: accessibility dev checks (drawn only when a dev flag asks).
#pragma once

namespace gl::a11ydev {

// K-475 A1: `--show motion-check` draws a small window with one of each
// shared decorative motion (a pulsing status dot, a spinner, loading stripes),
// so an app test can compare two frames taken 100 ms apart: identical while
// animations are off (or the system asks for reduced motion).
void showMotionCheck(bool on);
void drawMotionCheck();

}  // namespace gl::a11ydev
