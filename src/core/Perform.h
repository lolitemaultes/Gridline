// Gridline - K-100: the Pads view's performance model (the crossfader, the performance macros, loop
// layers and "Make a clip grid from this song").
//
// Everything here is song data edited through the Document: one undo step per action, shared with
// collaborators like any other edit. Launches, the controller box and the selection stay each
// person's own (they are never song data).
//
// - The crossfader: Song::perform.xfade (0 = all A .. 1 = all B) and its curve; each playlist track
//   picks a side (PlaylistTrack::xfade). It is the song parameter {kSongId, kXfadeIndex}, so it can be
//   automated, linked to a controller or driven by a macro. The engine scales the mixer tracks a
//   track plays into (trackmodes::playedMixers) by xfadeGain, in its strip gain stage (ramped).
// - The performance macros: eight song-wide macro knobs (Song::perform.macros), the macro parameters
//   of the song ({kSongId, kLayerMacroBase + k}); a right-click on any parameter links it to one
//   (core/Macros.h treats the song as the owner of these eight).
// - Loop layers (Clip::layers): each record pass over a playing clip of the clip grid is a layer of
//   that clip; layers can be muted, soloed, given a gain, undone (newest first), cleared or merged
//   into the clip. At most kMaxClipLayers; then "Merge layers" first.
#pragma once
#include <string>
#include <vector>
#include "Params.h"
#include "Song.h"

namespace gl {
class Document;
}

namespace gl::perform {

// ---- parameters -------------------------------------------------------------------------------
inline constexpr uint32_t kXfadeIndex = 70;  // {kSongId, 70}: the crossfader position (0..1)
inline ParamId xfadeParam() { return {kSongId, kXfadeIndex}; }
inline ParamId macroParam(int k) { return layerMacroParam(kSongId, k); }
inline bool isXfadeParam(ParamId p) { return p.owner == kSongId && p.index == kXfadeIndex; }
inline bool isMacroParam(ParamId p) {
  return p.owner == kSongId && p.index >= kLayerMacroBase && p.index < kLayerMacroBase + static_cast<uint32_t>(kPerfMacros);
}
inline bool isPerformParam(ParamId p) { return isXfadeParam(p) || isMacroParam(p); }

// ---- crossfader -------------------------------------------------------------------------------
inline constexpr int kXfadeCurves = 3;  // smooth (equal power), sharp cut, linear
const char* xfadeCurveName(int curve);
// "A", "B" or "" (side 0: none).
const char* sideName(int side);
// The gain of a track on `side` (1 A, 2 B; 0: always 1) with the crossfader at `pos` (0..1). Pure and
// allocation free: the audio thread calls it every control block. Smooth: equal power (both sides at
// -3 dB in the middle); sharp cut: full level until the far end's last 5 %; linear: straight.
float xfadeGain(float pos, int curve, int side);

// ---- performance macros -----------------------------------------------------------------------
// "Macro 3" or the name given to it.
std::string macroName(const Song& s, int k);
// The links macro k drives.
std::vector<const ModLink*> macroLinks(const Song& s, int k);

// ---- loop layers ------------------------------------------------------------------------------
// The layer plays: not muted, and when any layer of the clip is soloed, soloed itself.
bool layerAudible(const Clip& c, size_t i);
int audibleLayers(const Clip& c);
// The pass number the next layer of the clip gets (1 for the first).
int nextPass(const Clip& c);
bool layersFull(const Clip& c);
// The newest layer is a recording in progress only for the interface: the model has no such state.
// A short label for a layer: "L2 · pass 2" style parts (index 0 = the base).
std::string layerLabel(const Clip& c, size_t i);
// Whether `source` (a pattern or a channel) is used by any clip or layer of the song other than
// layer `layerIndex` of `clip` (every arrangement, not only the current one).
bool sourceUsedElsewhere(const Song& s, ObjectId source, ObjectId clip, int layerIndex);

// Pure song edits (tests and the Document wrappers below use them).
// A new pattern holding `notes` (by channel) for a MIDI layer of `base` (its bar layout and colour);
// returns its id (kNoId: `base` is not a pattern clip).
ObjectId addLayerPattern(Song& s, const Clip& base, const std::map<ObjectId, std::vector<Note>>& notes);
// Appends a layer to `clip` (false: no such clip, or it is full).
bool appendLayer(Song& s, ObjectId clip, const ClipLayer& layer);
// Removes layer i (and its source when nothing else uses it).
bool removeLayer(Song& s, ObjectId clip, size_t i);
// MIDI: the audible layers' notes join the clip's pattern (a pattern other clips share is copied for
// this clip first), every layer and the layer patterns nothing else uses are removed. False: not a
// pattern clip or no layers.
bool mergeMidiLayers(Song& s, ObjectId clip);

// Document edits: one undo step each ("record layer", "undo layer", ...). False: nothing changed.
bool addMidiLayer(Document& d, ObjectId clip, const std::map<ObjectId, std::vector<Note>>& notes);
// K-581: the same notes for a clip that is on a locked track: a clip of their own at the clip's place, on the nearest free
// track below (else a new one). Returns it (kNoId: nothing to place).
ObjectId layerAsClip(Document& d, ObjectId clip, const std::map<ObjectId, std::vector<Note>>& notes);
// K-581: how many times a loop of `len` ticks came round between two looks at it: `last` and `now` are the places in the loop,
// `played` the ticks played in between (may be off by nearly half a loop: tempo changes).
long passesEnded(double last, double played, double now, double len);
// K-581: a pass recorded over `clip`: a layer of it; over a clip on a locked track: a layer of `into`, the clip an earlier
// pass made (gone, locked or never made: a new one). Returns the clip the pass is in (kNoId: nothing recorded, or 16 layers).
ObjectId recordPass(Document& d, ObjectId clip, ObjectId into, const std::map<ObjectId, std::vector<Note>>& notes);
bool undoLayer(Document& d, ObjectId clip);
bool clearLayers(Document& d, ObjectId clip);
bool setLayerMuted(Document& d, ObjectId clip, size_t i, bool muted);
bool setLayerSolo(Document& d, ObjectId clip, size_t i, bool solo);
// A drag folds into one step (mergeKey from the clip and the layer).
bool setLayerGain(Document& d, ObjectId clip, size_t i, float gain);
bool mergeMidi(Document& d, ObjectId clip);

// ---- crossfader and macro edits -------------------------------------------------------------
bool setTrackSide(Document& d, int track, int side);
bool setXfadeCurve(Document& d, int curve);
bool renameMacro(Document& d, int k, const std::string& name);

// ---- the clip grid ----------------------------------------------------------------------------
// "Make a clip grid from this song": each track's distinct clips become its slots, scene after scene
// (ops::prepareClipGrid with the scene length); a song without clips gets an empty grid of four
// scenes. One undo step. Returns the scenes the grid has after it (0: nothing changed).
int makeClipGrid(Document& d);
// K-489: "Remove the clip grid": the grid's clips (those before the live area's end) go and the song moves back
// by the area (its clips and markers; for a grid only also the loop range, Project End and chord lane, which only
// such a grid moved), so it is exactly as before the grid was made; the scenes' names, lengths and stop buttons go
// with it. Also repairs a song a 0.7.9 grid moved. One undo step. False: no grid.
bool removeClipGrid(Document& d);

}  // namespace gl::perform
