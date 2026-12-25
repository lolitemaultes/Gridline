// Gridline - K-543 gate (tests only): an editor title band that keeps the editor's own controls under the shared plugin
// header is a second top row. With GL_HEADER_CHECK set, the band helpers (spacefx k401fx_ui.h, dynamics dyn_dusk_ui.h,
// synths synths_dusk_ui.h) print "B2BAND <type> <right slot px>" once per type; k543_header_one_row_app counts them
// against tests/k543_band_rows.tsv (shrink-only). Off (the normal case) it is one branch.
#pragma once
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>

namespace gl::packs::hdrband {

inline void report(const char* type, float rightSlotW) {
  static std::set<std::string> seen;
  if (!type || !seen.insert(type).second) return;
  std::fprintf(stderr, "B2BAND %s %.0f\n", type, static_cast<double>(rightSlotW));
}

}  // namespace gl::packs::hdrband
