#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

struct RenderDeviceInfo
{
    std::wstring id;
    std::wstring name;
};

// Single-producer / single-consumer stereo frame ring.
// One thread writes; another reads at its own (fractional) position via DriftReader.
class FrameRing
{
public:
    explicit FrameRing (size_t capacityPow2 = (size_t) 1 << 17)
        : cap (capacityPow2), mask (capacityPow2 - 1), left (capacityPow2), right (capacityPow2) {}

    void writeInterleavedStereo (const float* data, size_t numFrames)
    {
        const uint64_t w = written.load (std::memory_order_relaxed);
        for (size_t i = 0; i < numFrames; ++i)
        {
            const size_t idx = (size_t) ((w + i) & mask);
            left[idx]  = data[2 * i];
            right[idx] = data[2 * i + 1];
        }
        written.store (w + numFrames, std::memory_order_release);
    }

    void write (const float* l, const float* r, size_t numFrames)
    {
        const uint64_t w = written.load (std::memory_order_relaxed);
        for (size_t i = 0; i < numFrames; ++i)
        {
            const size_t idx = (size_t) ((w + i) & mask);
            left[idx]  = l[i];
            right[idx] = r[i];
        }
        written.store (w + numFrames, std::memory_order_release);
    }

    uint64_t getWritten() const noexcept     { return written.load (std::memory_order_acquire); }
    float l (uint64_t i) const noexcept      { return left[(size_t) (i & mask)]; }
    float r (uint64_t i) const noexcept      { return right[(size_t) (i & mask)]; }
    size_t capacity() const noexcept         { return cap; }

private:
    const size_t cap;
    const uint64_t mask;
    std::vector<float> left, right;
    std::atomic<uint64_t> written { 0 };
};

// Reads a FrameRing written on another clock, resampling srcRate -> dstRate and
// nudging the ratio so the buffered amount stays near a target (clock-drift control).
// Must be used from a single thread.
class DriftReader
{
public:
    void reset (const FrameRing& ring)
    {
        running = false;
        readPos = (double) ring.getWritten();
    }

    // Fills L/R with n frames (zeros where no data). targetFrames is in source frames.
    void read (const FrameRing& ring, double srcRate, double dstRate, double targetFrames,
               float* L, float* R, int n)
    {
        std::fill (L, L + n, 0.0f);
        std::fill (R, R + n, 0.0f);

        if (srcRate <= 0.0 || dstRate <= 0.0)
        {
            running = false;
            return;
        }

        const uint64_t w = ring.getWritten();
        double avail = (double) w - readPos;

        if (avail > (double) ring.capacity() * 0.5 || avail < -1.0)
        {
            reset (ring);
            avail = 0.0;
        }

        if (! running)
        {
            if (avail < targetFrames)
                return;   // still buffering

            readPos = (double) w - targetFrames;
            smoothedFill = targetFrames;
            ratio = srcRate / dstRate;
            running = true;
            fadeInRemaining = fadeLength;
        }

        for (int i = 0; i < n; ++i)
        {
            const double fl = std::floor (readPos);
            const uint64_t idx = (uint64_t) fl;

            if (idx + 2 >= w)
            {
                // Underrun: the writer stopped or fell behind. Rebuffer.
                running = false;
                ++underruns;
                break;
            }

            const float t = (float) (readPos - fl);
            float l = hermite (ring.l (idx - 1), ring.l (idx), ring.l (idx + 1), ring.l (idx + 2), t);
            float r = hermite (ring.r (idx - 1), ring.r (idx), ring.r (idx + 1), ring.r (idx + 2), t);

            if (fadeInRemaining > 0)
            {
                const float g = 1.0f - (float) fadeInRemaining / (float) fadeLength;
                l *= g;
                r *= g;
                --fadeInRemaining;
            }

            L[i] = l;
            R[i] = r;
            readPos += ratio;
        }

        if (running)
        {
            const double fill = (double) ring.getWritten() - readPos;
            smoothedFill += 0.05 * (fill - smoothedFill);
            const double errorSeconds = (smoothedFill - targetFrames) / srcRate;
            const double correction = std::clamp (errorSeconds * 0.1, -0.002, 0.002);
            ratio = srcRate / dstRate * (1.0 + correction);
            fillMs = (float) (smoothedFill / srcRate * 1000.0);
        }
    }

    bool isStreaming() const noexcept   { return running; }
    float getFillMs() const noexcept    { return fillMs; }
    int getUnderruns() const noexcept   { return underruns; }

private:
    // 4-point, 3rd-order Hermite interpolation.
    static float hermite (float xm1, float x0, float x1, float x2, float t)
    {
        const float c = (x1 - xm1) * 0.5f;
        const float v = x0 - x1;
        const float w = c + v;
        const float a = w + v + (x2 - x0) * 0.5f;
        const float b = w + a;
        return (((a * t) - b) * t + c) * t + x0;
    }

    static constexpr int fadeLength = 256;

    double readPos = 0.0;
    double smoothedFill = 0.0;
    double ratio = 1.0;
    bool running = false;
    int fadeInRemaining = 0;
    float fillMs = 0.0f;
    int underruns = 0;
};
