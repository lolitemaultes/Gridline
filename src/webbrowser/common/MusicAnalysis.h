#pragma once

namespace gl::web
{
struct MusicAnalysisResult
{
    double bpm = 0.0;
    double bpmConfidence = 0.0;

    int keyRoot = -1; // 0 = C ... 11 = B, -1 = unknown
    bool keyMinor = false;
    double keyConfidence = 0.0;
};

/** Estimates tempo and musical key from mono float samples.

    Pure (no JUCE, no allocation besides internal scratch) and safe to run on a
    background thread. The input may be a short live window or a whole file.
*/
MusicAnalysisResult analyseMusic (const float* mono, int numSamples, double sampleRate);

} // namespace gl::web
