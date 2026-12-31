// Gridline - "scribe" pack: what a Scribe instrument's take can become, on the document alone (no interface), so
// the editor, the MCP tools and the Lua module share one implementation (0.8.0, Scribe phases D and E):
//   - the take as a file (export), as an audio clip in its place (render in place), as a linked audio clip (place
//     on the playlist: the clip link keeps the notes), as a pattern of its notes (notes to a pattern);
//   - audio into a Scribe (load, a new Scribe), a recorded take into it, the takes it can swap between.
// Every editing call is one undo step on the Document (callers may group several). Never on the audio thread.
#pragma once
#include <functional>
#include <set>
#include <string>
#include <vector>
#include "../../core/AudioBuffer.h"
#include "../../core/Json.h"
#include "../../core/Types.h"

namespace gl {
class Document;
struct Song;
}  // namespace gl

namespace gl::packs::scribe::take {

// How a new channel is made: the editor uses the app's own (mixer routing, instrument tracks); the default
// makes a plain rack channel through the Document.
using MakeChannel = std::function<ObjectId(Document&, const std::string& type, const std::string& data)>;

// A Scribe instrument's settings, read from its state (defaults for parameters an old state lacks).
struct Plugin {
  ObjectId channel = kNoId;
  std::string data, model, name;
  double startBeat = 0, offset = 0, end = 0, fadeIn = 0, fadeOut = 0, levelDb = 0;  // (fades in seconds)
  bool bypass = false, follow = true;
  ObjectId mixer = kNoId;
};
bool read(const Song& s, ObjectId channel, Plugin& p);

// The sound Scribe plays over [offset, end) of its audio (the edited take, or the original when bypassed or not
// edited), before its level and fades: rendered now (waits for the take). `sampleRate`: the audio's rate.
bool renderSpan(const Song& s, ObjectId channel, AudioBuffer& out, double& sampleRate, std::string* why);
// That sound as a WAV file (32-bit float). True when written.
bool writeSpan(const Song& s, ObjectId channel, const std::string& path, std::string* why);

// "Render in place": the take as a new audio clip at Scribe's start beat (its level and fades on the clip), on a
// new channel on Scribe's mixer track; Scribe is muted. The file goes to `dir`. The clip's id (kNoId: failed).
ObjectId renderInPlace(Document& d, ObjectId channel, const std::string& dir, std::string* why);
// "Place on the playlist": Scribe's audio as an audio clip at its start beat that keeps the notes (a clip link
// with Scribe's model), trims, fades and level; Scribe is muted. The clip's id.
ObjectId placeOnPlaylist(Document& d, ObjectId channel, std::string* why);
// "Notes to a pattern": a new channel (`instrument`, e.g. gl.trio) with a pattern of Scribe's notes (edited pitch
// rounded, velocity from the note level) and its pattern clip at the notes' place. The new channel's id.
ObjectId notesToPattern(Document& d, ObjectId channel, const std::string& instrument, std::string* why, const MakeChannel& make = {});

// Audio into Scribe `channel`: replaces its audio (its notes are found afresh; parameters kept, offset and end
// reset to the whole file). A new Scribe playing `path` beside `beside` (its mixer track and display group) at
// channel index `insertAt` (< 0: right below it).
bool loadAudio(Document& d, ObjectId channel, const std::string& path);
ObjectId newScribe(Document& d, ObjectId beside, const std::string& path, int insertAt, const MakeChannel& make = {});

// Recording (phase D): the audio clip `clip` (a recorded take) into Scribe `channel`: its file, start beat, offset
// and end; its notes found afresh. The take clip itself is muted (kept on the playlist). One undo step.
bool loadTake(Document& d, ObjectId channel, ObjectId clip);
// The recorded takes Scribe can swap between: the clips of the take group of the clip that plays Scribe's file
// (empty: not a recorded take, or a take alone), in pass order. `current`: the one Scribe holds.
std::vector<ObjectId> takesOf(const Song& s, ObjectId channel, ObjectId* current = nullptr);

// Phase C: audio clip `clip` into Scribe `scribe` (kNoId: a new Scribe at channel index `insertAt`, < 0 at the
// end): its file, start beat, trims, fades and gain, and its notes when it has a clip link. A clip Scribe cannot play
// as it is (stretched, pitched, reversed, looped, warped) is consolidated to a file in `dir` first. The clip is
// muted. One undo step. The Scribe's id (kNoId: failed, `why` says why).
ObjectId sendClip(Document& d, ObjectId clip, ObjectId scribe, int insertAt, const std::string& dir, double sampleRate, std::string* why,
                  const MakeChannel& make = {});

// Phase D: the Scribe channels a recording loads its take into (the Playback card's Record, MCP scribe_record). The
// app's recorder reads it when a recording stops.
std::set<ObjectId>& recordTargets();
// Arms (or disarms) the mixer track Scribe `channel` plays on (a free one when it plays on the master), as one undo
// step, and adds it to (or takes it from) recordTargets.
bool armRecord(Document& d, ObjectId channel, bool on, std::string* why);

// The MCP tools and the Lua module (one implementation): `op` is
//   load_audio {channel, path, mode: replace | new}   send_clip {clip, channel (none: a new Scribe)}
//   record {channel, arm}   export_audio {channel, path}   render {channel, to: clip | playlist}
//   to_pattern {channel, instrument}   takes {channel}   load_take {channel, clip}
// with channel the rack number (1 = first). Paths go through the context's checks (no check given: refused).
struct Context {
  std::string renderDir;   // where rendered and consolidated files go ("" refuses render to clip and stretched clips)
  double sampleRate = 44100;
  std::function<bool(const std::string& requested, std::string& out, std::string& err)> readPath, writePath;
  MakeChannel make;
};
struct Result {
  bool ok = false;
  std::string error, summary;
  Json data;
};
Result run(Document& d, const std::string& op, const Json& args, const Context& ctx);

}  // namespace gl::packs::scribe::take
