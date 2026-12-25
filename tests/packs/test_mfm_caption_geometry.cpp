// Gridline - Lattice (gl.matrixfm) captioned wells: the one-cycle scope's wave and the harmonic bars
// stay below their caption ("one cycle", "levels", "phases") and inside their well. The editor reads
// its geometry only from mfm::geo, so this checks what is drawn. Found by the K-539 overlap crawl on the
// K-476 track (12-17): the wave's crest and a full first harmonic bar ran through the caption.
#include <initializer_list>
#include "../../src/packs/synths/matrixfm.h"
#include "../Check.h"

using namespace gl::packs::synths::mfm;

int main() {
  // The op card's scope well is 80 design px high; check a range around it too.
  for (float h : {60.0f, 80.0f, 100.0f}) {
    const float top = geo::scopeCentre(h) - geo::scopeHalf(h) - geo::kScopeStroke;
    const float bottom = geo::scopeCentre(h) + geo::scopeHalf(h) + geo::kScopeStroke;
    expect(top >= geo::kCaptionBottom + 1.0f, "scope: the wave's crest stays below the 'one cycle' caption");
    expect(bottom <= h - 1.0f, "scope: the wave's trough stays inside its well");
  }
  // A full bar (level 1.0) in either harmonic band reaches barTop().
  expect(geo::barTop() >= geo::kCaptionBottom + 1.0f, "harmonics: a full bar stays below the 'levels' / 'phases' caption");
  return finish();
}
