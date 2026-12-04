// Gridline - "scribe" pack: Scribe (gl.scribe), the note-by-note pitch editor as an instrument
// (K-84 phase 5). Its own audio (PluginState::data) plays edited (the take rendered from
// PluginState::model, engine/pitch/ScribeLink.h) in time with the song. The clip link ("Edit notes"
// on an audio clip) is the main way in; this form is for imports, the Suite and "Send to Scribe".
#pragma once

namespace gl::packs::scribe {

inline constexpr const char* kType = "gl.scribe";

enum Param : int {
  PBypass = 0,  // plays the original audio
  PFollow,      // on: plays in time with the song; off: a note plays the take from its start
  PLevel,       // dB
  PStartBeat,   // the song beat where the audio's offset plays (follow mode)
  POffset,      // seconds into the audio heard at the start beat
  PCount
};

}  // namespace gl::packs::scribe
