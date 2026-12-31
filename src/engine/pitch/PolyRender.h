// Gridline - Scribe polyphonic renderer (k470-scribe-engine/PLAN.md 3.3): a take of a polyphonic analysis (PolyAnalysis.h)
// edited note by note, the rest of the sound left as it is.
//
//   * Only edited notes are touched: output = input - (each edited note as it sounds in the mix) + (that note
//     edited). A model without edits is the input, sample for sample.
//   * A note as it sounds in the mix: a soft harmonic mask over a short-time spectrum (4096 points at 48 kHz, a
//     quarter hop, square-root Hann windows that rebuild the input exactly) of the note's own stretch of the take.
//     Every note sounding there gets a power weight on each bin (its partials as narrow Gaussians, plain or stretched
//     like a piano string, falling with the partial number); a note's mask is its share of the weights plus a floor
//     for the rest of the sound (so noise and the parts no note explains stay where they are). The masks and the rest
//     sum to one.
//   * Edited: the masked note transposed by the spectral stretch with its formants kept (Signalsmith Stretch, as the
//     melodic fallback), at its level (gain; nothing for a deleted note). K-470 K6, time moves: the note's own span
//     takes its new length (the stretch before it and its tail keep theirs) and the edit sounds where the note now
//     starts; the take keeps its length (a note moved past either end is cut there).
//   * Notes render independently on the Scribe pool and are summed in note order, so the take is the same for any
//     number of threads. Memory: the take plus one note's stretch of spectra per thread.
// Version 1. Worker threads only: everything allocates. Never call it from the audio thread.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>
#include "MelodicAnalysis.h"
#include "ScribeModel.h"

namespace gl::pitch {

inline constexpr uint32_t kPolyRendererVersion = 1;

class PolyRenderer {
 public:
  PolyRenderer();
  ~PolyRenderer();
  PolyRenderer(const PolyRenderer&) = delete;
  PolyRenderer& operator=(const PolyRenderer&) = delete;

  // audio: channels of equal length; analysis: a polyphonic analysis (mode 1) of their mono mix.
  bool prepare(std::shared_ptr<const std::vector<std::vector<float>>> audio, double sampleRate, std::shared_ptr<const MelodicAnalysis> analysis);
  void setModel(const scribe::Model& m);
  // Renders the take for the current model. False when cancelled (the take is then the input).
  bool render(const std::function<void(float)>& progress = {}, const std::atomic<bool>* cancel = nullptr);
  const std::vector<std::vector<float>>& take() const;
  int64_t length() const;
  int channels() const;
  int lastRendered() const;    // edited notes rendered by the last render()
  size_t memoryBytes() const;  // the renderer's own buffers (the take included)

  // Tests: one note of the current model as it sounds in the mix (its masked original), on `ch`.
  std::vector<float> noteStem(size_t note, int ch = 0) const;

 private:
  struct Impl;
  std::unique_ptr<Impl> d_;
};

}  // namespace gl::pitch
