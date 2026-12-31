// Gridline - Scribe's frozen engines (K-470 K1): the analyser and renderer versions earlier Scribes were made with,
// kept compiled and never edited, so that an old Scribe keeps its notes and its sound bit for bit after the live
// engines change (k470-scribe-engine/PLAN.md 3.1). Each one is a mechanical copy of the live file as that version
// shipped (MelodicAnalysisV2.cpp, CurveRenderV1.cpp). Callers go through the version dispatch
// (analyseMelodicVersion in MelodicAnalysis.h, RenderOptions::version in CurveRender.h), not through these.
//
// When a slice changes the live analyser or renderer it bumps kMelodicAnalyserVersion / kRendererVersion; the
// version that stops being the newest must already be frozen here (test_scribe_versions checks that the live engine
// equals the frozen one while their versions are equal, and test_scribe_golden that old Scribes render as before).
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>
#include "CurveRender.h"
#include "MelodicAnalysis.h"

namespace gl::pitch::frozen {

// Analyser 2 (fast runs grouped; main 4dbb863f).
bool analyseMelodicV2(const float* mono, int64_t n, double sampleRate, const MelodicSettings& s, MelodicAnalysis& out,
                      const std::function<void(float)>& progress = {}, const std::atomic<bool>* cancel = nullptr);

// Renderer 1 (main 4dbb863f): the interface of CurveRenderer.
class RendererV1 {
 public:
  RendererV1();
  ~RendererV1();
  RendererV1(const RendererV1&) = delete;
  RendererV1& operator=(const RendererV1&) = delete;
  bool prepare(std::shared_ptr<const std::vector<std::vector<float>>> audio, double sampleRate, std::shared_ptr<const MelodicAnalysis> analysis,
               const RenderOptions& opt = {});
  void setModel(const scribe::Model& m);
  bool render(int64_t focus = 0, const std::function<void(float)>& progress = {}, const std::atomic<bool>* cancel = nullptr);
  const std::vector<std::vector<float>>& take() const;
  int64_t length() const;
  int channels() const;
  bool renderPreview(size_t note, Preview& out) const;
  size_t segmentCount() const;
  size_t dirtyCount() const;
  int lastRendered() const;
  int lastCopied() const;
  size_t memoryBytes() const;
  double srcAt(double out) const;
  double outAt(double src) const;
  float shiftAt(int64_t src) const;
  float formantAt(int64_t src) const;
  float gainAt(int64_t src) const;
  bool usesFallback(size_t note) const;
  float noteConfidence(size_t note) const;

 private:
  struct Impl;
  std::unique_ptr<Impl> d_;
};

}  // namespace gl::pitch::frozen
