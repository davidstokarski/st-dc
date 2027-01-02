#include "Saturation.h"

namespace stdc
{

namespace
{
    using Kind = st::dsp::analog::Colour::Kind;
    constexpr Kind kindOf (int character) noexcept { return character == 0 ? Kind::tube : character == 1 ? Kind::tape : Kind::transformer; }
}

float Saturator::shape (int character, float x) noexcept { return Colour::shape (kindOf (character), x); }

float Saturator::expectedGainDb (int character, float drive01, float levelDb) noexcept
{
    if (drive01 <= 0.0005f) return 0.0f;
    const auto kind = kindOf (character);
    const float in = st::dsp::dbToGain (drive01 * 24.0f), out = Colour::levelAfter (kind, in), wet = juce::jmin (1.0f, drive01 * 6.0f);
    // music is spread about like noise: a few points of that, both ways, because the curves aren't even
    constexpr float at[] = { 0.5f, 1.2f, 2.1f }, often[] = { 0.55f, 0.35f, 0.1f };
    const float rms = st::dsp::dbToGain (levelDb);
    float before = 0.0f, after = 0.0f, mean = 0.0f;
    for (int i = 0; i < 3; ++i)
        for (float sign : { -1.0f, 1.0f })
        {
            const float x = sign * at[i] * rms, y = x + wet * (out * Colour::shape (kind, in * x) - x);
            before += often[i] * x * x;
            after += often[i] * y * y;
            mean += 0.5f * often[i] * y;
        }
    return st::dsp::powerToDb (juce::jmax (1.0e-12f, after - mean * mean) / juce::jmax (1.0e-12f, before));
}

void Saturator::prepare (double sampleRate, int numChannels)
{
    fs = sampleRate > 0.0 ? sampleRate : 48000.0;
    for (auto* set : { &engineColour, &driveColour }) for (auto& c : *set) c.prepare (fs);
    tapeLp.setType (st::dsp::OnePoleType::lowPass);
    tapeLp.prepare (fs, numChannels);
    tapeLp.setCutoff (juce::jmin (20000.0, fs * 0.45));
    lastTapeHz = -1.0f;
    dc.prepare (fs, numChannels, 8.0);
    reset();
}

void Saturator::reset() noexcept
{
    engineRuns = driveRuns = false;     // both start at rest when they are next needed
    tapeLp.reset();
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
    const Kind driveKind = kindOf (character);

    if (driving)
    {
        if (! driveRuns || character != lastCharacter)
        {
            for (auto& c : driveColour) c.reset (driveKind);
            tapeLp.reset();
        }
        if (! juce::exactlyEqual (drive01, lastDrive) || character != lastCharacter)
        {
            lastDrive = drive01;
            lastCharacter = character;
            cachedG = dbToGain (drive01 * 24.0f);
            cachedNorm = Colour::levelAfter (driveKind, cachedG);
            cachedWet = juce::jmin (1.0f, drive01 * 6.0f);
        }
        if (driveKind == Kind::tape)
        {
            const float hz = (float) juce::jmin (fs * 0.45, 20000.0 - 7000.0 * (double) drive01);
            if (std::abs (hz - lastTapeHz) > 1.0f) { tapeLp.setCutoff (hz); lastTapeHz = hz; }
        }
    }
    driveRuns = driving;

    const float step = n > 1 ? (colourTo - colourFrom) / (float) n : 0.0f;
    const bool hasColour = colourFrom > 0.0f || colourTo > 0.0f;
    if (hasColour)
    {
        const Kind kind = asymmetric ? Kind::tube : Kind::soft;
        if (! engineRuns || kind != engineKind)
        {
            engineKind = kind;
            for (auto& c : engineColour) c.reset (kind);
        }
    }
    engineRuns = hasColour;

    auto filter = [numCh] (auto& f, float* const* x, int len) noexcept
    {
        if (numCh > 1) f.process (x[0], x[1], len);
        else           f.process (x[0], len, 0);
    };

    if (hasColour || driving)
    {
        alignas (16) float work[2][kPiece];
        float* y[2] = { work[0], work[1] };
        for (int start = 0; start < n; start += kPiece)
        {
            const int len = juce::jmin (kPiece, n - start);
            if (hasColour)
                for (int c = 0; c < numCh; ++c)
                {
                    float* x = data[c] + start;
                    std::copy_n (x, len, y[c]);
                    engineColour[(size_t) c].process (engineKind, y[c], len);
                    const float from = colourFrom + step * (float) start;
                    for (int i = 0; i < len; ++i) x[i] += (from + step * (float) i) * (y[c][i] - x[i]);
                }
            if (driving)
            {
                for (int c = 0; c < numCh; ++c)
                {
                    const float* x = data[c] + start;
                    for (int i = 0; i < len; ++i) y[c][i] = cachedG * x[i];
                    driveColour[(size_t) c].process (driveKind, y[c], len);
                }
                if (driveKind == Kind::tape) filter (tapeLp, y, len);
                for (int c = 0; c < numCh; ++c)
                {
                    float* x = data[c] + start;
                    for (int i = 0; i < len; ++i) x[i] += cachedWet * (cachedNorm * y[c][i] - x[i]);
                }
            }
        }
    }

    filter (dc, data, n);
}

} // namespace stdc
