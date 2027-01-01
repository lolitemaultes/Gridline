// Gridline — K-484: the one plugin a single-plugin file holds (Plasma.clap, Plasma.vst3,
// Plasma.component). The plugin code is compiled once per format with GRIDLINE_SINGLE (and
// GRIDLINE_SUITE=::gl::plugin::singleSuite()); each file adds a generated identity source
// (cmake/GridlineSingles.cmake: <build>/generated/singles/<suite>/<File>.cpp) defining these.
#pragma once

namespace gl::plugin {

const char* singleType();   // "gl.plasma"
const char* singleSuite();  // "gridline" or "mini"

}  // namespace gl::plugin
