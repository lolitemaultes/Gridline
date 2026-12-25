// Gridline - K-321h (0.8.0): Heard, the renders (the maths is core/ReceiptHeard.h).
//
// After measure(): the full mix (A: every effect, send, automation and the master, as an export) is
// rendered twice (the second is the null check: a mix that does not null raises the floor to its
// level + 6 dB, and says so), then once per song with that song's files silenced (B). Silencing
// plays a silent twin of each file (same length and rate) through a sample-cache override scoped to
// that render's thread (SampleCache::Override): one mechanism for every voice, no change to the voices or the graph,
// never seen by the app's own engine. The windows where A - B reaches the floor map back to the
// seconds read in them (measure()'s segment log): what is heard is always part of what is read.
//
// Heard is per song: a window is heard when the song's files together make a difference there, so a
// quiet stem playing under a loud one of the same song is heard with it (the licence is per song).
// Heard is known for uses the twin is proven to silence: audio clips and the sampler channel. Any
// other use keeps what it reads (Heard never counts less than it knows). A song whose silenced mix
// is bit-identical to the mix while its files read is marked unsure (Heard = Read for it). Song mode
// only (a project of patterns has no arrangement to hear).
//
// K-321o: B need not be the whole song. Only the windows where a song's files are read are scored, so
// a song whose files play in parts renders windows around them (HeardWindows); the full mix and its
// null check render side by side on the same threads as the B renders.
#pragma once
#include <atomic>
#include <functional>
#include <string>
#include <vector>
#include "../core/Song.h"
#include "../core/TrackReceipt.h"

namespace gl::receipt {

// K-321o: how a song's B render is made. Full: the whole song, against the full mix. Windows: only
// around the seconds its files are read (a pre-roll before, and the tail after each read for as long
// as the song's sound may still reach the next read, at most kHeardTailMax), each window rendered with
// and without its files from the same start; the same result where the reads are short, for a part
// of the cost. Auto: windows when they cost less than the full render.
enum class HeardWindows { Auto, Full, Windows };

// What a run did (for tests and timing reports).
struct HeardStats {
  int fullSongs = 0, windowSongs = 0;  // songs measured each way (a song whose windows grew past the full song's cost counts as full)
  int windows = 0, merges = 0;         // windows rendered; merges where a tail still reached the next read
  double windowSeconds = 0;            // song seconds rendered in windows (each window counted once)
};

struct HeardOptions {
  int sampleRate = 44100;
  double floorDb = -60;                  // core/ReceiptHeard.h heardFloorDb(saved)
  std::vector<std::string> songs;        // song keys to measure (empty: every song with measured uses)
  std::function<void(double)> progress;  // 0..1, only going up (from the rendering threads, one call at a time)
  const std::atomic<bool>* cancel = nullptr;
  int threads = 0;                       // songs rendered at once (0: half the cores, at most 4)
  HeardWindows windows = HeardWindows::Auto;
  HeardStats* stats = nullptr;           // filled when set
};

// A window's tail is checked against the floor, up to this stated maximum: a song's sound that is
// still there kHeardTailMax seconds after a read counts as gone (the windows merge before then).
inline constexpr double kHeardTailMax = 30.0;

// Fills Use::heard / heardKnown and Measurement::heard for `m` (a measure() of `song`; `r` its
// report, for which files make each song). False when it did not run (patterns, cancelled, nothing
// to hear). Cancelled: what an earlier run heard stays in `m`.
bool measureHeard(const Song& song, Measurement& m, const Report& r, const HeardOptions& o = {});

// Whether Heard can silence this use's owner (an audio clip, or a channel playing the sampler).
bool heardSilences(const Song& song, ObjectId owner);

}  // namespace gl::receipt
