// Gridline — the side-by-side mixer's zones (MixerLayout.h): the master zone spans every row, the
// strips zone keeps to its content, and the inspector takes the rest or the width it was dragged to.
#include <cmath>
#include <string>
#include "Check.h"
#include "../src/core/MixerLayout.h"

using namespace gl;

int main() {
  // Strips per row.
  expect(mixlayout::perRow(16, 1) == 16, "one row holds every strip");
  expect(mixlayout::perRow(16, 2) == 8, "two rows split the strips");
  expect(mixlayout::perRow(15, 2) == 8, "an odd count rounds up");
  expect(mixlayout::perRow(0, 3) == 0, "no strips, no columns");
  expect(mixlayout::perRow(5, 9) == 2, "rows are at most four");

  // Side by side: the content of two rows of eight and one of sixteen.
  mixlayout::WideInput in;
  in.width = 1300, in.middle.assign(16, false), in.rows = 2;
  mixlayout::Wide w = mixlayout::wide(in);
  expect(!w.scrolls && w.whole == 8, "two rows of eight fit in 1300");
  expect(w.stripW == 84 && w.masterW == 108, "few strips stretch to their limit, the master with them");
  expect(w.contentW == 108 + 12 + 8 * 86 - 2 + 2 + 40 + 8 + 16, "content width of two rows of eight");
  expect(w.inspectorW + w.contentW + 6 == 1300, "strips at their limit: the inspector takes the rest, only the margin is empty (K-338)");
  in.rows = 1;
  w = mixlayout::wide(in);
  expect(w.scrolls && w.inspectorW == 320, "one row of sixteen scrolls beside the automatic inspector");
  // The inspector: its automatic width while the strips scroll.
  auto insp = [&](float width, float dragged, int size, bool shown = true) {
    mixlayout::WideInput q;
    q.width = width, q.preferred = dragged, q.size = size, q.inspector = shown, q.middle.assign(60, false);
    return mixlayout::wide(q).inspectorW;
  };
  expect(insp(1000, 0, 1) == 270, "automatic: 27 percent");
  expect(insp(2000, 0, 1) == 320, "automatic: at most 320");
  expect(insp(640, 0, 1) == 240, "automatic: at least 240");
  expect(insp(1300, 500, 1) == 500, "a dragged width is kept");
  expect(insp(1300, 100, 1) == 240, "a dragged width is at least the minimum");
  expect(insp(700, 690, 1) == 700 - mixlayout::kStripsMinW, "a dragged width leaves the strips some room");
  expect(insp(2600, 2000, 1) == mixlayout::kInspectorMostW, "a dragged width has a limit (K-629)");
  // GitHub #93 item 2: Compact strips start the inspector at 200 px and each size keeps its own dragged width.
  expect(mixlayout::inspectorMinW(0) == 200 && mixlayout::inspectorMinW(1) == 240 && mixlayout::inspectorMinW(2) == 240, "the narrowest inspector per strip size");
  expect(insp(1440, 0, 0) == 200 && insp(2560, 0, 0) == 200, "compact: automatic 200 at any width");
  expect(insp(1440, 0, 2) == 320, "wide: as normal");
  expect(insp(1440, 150, 0) == 200, "compact: a drag stops at 200");
  expect(insp(1440, 220, 0) == 220, "compact: a drag of 220 is kept");
  expect(insp(1440, 220, 1) == 240, "normal: a drag stops at 240");
  expect(std::string(mixlayout::inspectorWidthKey(0)) == "ui.mixerInspectorW.compact", "compact's own width key");
  expect(std::string(mixlayout::inspectorWidthKey(1)) == "ui.mixerInspectorW", "normal keeps the K-338 key");
  expect(std::string(mixlayout::inspectorWidthKey(2)) == "ui.mixerInspectorW.wide", "wide's own width key");
  expect(std::string(mixlayout::inspectorWidthKey(7)) == "ui.mixerInspectorW", "an odd size: the normal key");
  // Hidden: the strips take the whole width.
  in.inspector = false;
  w = mixlayout::wide(in);
  expect(w.inspectorW == 0 && w.stripsW == 1294, "hidden: the strips take the width, less the margin");

  // GitHub #93 item 3: the inspector's sections fold (-1 automatic, 0 open, 1 folded); the EQ starts
  // folded while the track's EQ is flat; folded, it shows a one-line summary.
  expect(!mixlayout::sectionFolded(-1, false), "automatic: open");
  expect(mixlayout::sectionFolded(-1, true), "automatic: folded when the section says so (a flat EQ)");
  expect(!mixlayout::sectionFolded(0, true), "the user's open wins over a flat EQ");
  expect(mixlayout::sectionFolded(1, false), "the user's fold wins over a shaped EQ");
  const float flat[3] = {0, 0, 0}, freqs[3] = {120, 2400, 8000};
  expect(mixlayout::eqSummary(flat, freqs) == "Flat", "a flat EQ: Flat");
  const float oneBand[3] = {0, 3, 0};
  expect(mixlayout::eqSummary(oneBand, freqs) == "+3.0 dB at 2.4k", "one band: its gain and frequency");
  const float cut[3] = {-4.5f, 0, 0};
  expect(mixlayout::eqSummary(cut, freqs) == "-4.5 dB at 120", "a cut below 1 kHz: whole hertz");
  const float three[3] = {1, -2, 6};
  expect(mixlayout::eqSummary(three, freqs) == "+6.0 dB at 8.0k, 2 more", "several bands: the biggest first, then how many more");
  const float twoBands[3] = {1, 0, -2};
  expect(mixlayout::eqSummary(twoBands, freqs) == "-2.0 dB at 8.0k, 1 more", "two bands");
  const float hi[3] = {0, 0, 2};
  const float hiF[3] = {120, 2400, 12500};
  expect(mixlayout::eqSummary(hi, hiF) == "+2.0 dB at 12.5k", "above 10 kHz: one decimal");

  // The master zone's height: every row, band and gap.
  expect(mixlayout::masterZoneH(1, 400, 14, 6) == 400, "one row: one strip high");
  expect(mixlayout::masterZoneH(2, 400, 14, 6) == 820, "two rows: both rows and the band and gap between");
  expect(mixlayout::masterZoneH(9, 100, 0, 6) == 418, "at most four rows");
  return finish();
}
