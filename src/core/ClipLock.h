// Gridline — K-581: what a locked playlist track protects (PlaylistTrack::locked).
//
// A locked track keeps its clips as they are: which clips it has, their place, length, audio and sound.
// Document asks touched() / changes() on every way it edits the playlist, so no command can miss the rule;
// commands and menu rows ask locked() / free() before they start (a disabled row, no file written).
// The track itself can still be moved, cloned or deleted, and a clip's name and a take's rating changed.
// Undo, redo, opening a project and what collaborators do never come this way.
#pragma once
#include <set>
#include <string>
#include <vector>
#include "Song.h"

namespace gl {
class Document;
}

namespace gl::cliplock {

bool locked(const Song& s, int track);
bool locked(const Song& s, const Clip& c);
bool locked(const Song& s, ObjectId clip);
// The first locked track one of the clips is on (-1: none).
int track(const Song& s, const std::set<ObjectId>& clips);
// The clips that are not on a locked track.
std::set<ObjectId> free(const Song& s, const std::set<ObjectId>& clips);
// Before an edit of `clips`: takes the locked ones out. False when that leaves none: the edit is refused
// (Document::refuseLocked) before any work is done or file written.
bool pick(Document& d, std::set<ObjectId>& clips);
bool pick(Document& d, ObjectId clip);
// The clip is changed in a way a lock refuses.
bool changes(const Clip& before, const Clip& after);
// The first locked track whose clips differ from `before` to `after` in a way the lock refuses (-1: none).
int touched(const Song& before, const Song& after);
// A locked track: of the arrangement shown (arrangement -1) or of one that is not (its place in Song::arrangements,
// where each arrangement has tracks and locks of its own).
struct Held {
  int track = -1, arrangement = -1;
  explicit operator bool() const { return track >= 0; }
};
// The same for the arrangements that are not shown: a clip of a locked track there is gone or changed.
Held touchedParked(const Song& before, const Song& after);
// The first locked track with a clip of this pattern, audio channel or automation clip, in every arrangement.
Held holder(const Song& s, ClipKind kind, ObjectId source);
// "Drums", or "Drums (Radio edit)" on a track of an arrangement that is not shown.
std::string trackText(const Song& s, const Held& h);

// Recording: a take meant for a locked track goes elsewhere, never away.
struct Span {
  int track = 0;
  Tick start = 0, end = 0;
};
// The nearest plain, unlocked track below `after` with nothing in [a, b) (neither a clip, except `except`, nor one
// of `taken`), else a new one after the last. -1: all the tracks there can be are used.
int freeTrack(const Song& s, int after, Tick a, Tick b, const std::vector<Span>& taken = {}, ObjectId except = kNoId);

}  // namespace gl::cliplock
