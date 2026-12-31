// Gridline - K-471 P6: interface icons rasterised ahead, on worker threads, while the splash runs.
//
// The first frame after the splash used to rasterise every icon it shows on the interface thread (each
// SVG parsed, supersampled and grid-fitted at every size icons::drawFit tries: ~290 ms of a ~560 ms
// start). Now the start reads the list of rasterisations the previous start's first frames made (a
// cache file: one per build and display density), hands them to a few worker threads during the splash,
// and Atlas::get takes a finished result instead of rasterising it again. The bytes are the same: the
// same rasterize() makes them, and the atlas packs them in the order the interface asks for them.
//
// The interface thread never waits for a worker: a job not finished when it is asked for is rasterised
// on the interface thread exactly as before (the worker's result is then dropped). Results are handed
// over lock-free (each job's state is an atomic; a finished job's bitmap is written before its state).
// A missing, unreadable, corrupt or other build's list is ignored. stop() joins the workers (shutdown).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace gl::icons::prewarm {

// One rasterisation: the embedded SVG's index, the device-pixel box and the stroke (device px).
struct Key {
  int svg = 0;
  int px = 0;
  float stroke = 0;
  bool operator==(const Key& o) const { return svg == o.svg && px == o.px && stroke == o.stroke; }
};

// The list file: "gridline-icon-prewarm 1", the build, the density it was recorded at (informational:
// a key of another density is never asked for, so it is simply not used), then "svg px stroke" lines.
// Reading never fails loudly: anything unexpected (another build included) gives an empty list.
std::vector<Key> readList(const std::string& path, const std::string& build);
bool writeList(const std::string& path, const std::string& build, float density, const std::vector<Key>& keys);

// Starts `threads` workers on `keys` (interface thread, once; a second call is ignored). threads <= 0:
// nothing runs (every take() then returns false).
void start(const std::vector<Key>& keys, int threads);
// Interface thread: the finished bitmap of this rasterisation (a copy), true; false when there is none
// (not in the list, not finished yet, or the SVG did not parse). Never blocks (but see setWait).
bool take(int svg, int px, float stroke, std::vector<uint8_t>& alpha);
// Interface thread: a rasterisation it made itself (recorded for the next start's list while recording).
void note(int svg, int px, float stroke);
// Interface thread: the rasterisations noted so far (in order, each once), and whether to keep noting.
const std::vector<Key>& noted();
void setRecording(bool on);
bool recording();
// Stops the workers (a job in progress finishes), joins them and frees the results (when the first frames
// are recorded, and at shutdown; take() then returns false).
void stop();
// Interface thread: counts the rasterisations it makes itself (Atlas::get, drawFit's reference ink).
void countInterfaceRaster();
int interfaceRasters();
// Tests only (GRIDLINE_ICON_PREWARM_WAIT): take() waits for a listed job the workers have not finished,
// so a test counts what the list covers whatever the machine's speed. Never set in normal use.
void setWait(bool on);
// The list's build tag: the version and a hash of the embedded icons (a list from another build of the
// icons is not used).
std::string buildTag(const char* version);
// Counters (tests): results taken, jobs finished by the workers, jobs in the list.
int taken();
int finished();
int jobs();

}  // namespace gl::icons::prewarm
