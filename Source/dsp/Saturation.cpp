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
    numCh = juce::jlimit (1, kMaxChannels, numCh);
    drive01 = juce::jlimit (0.0f, 1.0f, drive01);
    const bool driving = drive01 > 0.0005f;

    // Drive: g into the curve, normalised so a 0.5 (-6 dBFS) peak keeps its level; blended in over the first 1/6
    const float g = st::dsp::dbToGain (drive01 * 24.0f);
    const float ref = 0.5f;
    const float norm = ref / shape (character == 0 ? 2 : character, g * ref);   // positive side of every curve ~ tanh
    const float wet = juce::jmin (1.0f, drive01 * 6.0f);

    if (character == 1 && driving)
    {
        const float hz = (float) juce::jmin (fs * 0.45, 20000.0 - 12000.0 * (double) drive01);
        if (std::abs (hz - lastTapeHz) > 1.0f) { tapeLp.setCutoff (hz); lastTapeHz = hz; }
    }

    const float step = n > 1 ? (colourTo - colourFrom) / (float) n : 0.0f;
    const float offset = kTubeOffset, unity = kTubeNorm;   // local copies: the loops below run over plain numbers only
    float work[2][kPiece];
    for (int start = 0; start < n; start += kPiece)
    {
        const int len = juce::jmin (kPiece, n - start);
        float* d[2] = { data[0] + start, numCh > 1 ? data[1] + start : nullptr };
        auto filter = [&] (auto& f, float* const* x)
        {
            if (numCh > 1) f.process (x[0], x[1], len);
            else           f.process (x[0], len, 0);
        };

        // 1. engine colour
        for (int c = 0; c < numCh; ++c)
        {
            float* x = d[c];
            const float colour = colourFrom + step * (float) start;
            if (asymmetric)
                for (int i = 0; i < len; ++i) x[i] += (colour + step * (float) i) * (tube (x[i], offset, unity) - x[i]);
            else
                for (int i = 0; i < len; ++i) x[i] += (colour + step * (float) i) * (st::dsp::quickTanh (x[i]) - x[i]);
        }

        // 2. drive
        if (driving)
        {
            float* y[2] = { work[0], work[1] };
            if (character == 0)
                for (int c = 0; c < numCh; ++c)
                    for (int i = 0; i < len; ++i) y[c][i] = tube (g * d[c][i], offset, unity) * norm;
            else if (character == 1)
            {
                for (int c = 0; c < numCh; ++c)
                    for (int i = 0; i < len; ++i) y[c][i] = tape (g * d[c][i]) * norm;
                filter (tapeLp, y);
            }
            else
            {
                // transformer: lows driven ~6 dB harder, then the same amount taken back off
                float low[2][kPiece];
                float* lows[2] = { low[0], low[1] };
                for (int c = 0; c < numCh; ++c) std::copy (d[c], d[c] + len, lows[c]);
                filter (xfmrPre, lows);
                for (int c = 0; c < numCh; ++c)
                    for (int i = 0; i < len; ++i) low[c][i] = y[c][i] = st::dsp::quickTanh (g * (d[c][i] + low[c][i])) * norm;
                filter (xfmrPost, lows);
                for (int c = 0; c < numCh; ++c)
                    for (int i = 0; i < len; ++i) y[c][i] = y[c][i] - 0.5f * low[c][i];
            }
            for (int c = 0; c < numCh; ++c)
                for (int i = 0; i < len; ++i) d[c][i] += wet * (y[c][i] - d[c][i]);
        }
        filter (dc, d);
    }
}

} // namespace stdc
