#pragma once

#include <cmath>
#include <cstddef>
#include <vector>

namespace gl::web
{
/** Minimal in-place radix-2 FFT with a Hann window, used by the offline and
    realtime music analysis. No external dependencies, so it can be unit tested
    without JUCE. All buffers are allocated in the constructor.
*/
class RealFft
{
public:
    explicit RealFft (int fftSize)
        : size_ (fftSize),
          window_ ((std::size_t) fftSize),
          real_ ((std::size_t) fftSize),
          imag_ ((std::size_t) fftSize)
    {
        for (int i = 0; i < size_; ++i)
        {
            const double phase = 2.0 * 3.14159265358979323846 * i / (double) (size_ - 1);
            window_[(std::size_t) i] = (float) (0.5 - 0.5 * std::cos (phase));
        }
    }

    int size() const noexcept { return size_; }
    int numBins() const noexcept { return size_ / 2 + 1; }

    /** Computes magnitude spectrum of a windowed input block. */
    void magnitudes (const float* input, float* output) noexcept
    {
        for (int i = 0; i < size_; ++i)
        {
            real_[(std::size_t) i] = input[i] * window_[(std::size_t) i];
            imag_[(std::size_t) i] = 0.0f;
        }

        transform();

        for (int k = 0; k < numBins(); ++k)
        {
            const float re = real_[(std::size_t) k];
            const float im = imag_[(std::size_t) k];
            output[k] = std::sqrt (re * re + im * im);
        }
    }

private:
    void transform() noexcept
    {
        // Bit reversal.
        for (int i = 1, j = 0; i < size_; ++i)
        {
            int bit = size_ >> 1;
            for (; j & bit; bit >>= 1)
                j ^= bit;
            j ^= bit;

            if (i < j)
            {
                std::swap (real_[(std::size_t) i], real_[(std::size_t) j]);
                std::swap (imag_[(std::size_t) i], imag_[(std::size_t) j]);
            }
        }

        for (int length = 2; length <= size_; length <<= 1)
        {
            const double angle = -2.0 * 3.14159265358979323846 / (double) length;
            const float wLengthRe = (float) std::cos (angle);
            const float wLengthIm = (float) std::sin (angle);
            const int half = length / 2;

            for (int start = 0; start < size_; start += length)
            {
                float wRe = 1.0f;
                float wIm = 0.0f;

                for (int j = 0; j < half; ++j)
                {
                    const int a = start + j;
                    const int b = a + half;

                    const float vRe = real_[(std::size_t) b] * wRe - imag_[(std::size_t) b] * wIm;
                    const float vIm = real_[(std::size_t) b] * wIm + imag_[(std::size_t) b] * wRe;

                    real_[(std::size_t) b] = real_[(std::size_t) a] - vRe;
                    imag_[(std::size_t) b] = imag_[(std::size_t) a] - vIm;

                    real_[(std::size_t) a] += vRe;
                    imag_[(std::size_t) a] += vIm;

                    const float nextWRe = wRe * wLengthRe - wIm * wLengthIm;
                    wIm = wRe * wLengthIm + wIm * wLengthRe;
                    wRe = nextWRe;
                }
            }
        }
    }

    int size_;
    std::vector<float> window_;
    std::vector<float> real_;
    std::vector<float> imag_;
};

} // namespace gl::web
