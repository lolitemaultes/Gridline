#include "MusicAnalysis.h"
#include "Fft.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace gl::web
{
namespace
{
constexpr int kChromaFftSize = 4096;
constexpr int kChromaHop = 2048;
constexpr int kOnsetFftSize = 1024;
constexpr int kOnsetHop = 512;

// Krumhansl-Kessler key profiles.
constexpr double kMajorProfile[12] = { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09,
                                       2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
constexpr double kMinorProfile[12] = { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53,
                                       2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };

double pearson (const double* a, const double* b, int count)
{
    double meanA = 0.0, meanB = 0.0;
    for (int i = 0; i < count; ++i)
    {
        meanA += a[i];
        meanB += b[i];
    }
    meanA /= count;
    meanB /= count;

    double numerator = 0.0, normA = 0.0, normB = 0.0;
    for (int i = 0; i < count; ++i)
    {
        const double da = a[i] - meanA;
        const double db = b[i] - meanB;
        numerator += da * db;
        normA += da * da;
        normB += db * db;
    }

    const double denominator = std::sqrt (normA * normB);
    return denominator > 1.0e-12 ? numerator / denominator : 0.0;
}

void estimateKey (const std::vector<double>& chroma, MusicAnalysisResult& result)
{
    double maximum = 0.0;
    for (double value : chroma)
        maximum = std::max (maximum, value);
    if (maximum <= 1.0e-9)
        return;

    double bestScore = -2.0;
    double secondScore = -2.0;
    int bestRoot = -1;
    bool bestMinor = false;

    for (int root = 0; root < 12; ++root)
    {
        double rotated[12];
        for (int i = 0; i < 12; ++i)
            rotated[i] = chroma[(std::size_t) ((root + i) % 12)];

        const double majorScore = pearson (rotated, kMajorProfile, 12);
        const double minorScore = pearson (rotated, kMinorProfile, 12);

        for (int mode = 0; mode < 2; ++mode)
        {
            const double score = mode == 0 ? majorScore : minorScore;
            if (score > bestScore)
            {
                secondScore = bestScore;
                bestScore = score;
                bestRoot = root;
                bestMinor = mode == 1;
            }
            else if (score > secondScore)
            {
                secondScore = score;
            }
        }
    }

    if (bestRoot >= 0)
    {
        result.keyRoot = bestRoot;
        result.keyMinor = bestMinor;
        result.keyConfidence = std::max (0.0, bestScore);
        (void) secondScore;
    }
}

void estimateTempo (const float* mono, int numSamples, double sampleRate,
                    MusicAnalysisResult& result)
{
    RealFft fft (kOnsetFftSize);
    std::vector<float> magnitudes ((std::size_t) fft.numBins());
    std::vector<float> previous ((std::size_t) fft.numBins(), 0.0f);
    std::vector<double> onset;
    onset.reserve ((std::size_t) (numSamples / kOnsetHop + 1));

    for (int position = 0; position + kOnsetFftSize <= numSamples; position += kOnsetHop)
    {
        fft.magnitudes (mono + position, magnitudes.data());

        double flux = 0.0;
        for (int bin = 1; bin < fft.numBins(); ++bin)
        {
            const double difference = (double) magnitudes[(std::size_t) bin]
                                      - (double) previous[(std::size_t) bin];
            if (difference > 0.0)
                flux += difference;
        }

        onset.push_back (flux);
        previous = magnitudes;
    }

    if (onset.size() < 128)
        return;

    double mean = 0.0;
    for (double value : onset)
        mean += value;
    mean /= (double) onset.size();

    double energy = 0.0;
    for (auto& value : onset)
    {
        value = std::max (0.0, value - mean);
        energy += value * value;
    }

    if (energy < 1.0e-6)
        return;

    const int minLag = std::max (2, (int) std::lround (60.0 * sampleRate / (200.0 * kOnsetHop)));
    const int maxLag = std::min ((int) onset.size() / 2,
                                 (int) std::lround (60.0 * sampleRate / (60.0 * kOnsetHop)));

    if (maxLag <= minLag + 1)
        return;

    std::vector<double> scores ((std::size_t) maxLag + 2, 0.0);
    int bestLag = minLag;
    double bestScore = 0.0;

    for (int lag = minLag; lag <= maxLag; ++lag)
    {
        double correlation = 0.0, energyA = 0.0, energyB = 0.0;
        for (std::size_t i = 0; i + (std::size_t) lag < onset.size(); ++i)
        {
            const double a = onset[i];
            const double b = onset[i + (std::size_t) lag];
            correlation += a * b;
            energyA += a * a;
            energyB += b * b;
        }

        const double score = correlation / std::sqrt (energyA * energyB + 1.0e-12);
        scores[(std::size_t) lag] = score;
        if (score > bestScore)
        {
            bestScore = score;
            bestLag = lag;
        }
    }

    if (bestScore <= 0.0)
        return;

    double refinedLag = (double) bestLag;
    if (bestLag > minLag && bestLag < maxLag)
    {
        const double y0 = scores[(std::size_t) bestLag - 1];
        const double y1 = scores[(std::size_t) bestLag];
        const double y2 = scores[(std::size_t) bestLag + 1];
        const double denominator = y0 - 2.0 * y1 + y2;
        if (std::abs (denominator) > 1.0e-9)
            refinedLag += std::clamp (0.5 * (y0 - y2) / denominator, -0.5, 0.5);
    }

    double bpm = 60.0 * sampleRate / (refinedLag * kOnsetHop);
    while (bpm < 75.0)
        bpm *= 2.0;
    while (bpm >= 150.0)
        bpm *= 0.5;

    result.bpm = bpm;
    result.bpmConfidence = std::clamp (bestScore, 0.0, 1.0);
}
} // namespace

MusicAnalysisResult analyseMusic (const float* mono, int numSamples, double sampleRate)
{
    MusicAnalysisResult result;

    if (mono == nullptr || numSamples < kOnsetFftSize || sampleRate <= 0.0)
        return result;

    // ------------------------------------------------------------------
    // Chromagram for key detection.
    // ------------------------------------------------------------------
    if (numSamples >= kChromaFftSize)
    {
        RealFft chromaFft (kChromaFftSize);
        std::vector<float> magnitudes ((std::size_t) chromaFft.numBins());
        std::vector<double> chroma (12, 0.0);

        for (int position = 0; position + kChromaFftSize <= numSamples; position += kChromaHop)
        {
            chromaFft.magnitudes (mono + position, magnitudes.data());

            for (int bin = 1; bin < chromaFft.numBins(); ++bin)
            {
                const double frequency = (double) bin * sampleRate / (double) kChromaFftSize;
                if (frequency < 65.0 || frequency > 2093.0)
                    continue;

                const double midi = 69.0 + 12.0 * std::log2 (frequency / 440.0);
                const int pitchClass = ((int) std::lround (midi)) % 12;
                const int wrapped = pitchClass < 0 ? pitchClass + 12 : pitchClass;

                const double magnitude = (double) magnitudes[(std::size_t) bin];
                chroma[(std::size_t) wrapped] += std::log1p (magnitude);
            }
        }

        estimateKey (chroma, result);
    }

    // ------------------------------------------------------------------
    // Onset envelope autocorrelation for tempo.
    // ------------------------------------------------------------------
    estimateTempo (mono, numSamples, sampleRate, result);

    return result;
}

} // namespace gl::web
