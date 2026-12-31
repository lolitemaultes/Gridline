// Gridline — K-504 (GitHub #49): the interface side of Shuttle following Kerf.
#include "ShuttleKerfUi.h"
#include "../core/PluginParams.h"
#include "../engine/KerfGrid.h"
#include "../engine/Sample.h"
#include "../engine/ShuttleKerf.h"
#include "App.h"

namespace gl::shuttlekerfui {

void tick(App& a) {
  static uint64_t lastRev = ~0ull, lastGen = ~0ull;
  static bool pending = false;
  static double lastTry = -1;
  const uint64_t rev = a.doc.revision();
  const uint64_t gen = sampleCache().generation() + kerfgrid::analysisGeneration();
  if (rev == lastRev && gen == lastGen && (!pending || (a.now >= lastTry && a.now - lastTry < 0.25))) return;
  if (a.doc.groupDepth() > 0) return;  // never inside an open group (it is someone else's step)
  // After an undo the song is as it was (the patterns went back with their step): an edit now
  // would only cut off the redo.
  if (a.doc.history().canRedo()) {
    lastRev = rev, lastGen = gen, pending = false;
    return;
  }
  lastTry = a.now;
  {  // anything following at all? (most songs: nothing to do)
    bool any = false;
    for (const MixerTrack& m : a.doc.song().mixer)
      for (const EffectSlot& e : m.slots)
        any = any || (e.plugin.type == "gl.timegate" && e.plugin.params.size() > static_cast<size_t>(pp::TgFollowKerf) &&
                      e.plugin.params[pp::TgFollowKerf] >= 0.5f);
    if (!any) {
      lastRev = rev, lastGen = gen, pending = false;
      return;
    }
  }
  shuttlekerf::RefreshResult r;
  // Folded into the newest step when nothing was undone or edited since it (the Kerf edit, the
  // tempo change, the link switched on); otherwise recorded as its own step.
  a.doc.amendStep(a.doc.history().stateSerial(), [&] { r = shuttlekerf::refreshAll(a.doc, false); });
  pending = r.pending;
  lastRev = a.doc.revision(), lastGen = gen;
}

}  // namespace gl::shuttlekerfui
