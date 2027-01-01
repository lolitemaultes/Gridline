// Gridline - K-471 P4 (0.8.0): counters of the song's id look-ups (Song::channel, pattern, clip,
// mixerTrack, automation and their *Index forms), for tests and the speed reports. Per thread, so they
// cost an increment and never a lock.
#pragma once
#include <cstdint>

namespace gl {

struct SongLookupStats {
  uint64_t lookups = 0;   // look-ups made
  uint64_t visits = 0;    // list entries compared or hashed to answer them (a list search: up to the list's size)
  uint64_t rebuilds = 0;  // times an id index was (re)built from its list
  uint64_t misses = 0;    // look-ups of an id the list does not hold
  uint64_t noIdMisses = 0;  // of those, of kNoId ("none")
};
// This thread's counts since it started (or since resetSongLookupStats).
SongLookupStats songLookupStats();
void resetSongLookupStats();
// True on the thread that called markInterfaceThread() (core/Project.h: the app's interface thread). Only
// there do the look-ups use the song's id index; every other thread searches the lists.
bool onInterfaceThread();

}  // namespace gl
