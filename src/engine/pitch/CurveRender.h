// Gridline - Scribe renderer (K-84 phase 3): a take edited note by note, rendered offline from the
// source, its melodic analysis and a Scribe model (ScribeModel.h).
//
// Signal path:
//   * Controls. The model becomes three curves over source time (one value per 32 samples): pitch
//     shift (semitones; MODEL.md 3.3: target centre, drift keep, vibrato scale or a synthetic
//     vibrato, drawn offsets, crossfades between notes), formant shift and level (gain, fades,
//     tremolo, deleted notes, consonant and breath levels). A model at its defaults gives a shift of
//     exactly zero, whatever the analysis found.
//   * Time map. Anchors at every note edge (t0 -> t0 + o0, t1 -> t1 + o1); consonant spans move
//     rigidly with the nearer note edge (never stretched); gaps take up the difference. Monotone,
//     slopes kept in [0.25, 4], the take as long as the source.
//   * Pitch-synchronous overlap-add on the analysis' pitch marks of the whole file. A voiced grain
//     is cut around the mark nearest to the source position the time map gives, one analysis
//     period either side, and placed every period / ratio in the output; formant shift resamples
//     the grain (which moves the spectral envelope while the spacing keeps the pitch). Unvoiced
//     sound (consonants, breath, noise) is carried by plain grains every 5 ms at the mapped
//     position: never pitch-shifted. Windows are fitted per pair of neighbouring grains (overlap:
//     raised-cosine halves, normalised by the summed weight; further apart: a flat top and a
//     crossfade that sum to one; much further: a gap with level make-up), so at ratio 1 the grains
//     rebuild the source exactly.
//   * Fallback. A note whose pitch marks are not trustworthy (low voicing confidence, irregular
//     marks) is rendered by the spectral stretch with formant compensation (Signalsmith Stretch,
//     the engine under gl::stretch) for that note only, crossfaded in over 10 ms at its edges.
//   * Segments. The take is cut into segments in unvoiced gaps of the analysis (at least 50 ms).
//     Each segment is rendered on its own with 40 ms margins and joined with a 4 ms crossfade in
//     the gap; a segment whose controls and time map are neutral is a plain copy of the source.
//     Every segment has a hash of everything it reads (controls, map, fallback choices, renderer
//     version), so after an edit only the segments whose hash changed are rendered again, nearest
//     to the focus (the playhead) first. A full render is the same segment by segment, so an
//     incremental render equals a full one bit for bit.
//   * Preview. One note alone, with cubic instead of band-limited reads and no fallback, for the
//     editor to play while a note is dragged.
// Worker threads only: everything allocates. Never call from the audio thread.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "MelodicAnalysis.h"
#include "ScribeModel.h"

namespace gl::pitch {

// Bump whenever rendered output changes, so cached takes are made again (part of takeKey). K-470 K1: a Scribe keeps
// the renderer it was made with ("ana" "renderer"); before bumping, the version being left must be frozen in
// FrozenEngines.h and dispatched in CurveRenderer::prepare (test_scribe_versions fails otherwise).
inline constexpr uint32_t kRendererVersion = 1;

namespace frozen {
class RendererV1;
}
class PolyRenderer;

// The rendered-take cache key: source id, analysis hash, the model's canonical JSON, the model's renderer
// (scribe::rendererFor) and the output rate. 16 hex digits.
std::string takeKey(const scribe::Model& m, double outRate);

struct RenderOptions {
  double fallbackConfidence = 0.5;  // notes whose confidence is below this use the spectral fallback
  bool forceFallback = false;       // every edited voiced note uses the fallback (tests)
  bool noFallback = false;          // never (tests)
  bool neverCopy = false;           // render neutral segments too instead of copying the source (tests)
  uint32_t version = 0;             // K-470 K1: the renderer (0 = the newest; an older one is its frozen copy)
};

struct Preview {
  int64_t start = 0;                     // output frame of data[c][0]
  int fade = 0;                          // frames to crossfade at either end
  std::vector<std::vector<float>> data;  // nch channels
};

class CurveRenderer {
 public:
  CurveRenderer();
  ~CurveRenderer();
  CurveRenderer(const CurveRenderer&) = delete;
  CurveRenderer& operator=(const CurveRenderer&) = delete;

  // audio: channels of equal length (kept by shared pointer); analysis of their mono mix. A polyphonic analysis
  // (mode 1) is rendered by the polyphonic renderer (PolyRender.h; previews and the curves then read neutral).
  bool prepare(std::shared_ptr<const std::vector<std::vector<float>>> audio, double sampleRate,
               std::shared_ptr<const MelodicAnalysis> analysis, const RenderOptions& opt = {});
  // Builds the controls and the time map for `m` (normalized by the caller or here) and marks the
  // segments whose inputs changed. Cheap (milliseconds for a 5-minute take).
  void setModel(const scribe::Model& m);
  // Renders the dirty segments, nearest to `focus` (output frame) first. False when cancelled (the
  // segments not finished stay dirty; everything already in the take is final).
  bool render(int64_t focus = 0, const std::function<void(float)>& progress = {}, const std::atomic<bool>* cancel = nullptr);
  const std::vector<std::vector<float>>& take() const;
  int64_t length() const;
  int channels() const;
  // One note alone (index into the current model's notes), fast path. False for a bad index.
  bool renderPreview(size_t note, Preview& out) const;

  // ---- introspection (tests, the editor's drawing) ----
  size_t segmentCount() const;
  size_t dirtyCount() const;
  int lastRendered() const;      // segments rendered (not copied) by the last render()
  int lastCopied() const;        // segments copied by the last render()
  size_t memoryBytes() const;    // the renderer's own buffers, the take included
  double srcAt(double out) const;  // source position heard at an output frame
  double outAt(double src) const;  // output frame of a source position
  float shiftAt(int64_t src) const;   // semitones
  float formantAt(int64_t src) const; // semitones
  float gainAt(int64_t src) const;    // linear
  bool usesFallback(size_t note) const;
  float noteConfidence(size_t note) const;
  uint32_t version() const;  // the renderer prepared

 private:
  struct Impl;
  std::unique_ptr<Impl> d_;
  std::unique_ptr<frozen::RendererV1> v1_;  // set while an older renderer is prepared
  std::unique_ptr<PolyRenderer> poly_;      // set while a polyphonic analysis (mode 1) is prepared (PolyRender.h)
};

}  // namespace gl::pitch
