// Gridline: tempo and key of an audio file, for the samples the Web Browser
// panel downloads or records. Ported from BrowserVST3's AudioFileAnalysis on
// Gridline's sample decoding.
#pragma once

#include "common/MusicAnalysis.h"

#include <string>

namespace gl::web {

// Estimates tempo and key from up to `maxSeconds` of the file. Safe on a
// worker thread; empty result when the file cannot be read.
MusicAnalysisResult analyseAudioFile(const std::string& path, double maxSeconds = 60.0);

}  // namespace gl::web
