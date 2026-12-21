#include "Saturation.h"

namespace stdc
{

namespace
{
    constexpr float kTubeBias = 0.3f;
    const float kTubeOffset = std::tanh (kTubeBias);
    const float kTubeNorm = 1.0f / (1.0f - std::tanh (kTubeBias) * std::tanh (kTubeBias));   // 1 / sech^2(bias)

    /** Asymmetric tube-like curve, unity slope at 0, no DC at 0. */
    inline float tube (float x, float offset, float norm) noexcept { return (st::dsp::quickTanh (x + kTubeBias) - offset) * norm; }
    inline float tape (float x) noexcept { return x * st::dsp::quickPow (1.0f + st::dsp::quickPow (std::abs (x), 2.2f), -1.0f / 2.2f); }

    inline st::dsp::Float4 fastTanh4 (st::dsp::Float4 x) noexcept
    {
        using namespace st::dsp;
        const Float4 a = magnitude (x), z = x * x, z2 = z * z;
        const Float4 c0 = four (-3.33332819422e-1f) + z * four (1.33314422036e-1f);
        const Float4 c1 = four (-5.37397155531e-2f) + z * four (2.06390887954e-2f);
        const Float4 p = c0 + z2 * (c1 + z2 * four (-5.70498872745e-3f));
        const Float4 close = x + (x * z) * p;
       #if defined (__aarch64__)
        if (vmaxvq_f32 ((float32x4_t) a) < 0.625f) return close;
       #endif
        const Float4 big = four (1.0f) - four (2.0f) / (quickExp (a + a) + four (1.0f));
        const Float4 wide = ifLarger (four (0.0f), x, -big, big);
        return ifLarger (four (0.625f), a, close, wide);
    }

    inline st::dsp::Float4 tube4 (st::dsp::Float4 x, st::dsp::Float4 offset, st::dsp::Float4 norm) noexcept
    {
        return (fastTanh4 (x + st::dsp::four (kTubeBias)) - offset) * norm;
    }

