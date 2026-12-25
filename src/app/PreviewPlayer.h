// Gridline - K-612 / K-627: the one place that starts, stops and knows about a preview; the panel (PreviewPanel.h) shows what is said
// here. UI thread.
// What the panel follows: a sound started from the Browser, the window that opens sounds, the Playlist and the lists of the song's
// channels and sources. A sound an editor plays for itself (the pads, Loupe, Scribe, Speech, the sample pages) never takes the panel
// over; when it is the very file a panel already shows, that panel's playhead runs.
#pragma once
#include <string>
#include <vector>
#include "../core/PreviewSource.h"
#include "../engine/AudioEngine.h"

namespace gl {
class App;

namespace preview {

// Plays `s`; `from` is where it was started ("browser", "file dialog", "playlist"). `startNorm` 0..1: from there
// (`exact`: at that very point, also in time with the song). What is not in memory yet is read or made in the background and heard
// when it is there, unless something newer was asked for meanwhile.
void play(App& a, const Source& s, const std::string& from, double startNorm = -1, bool exact = false);
void stop(App& a);  // whatever sounds or is on its way
void toggle(App& a, const Source& s, const std::string& from);
// A click in the waveform: to `frame` of the sound playing, or the sound from there.
void jump(App& a, const Source& s, const std::string& from, double frame, double frames, bool exact);
// Esc: takes a queued jump back; else stops the preview. False: there is none.
bool escape(App& a);
void tick(App& a);  // once a frame

struct Now {
  Source source;
  std::string from;
  bool loading = false;   // not heard yet: read, rendered
  double waited = 0;      // ... for this many seconds
  bool inSong = false;    // as the song plays it
  explicit operator bool() const { return static_cast<bool>(source); }
};
Now now(App& a, bool editors = false);  // none while an editor plays its own; `editors`: but the file it plays, when it is a whole file
bool plays(App& a, const Source& s);  // sounds or loads
// A sound that was started somewhere else than in the Browser: the Browser's panel shows it, also when it has ended, until the user
// goes back to the selected file or starts another.
struct Elsewhere {
  Source source;
  std::string from;
};
const Elsewhere& elsewhere();
void backToSelected(App& a);

// A preview read or made elsewhere (an instrument's note) that did not come about.
void failed(App& a, uint64_t ask);

// ---- what a source is ----
std::string pathOf(App& a, const Source& s);  // its file ("" when it is gone)
std::string nameOf(App& a, const Source& s);
bool missing(App& a, const Source& s);        // the file is not there (looked at once a second; a server's never)
// A sound nobody has looked at yet (a folder outside the Browser's): its waveform, length and tempo are read in the background and
// kept in the Browser's index (`facts`); and its waveform finer than the index keeps it. Asked every frame it is shown; read once.
struct Fine {
  double frames = 0, rate = 0;
  std::vector<float> peaks;
};
const Fine* describe(const std::string& path, bool facts);  // null: not read yet
struct Uses {
  int channel = 0;  // its place in the rack, from 1
  std::vector<ObjectId> clips;  // where the song uses it, in order
};
Uses usesOf(App& a, const Source& s);
void showNextUse(App& a, const Source& s);

// ---- kept in the settings ----
bool inSong(App& a);
void setInSong(App& a, bool on);
double volume(App& a);
void setVolume(App& a, double v);

// "preview play|stop|toggle [<key>]" (keys: core/PreviewSource.h), the same for scripts and tests. False: not a command.
bool command(App& a, const std::string& what, const std::string& key);

}  // namespace preview
}  // namespace gl
