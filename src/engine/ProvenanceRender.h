// Gridline - K-321 c: the trail of a rendered file (Track Receipt).
//
// A render (bounce, consolidate, render to file, freeze, export...) is a file derived from the
// samples the project plays. A Recorder watches every file the song plays through the sample tap
// (engine/SampleTap.h) while the render runs and, afterwards, says exactly which seconds of
// which file sound where in the written file: a version 2 origin (core/ReceiptOrigin.h). The
// Track Receipt then traces the rendered file back to its originals exactly, through any chain
// of renders and edits.
//
//   prov::Recorder rec(song);
//   job.tapPass = rec.pass();                    // or RenderOptions::tapPass
//   RenderResult r = renderAudio(song, job);
//   ... write the file ...
//   prov::write(path, rec.origin(seconds));      // the sidecar (none when nothing was read)
//   prov::remember(song, path, origin);          // when the file goes into the song (same edit)
//
// Threads: the recorder is made and read on the thread that starts the render (UI or worker);
// the render binds its pass on its own threads (K-322). Its tap pass is sized to the song
// (pairs and segments), so a recorder costs about 1-3 MB, not the receipt pass's 20 MB.
// Files used inside third-party plugins cannot be watched: the origin names them as "somewhere
// in the whole file" (an incomplete map), as the receipt counts them.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "../core/ReceiptOrigin.h"
#include "../core/Song.h"
#include "Render.h"

namespace gl::tap {
class Pass;
}
namespace gl::receipt {
class HashCache;
}

namespace gl::prov {

struct Options {
  size_t segmentsPerSource = 20000;  // a source with more (after simplifying) keeps its ranges only
  size_t maxSegments = 262144;       // the segment log of the pass (20,000 per watched file, at most this)
  receipt::HashCache* hashes = nullptr;  // hashes of the sources (null: HashCache::shared())
  bool hashSources = true;           // false: sources carry no hash (tests, files that are about to move)
  // K-321: hash the sources on a thread of their own while the render runs (a file's first export
  // reads it whole). Off for a live recording: it would read the song's files while takes are written.
  bool hashWhileRendering = true;
  // The render runs without the engine's output clock (a plugin's own offline renderer): the
  // reads are exact, where they sound is not known, so every map keeps its ranges only.
  bool rangesOnly = false;
};

// K-321n: the options of a live recording's recorder (the app's record glue and its tests use this):
// no source is read while takes are written (hashWhileRendering off; hashed when a take is committed).
Options liveRecordingOptions();

class Recorder {
 public:
  explicit Recorder(const Song& song, const Options& o = {});
  // Watches these files (a plugin that renders on its own: bind pass() on the rendering thread
  // with a tap::OwnerScope).
  explicit Recorder(const std::vector<std::string>& files, const Options& o = {});
  ~Recorder();
  Recorder(const Recorder&) = delete;
  Recorder& operator=(const Recorder&) = delete;

  // The pass to bind to the render (RenderJob::tapPass / RenderOptions::tapPass); nullptr when the
  // song plays no file Gridline can watch.
  const tap::Pass* pass() const;
  // A file the render plays that the tap cannot watch (a frozen unit's render, say): the origin
  // names it as "somewhere in the whole file" (never counts less than it plays).
  void addWhole(const std::string& path, double seconds);
  // The files watched and the size of the pass (tests).
  size_t watched() const;
  size_t pairs() const;
  size_t segmentCapacity() const;

  // The origin of the written file: output [startSeconds, startSeconds + lengthSeconds) of the
  // render (a trim cut `startSeconds` off its start). `wrapSeconds` > 0: a Wrap tail folded the
  // output past it onto its start. Without any read and without a file used inside a
  // third-party plugin, the origin has no maps (write() then writes no sidecar).
  receipt::OriginV2 origin(double lengthSeconds, double wrapSeconds = 0, const std::string& kind = "render", double startSeconds = 0) const;

 private:
  struct Data;
  std::unique_ptr<Data> d_;
};

// Writes `o` as the sidecar of `file` (with the file's SHA-256), or, when `o` has no maps,
// removes a sidecar left from an earlier file of that name (it would name the wrong sources).
// True when a sidecar was written.
bool write(const std::string& file, receipt::OriginV2 o, receipt::HashCache* hashes = nullptr);
// Keeps `o` in the project's trail table under `file`'s hash (sources named by hash where
// known), so the file keeps its trail when its sidecar is lost. Call it in the edit that puts
// the file into the song. Nothing changes when `o` has no maps or the hash cannot be read.
void remember(Song& song, const std::string& file, const receipt::OriginV2& o, receipt::HashCache* hashes = nullptr);
// The same for a file whose writer already wrote its version 2 sidecar (read back from it).
// True when the table was given an entry.
bool rememberFile(Song& song, const std::string& file, receipt::HashCache* hashes = nullptr);

// The origin of a render written whole: its length from the result, a Wrap tail's fold.
receipt::OriginV2 originOf(const Recorder& rec, const RenderResult& r, const RenderJob& job, const std::string& kind = "render");
// A file that holds source seconds [a, b) as one linear run over `lengthSeconds` (an offline
// stretch, a copy): an exact map without a render (reverse: the file plays b down to a).
// `sourceLength` < 0: read from the sample cache (decodes the source when it is not cached).
receipt::OriginV2 linear(const std::string& source, double a, double b, double lengthSeconds, bool reverse, const std::string& kind,
                         receipt::HashCache* hashes = nullptr, double sourceLength = -1);

// The segments of a source after simplification: consecutive runs that continue each other at
// the same speed (1 ms tolerance) become one. (Exposed for tests.)
std::vector<receipt::Seg> simplify(std::vector<receipt::Seg> segs);

}  // namespace gl::prov
