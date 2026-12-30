#include "AudioFileAnalysis.h"

#include "engine/Sample.h"

#include <algorithm>
#include <vector>

namespace gl::web {

MusicAnalysisResult analyseAudioFile(const std::string& path, double maxSeconds) {
  const SamplePtr sample = sampleCache().get(path);
  if (!sample || sample->frames() == 0 || sample->sampleRate <= 0.0) return {};

  const auto total = std::min<std::size_t>(sample->frames(),
                                          static_cast<std::size_t>(sample->sampleRate * std::max(0.0, maxSeconds)));
  if (total == 0) return {};

  std::vector<float> mono(total, 0.0f);
  const std::vector<float>& left = sample->left;
  const std::vector<float>& right = sample->right.vec();
  for (std::size_t i = 0; i < total; ++i) mono[i] = 0.5f * (left[i] + right[i]);

  return analyseMusic(mono.data(), static_cast<int>(total), sample->sampleRate);
}

}  // namespace gl::web
