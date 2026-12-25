// Gridline - K-358 R4: comp versions of a take group.
//
// A take group (loop recording's passes, TakeLanes.h) has one comp: its clips that are not muted. A comp
// version keeps a comp under a name ("Comp 1", "Comp 2", ...) so several can be tried and switched. The
// clips stay the truth for what plays: the active version's pieces are taken from the clips only when
// switching away from it, so no other comp edit needs to know about versions. Every operation here is
// one song edit (the caller wraps it in one undo step). Song::takeComps holds only groups with two or
// more versions; a group without an entry has one version, "Comp 1", which is its clips.
// Pieces are kept relative to the group's anchor.
#pragma once
#include <string>
#include <vector>
#include "../core/Song.h"

namespace gl::comps {

// The group's anchor: where its recording starts (the earliest take's: each clip's start less what was cut off the
// front of its take), so trimming, cleaning up or deleting takes and a tempo change never move it (an entry notes the
// takes that start elsewhere, TakeComps::starts) and moving the whole group moves it along (-1: the group has no clips).
Tick anchor(const Song& song, ObjectId group);
// The group's comp as it plays now (its unmuted clips), relative to the anchor, in order.
std::vector<CompPiece> snapshot(const Song& song, ObjectId group);
// The entry for the group (nullptr: one version, the clips).
const TakeComps* find(const Song& song, ObjectId group);
// The version names (one, "Comp 1", without an entry) and the active one's index.
std::vector<std::string> names(const Song& song, ObjectId group);
int active(const Song& song, ObjectId group);
// "Comp N" with the lowest N not in use.
std::string newName(const Song& song, ObjectId group);

// Keeps the current comp in the active version and adds a copy of it under a new name, which becomes
// active (the clips do not change). Returns its index (-1: the group has no clips).
int addVersion(Song& song, ObjectId group);

struct SwitchResult {
  bool changed = false;
  int missing = 0;  // pieces of the version with part or all of their audio gone (trimmed or deleted takes)
};
// Keeps the current comp in the active version, then makes version `index` play: every clip of the group
// muted, then each of its pieces comped in with compTakes (where a take has no audio left there, it
// stays silent). Neighbouring pieces whose audio runs on are joined again.
SwitchResult switchTo(Song& song, ObjectId group, int index);
// Renames version `index` (an empty or used name is refused). True when it changed.
bool rename(Song& song, ObjectId group, int index, const std::string& name);
// Deletes version `index` (never the last one). Deleting the active version first switches to the one
// before it (the next one for the first). One version left: the entry goes, the clips stay as they play.
bool remove(Song& song, ObjectId group, int index);
// Next (+1) or previous (-1) version, wrapping. False with one version.
bool step(Song& song, ObjectId group, int dir);
// The group's entry goes (flatten, the group deleted). True when there was one.
bool drop(Song& song, ObjectId group);
// True when take `take`'s clip [start, end) lies under a piece of another (not the active) version of the
// group: the muted clips removeUnused must keep.
bool usedByAVersion(const Song& song, ObjectId group, int take, Tick start, Tick end);
// Entries for groups with no clips left in any arrangement are dropped (addVersion does this too). Returns how many.
int prune(Song& song);
// Copied clips (not in the song yet): each take group among them becomes a group of its own, with the original's
// versions when all of its clips are copied (parts of one take become plain clips), so switching one never touches the other. The caller gives the clip ids.
void copyGroups(Song& song, std::vector<Clip>& copies);
// The 1-based bar the group's first clip is in, with the song's meter changes (0: no clips).
int firstBar(const Song& song, ObjectId group);
// The group Next / Previous comp version acts on: a selected clip's with versions, else the first with versions
// that has clips in the arrangement on screen and is not on a locked track (kNoId: none).
ObjectId stepGroup(const Song& song, const std::vector<ObjectId>& selectedClips);
// The group has a clip on a locked track: its versions stay as they are.
bool locked(const Song& song, ObjectId group);

}  // namespace gl::comps
