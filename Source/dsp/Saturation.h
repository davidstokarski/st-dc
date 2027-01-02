#pragma once
#include "../Params.h"

namespace stdc
{

/** Post-compression colour, run at the oversampled rate and made of the shell's analog parts (st_shell/dsp/Analog.h):
    1. engine colour: the harmonics that come with the selected engine, growing with gain reduction
       (y = x + c (f(x) - x), tiny at 0 dB GR),
    2. Drive: the user's saturation, character Tube (a triode whose resting point moves: even harmonics that grow into
       the note), Tape (magnetic coating: loud highs give way first) or Transformer (a core that the low end saturates).
       The drive is normalised so a -6 dBFS hit keeps its peak level: more drive = denser, louder body with held peaks.
    A DC blocker follows (asymmetric curves add DC). Audio thread only after prepare(). */
class Saturator
{
public:
    static constexpr int kMaxChannels = 2;

    void prepare (double sampleRate, int numChannels);
    void reset() noexcept;

    /** colourFrom/To: engine colour amount ramped across the block; asymmetric: tube-like (even) engine colour. */
    void process (float* const* data, int numCh, int n, float drive01, int character,
                  float colourFrom, float colourTo, bool asymmetric) noexcept;

    /** Level compensation (dB) Auto Gain applies for a drive amount (the drive adds body / loudness). */
    static float driveCompensationDb (float drive01) noexcept { return -0.45f * drive01 * 24.0f; }

    /** About how much louder Drive makes a signal of this level (dB, mean square), by the curve at rest: what Auto Gain expects when
        the knob moves, before it has heard it. */
    static float expectedGainDb (int character, float drive01, float levelDb) noexcept;

    /** Static curve of the Drive stage for one character at a drive amount (for tests / UI). */
    static float shape (int character, float x) noexcept;

private:
    static constexpr int kPiece = 128;   // samples worked on at a time

    using Colour = st::dsp::analog::Colour;
    double fs = 48000.0;
    std::array<Colour, kMaxChannels> engineColour, driveColour;
    Colour::Kind engineKind = Colour::Kind::soft;
    bool engineRuns = false, driveRuns = false;
    st::dsp::OnePole tapeLp;
    st::dsp::DcBlocker dc;
    float lastTapeHz = -1.0f;
    float lastDrive = -1.0f, cachedG = 1.0f, cachedNorm = 1.0f, cachedWet = 0.0f;
    int lastCharacter = -1;
};

} // namespace stdc
