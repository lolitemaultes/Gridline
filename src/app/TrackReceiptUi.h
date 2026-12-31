// Gridline - J-219: Track Receipt (Help > Track Receipt...). Which parts of
// which original recordings the project uses, to help fill in a sample
// license (for example on Tracklib). Three pages: the picker (every audio file
// the project uses, grouped by song, licensed samples ticked), the measurement
// (an offline pass over the project on a background thread, with progress and
// Cancel) and the results (seconds per original song, tier, the parts used and
// where they come from, the fields to fill in). "Save Track Receipt" writes
// "<project>_trackreceipt.xml" (a spreadsheet); "View results" writes the PDF
// and opens it. The typed fields are saved in the project (Song::trackReceipt).
#pragma once

#include <string>
#include <vector>

namespace gl {

class App;

namespace receiptui {

void open(App& a);
void close();  // K-112 (dev): the layout inventory closes it again
// Every frame (from drawDialogs).
void draw(App& a);
// App exit: a running measurement is cancelled and joined.
void shutdown();
// Settings > General: "Look up Tracklib licence details online" (receipt.lookupOnline).
void settingsSection(App& a);
// K-321m (dev): `receipt parts` the timelines' parts and their owners; `receipt jump <part> [timeline]` goes to
// a part's first owner as a click does, and prints where the app is then; `receipt state` prints that alone;
// `receipt hover <part> [frames]` points at a part of the first timeline; `receipt scroll <y>` holds the results list
// at y (-1: free); `receipt geom` prints the last
// frame's timeline geometry (waveform colour and columns, the tooltip, the part and its row, the window).
void devCommand(App& a, const std::vector<std::string>& args, int frame);

}  // namespace receiptui

}  // namespace gl
