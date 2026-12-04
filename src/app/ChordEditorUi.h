// Gridline — chord progression editor window (J-31), attached to the piano
// roll: build a progression chord by chord (key and scale, degrees,
// inversions, voicing, bass, extensions, rhythm and strum, length per chord),
// hear it, and write it into the pattern (one undo step per session).
#pragma once
#include <string>
#include <vector>

namespace gl {

class App;

namespace j31 {

void drawChordEditor(App& a);
// MIDI notes played while the editor learns a chord (App::playedNoteOn / Off).
void chordEditorNote(App& a, int pitch, bool on);
// Dev (UI checks): "chordtool": the toolbar groups and sliders as last drawn (rows, groups past the right edge).
void chordEditorDevCommand(App& a, const std::vector<std::string>& args, int frame);

}  // namespace j31
}  // namespace gl