    inline st::dsp::Float4 tape4 (st::dsp::Float4 x) noexcept
    {
        using namespace st::dsp;
        const Float4 a = magnitude (x);
       #if defined (__aarch64__)
        if (vmaxvq_f32 ((float32x4_t) a) < 1.0e-4f) return x;
       #endif
        const Float4 tiny = four (1.0e-30f), lo = four (-755.0f), hi = four (764.0f);
        const Float4 dbA = larger (smaller (quickGainToDb (larger (a, tiny)) * four (2.2f), hi), lo);
        const Float4 aPow = ifLarger (a, tiny, quickDbToGain (dbA), four (0.0f));
        const Float4 dbD = larger (smaller (quickGainToDb (four (1.0f) + aPow) * four (-1.0f / 2.2f), hi), lo);
        return x * quickDbToGain (dbD);
    }
}

float Saturator::shape (int character, float x) noexcept
{
    switch (character)
    {
        case 0:  return (std::tanh (x + kTubeBias) - std::tanh (kTubeBias)) * kTubeNorm;
        case 1:  return x / std::pow (1.0f + std::pow (std::abs (x), 2.2f), 1.0f / 2.2f);
        default: return std::tanh (x);
    }
}

void Saturator::prepare (double sampleRate, int numChannels)
{
    fs = sampleRate > 0.0 ? sampleRate : 48000.0;
    tapeLp.setType (st::dsp::OnePoleType::lowPass);
    tapeLp.prepare (fs, numChannels);
    tapeLp.setCutoff (juce::jmin (20000.0, fs * 0.45));
    lastTapeHz = -1.0f;
    for (auto* f : { &xfmrPre, &xfmrPost })
    {
        f->setType (st::dsp::OnePoleType::lowPass);
        f->prepare (fs, numChannels);
        f->setCutoff (150.0);
    }
    dc.prepare (fs, numChannels, 8.0);
    reset();
}

void Saturator::reset() noexcept
{
    tapeLp.reset();
    xfmrPre.reset();
    xfmrPost.reset();
    dc.reset();
}

void Saturator::process (float* const* data, int numCh, int n, float drive01, int character,
                         float colourFrom, float colourTo, bool asymmetric) noexcept
{
    using namespace st::dsp;
    numCh = juce::jlimit (1, kMaxChannels, numCh);
    if (n <= 0) return;
    drive01 = juce::jlimit (0.0f, 1.0f, drive01);
    const bool driving = drive01 > 0.0005f;

    float g = 1.0f, norm = 1.0f, wet = 0.0f;
    if (driving)
    {
        if (! juce::exactlyEqual (drive01, lastDrive) || character != lastCharacter)
        {
            lastDrive = drive01;
            lastCharacter = character;
            cachedG = dbToGain (drive01 * 24.0f);
            constexpr float ref = 0.5f;
            cachedNorm = ref / juce::jmax (1.0e-3f, shape (character == 0 ? 2 : character, cachedG * ref));
            cachedWet = juce::jmin (1.0f, drive01 * 6.0f);
        }
        g = cachedG; norm = cachedNorm; wet = cachedWet;

        if (character == 1)
        {
            const float hz = (float) juce::jmin (fs * 0.45, 20000.0 - 12000.0 * (double) drive01);
            if (std::abs (hz - lastTapeHz) > 1.0f) { tapeLp.setCutoff (hz); lastTapeHz = hz; }
        }
    }

    const float step = n > 1 ? (colourTo - colourFrom) / (float) n : 0.0f;
    const float offset = kTubeOffset, unity = kTubeNorm;
    const Float4 vOff = four (offset), vUnity = four (unity);
    const Float4 vG = four (g), vNorm = four (norm), vWet = four (wet);
    const bool hasColour = (colourFrom > 0.0f || colourTo > 0.0f);

    auto filter = [numCh] (auto& f, float* const* x, int len) noexcept
    {
        if (numCh > 1) f.process (x[0], x[1], len);
        else           f.process (x[0], len, 0);
    };

    // 1. engine colour (SIMD over the full block — no artificial kPiece=128 slicing)
    if (hasColour)
    {
        const bool steady = juce::exactlyEqual (step, 0.0f);
        for (int c = 0; c < numCh; ++c)
        {
            float* x = data[c];
            int i = 0;
            if (steady)
            {
                const Float4 vc = four (colourFrom);
                if (asymmetric)
                    for (; i + 4 <= n; i += 4)
                    {
                        const Float4 vx = load4 (x + i);
                        store4 (x + i, vx + vc * (tube4 (vx, vOff, vUnity) - vx));
                    }
                else
                    for (; i + 4 <= n; i += 4)
                    {
                        const Float4 vx = load4 (x + i);
                        store4 (x + i, vx + vc * (fastTanh4 (vx) - vx));
                    }
            }
            else
            {
                const Float4 vStep4 = four (4.0f * step);
                alignas (16) const float cInit[4] = { colourFrom, colourFrom + step, colourFrom + 2.0f * step, colourFrom + 3.0f * step };
                Float4 vc = load4 (cInit);
                if (asymmetric)
                    for (; i + 4 <= n; i += 4, vc += vStep4)
                    {
                        const Float4 vx = load4 (x + i);
                        store4 (x + i, vx + vc * (tube4 (vx, vOff, vUnity) - vx));
                    }
                else
                    for (; i + 4 <= n; i += 4, vc += vStep4)
                    {
                        const Float4 vx = load4 (x + i);
                        store4 (x + i, vx + vc * (fastTanh4 (vx) - vx));
                    }
            }
            if (asymmetric)
                for (; i < n; ++i) x[i] += (colourFrom + step * (float) i) * (tube (x[i], offset, unity) - x[i]);
            else
                for (; i < n; ++i) x[i] += (colourFrom + step * (float) i) * (quickTanh (x[i]) - x[i]);
        }
    }

    // 2. drive (in-place when wet >= 1.0f; chunked only when stack scratch is needed)
    if (driving)
    {
        if (character == 0)
        {
            if (wet >= 1.0f)
            {
                for (int c = 0; c < numCh; ++c)
                {
                    float* x = data[c];
                    int i = 0;
                    for (; i + 4 <= n; i += 4) store4 (x + i, tube4 (vG * load4 (x + i), vOff, vUnity) * vNorm);
                    for (; i < n; ++i) x[i] = tube (g * x[i], offset, unity) * norm;
                }
            }
            else
            {
                for (int c = 0; c < numCh; ++c)
                {
                    float* x = data[c];
                    int i = 0;
                    for (; i + 4 <= n; i += 4)
                    {
                        const Float4 vx = load4 (x + i);
                        const Float4 vy = tube4 (vG * vx, vOff, vUnity) * vNorm;
                        store4 (x + i, vx + vWet * (vy - vx));
                    }
                    for (; i < n; ++i) x[i] += wet * (tube (g * x[i], offset, unity) * norm - x[i]);
                }
            }
        }
        else if (character == 1)
        {
            if (wet >= 1.0f)
            {
                for (int c = 0; c < numCh; ++c)
                {
                    float* x = data[c];
                    int i = 0;
                    for (; i + 4 <= n; i += 4) store4 (x + i, tape4 (vG * load4 (x + i)) * vNorm);
                    for (; i < n; ++i) x[i] = tape (g * x[i]) * norm;
                }
                filter (tapeLp, data, n);
            }
            else
            {
                alignas (16) float work[2][kPiece];
                for (int start = 0; start < n; start += kPiece)
                {
                    const int len = juce::jmin (kPiece, n - start);
                    float* y[2] = { work[0], work[1] };
                    for (int c = 0; c < numCh; ++c)
                    {
                        const float* x = data[c] + start;
                        int i = 0;
                        for (; i + 4 <= len; i += 4) store4 (y[c] + i, tape4 (vG * load4 (x + i)) * vNorm);
                        for (; i < len; ++i) y[c][i] = tape (g * x[i]) * norm;
                    }
                    filter (tapeLp, y, len);
                    for (int c = 0; c < numCh; ++c)
                    {
                        float* x = data[c] + start;
                        int i = 0;
                        for (; i + 4 <= len; i += 4)
                        {
                            const Float4 vx = load4 (x + i);
                            store4 (x + i, vx + vWet * (load4 (y[c] + i) - vx));
                        }
                        for (; i < len; ++i) x[i] += wet * (y[c][i] - x[i]);
                    }
                }
            }
        }
        else
        {
            // transformer: lows driven ~6 dB harder, then the same amount taken back off
            alignas (16) float low[2][kPiece];
            const Float4 vHalf = four (0.5f);
            for (int start = 0; start < n; start += kPiece)
            {
                const int len = juce::jmin (kPiece, n - start);
                float* lows[2] = { low[0], low[1] };
                for (int c = 0; c < numCh; ++c) std::memcpy (lows[c], data[c] + start, (size_t) len * sizeof (float));
                filter (xfmrPre, lows, len);
                if (wet >= 1.0f)
                {
                    for (int c = 0; c < numCh; ++c)
                    {
                        float* x = data[c] + start;
                        float* lo = lows[c];
                        int i = 0;
                        for (; i + 4 <= len; i += 4)
                        {
                            const Float4 vy = fastTanh4 (vG * (load4 (x + i) + load4 (lo + i))) * vNorm;
                            store4 (x + i, vy);
                            store4 (lo + i, vy);
                        }
                        for (; i < len; ++i) lo[i] = x[i] = quickTanh (g * (x[i] + lo[i])) * norm;
                    }
                    filter (xfmrPost, lows, len);
                    for (int c = 0; c < numCh; ++c)
                    {
                        float* x = data[c] + start;
                        const float* lo = lows[c];
                        int i = 0;
                        for (; i + 4 <= len; i += 4) store4 (x + i, load4 (x + i) - vHalf * load4 (lo + i));
                        for (; i < len; ++i) x[i] -= 0.5f * lo[i];
                    }
                }
                else
                {
                    alignas (16) float work[2][kPiece];
                    for (int c = 0; c < numCh; ++c)
                    {
                        const float* x = data[c] + start;
                        float* lo = lows[c];
                        float* y = work[c];
                        int i = 0;
                        for (; i + 4 <= len; i += 4)
                        {
                            const Float4 vy = fastTanh4 (vG * (load4 (x + i) + load4 (lo + i))) * vNorm;
                            store4 (y + i, vy);
                            store4 (lo + i, vy);
                        }
                        for (; i < len; ++i) lo[i] = y[i] = quickTanh (g * (x[i] + lo[i])) * norm;
                    }
                    filter (xfmrPost, lows, len);
                    for (int c = 0; c < numCh; ++c)
                    {
                        float* x = data[c] + start;
                        const float* lo = lows[c];
                        const float* y = work[c];
                        int i = 0;
                        for (; i + 4 <= len; i += 4)
                        {
                            const Float4 vx = load4 (x + i);
                            const Float4 vy = load4 (y + i) - vHalf * load4 (lo + i);
                            store4 (x + i, vx + vWet * (vy - vx));
                        }
                        for (; i < len; ++i) x[i] += wet * ((y[i] - 0.5f * lo[i]) - x[i]);
                    }
                }
            }
        }
    }

    filter (dc, data, n);
}

} // namespace stdc
