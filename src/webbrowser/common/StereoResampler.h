#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace gl::web
{
/** Streaming stereo sample-rate converter with a Catmull-Rom kernel.

    Runs on the CEF audio thread. No allocation, no locks. The caller supplies
    planar stereo input and an emit callback for each converted frame.
*/
class StereoResampler
{
public:
    void reset (double sourceRate, double destinationRate) noexcept
    {
        setRates (sourceRate, destinationRate);
        t_ = 0.0;
        for (auto& frame : history_)
            frame[0] = frame[1] = 0.0f;
    }

    void setRates (double sourceRate, double destinationRate) noexcept
    {
        if (sourceRate < 1.0)
            sourceRate = 48000.0;
        if (destinationRate < 1.0)
            destinationRate = 48000.0;
        ratio_ = sourceRate / destinationRate;
    }

    double getRatio() const noexcept { return ratio_; }

    template <typename Emit>
    void process (const float* left, const float* right, int frames, Emit&& emit) noexcept
    {
        for (int i = 0; i < frames; ++i)
        {
            history_[0][0] = history_[1][0];
            history_[0][1] = history_[1][1];
            history_[1][0] = history_[2][0];
            history_[1][1] = history_[2][1];
            history_[2][0] = history_[3][0];
            history_[2][1] = history_[3][1];
            history_[3][0] = left[i];
            history_[3][1] = right[i];

            while (t_ < 1.0)
            {
                const float l = interpolate (0);
                const float r = interpolate (1);
                emit (l, r);
                t_ += ratio_;
            }
            t_ -= 1.0;
        }
    }

private:
    float interpolate (int channel) const noexcept
    {
        const float p0 = history_[0][channel];
        const float p1 = history_[1][channel];
        const float p2 = history_[2][channel];
        const float p3 = history_[3][channel];
        const float u = (float) t_;

        // Catmull-Rom between p1 and p2.
        return p1 + 0.5f * u * (p2 - p0
                               + u * (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3
                                      + u * (3.0f * (p1 - p2) + p3 - p0)));
    }

    double ratio_ = 1.0;
    double t_ = 0.0;
    float history_[4][2] {};
};

} // namespace gl::web
