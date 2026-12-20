#include "Compressor.h"

namespace stdc
{

namespace
{
    inline float smoothstep01 (float x) noexcept
    {
        x = juce::jlimit (0.0f, 1.0f, x);
        return x * x * (3.0f - 2.0f * x);
    }

    /** Polynomial smooth minimum (exactly min() further than k away from the crossover). */
    inline float smoothMin (float a, float b, float k) noexcept
    {
        const float h = juce::jlimit (0.0f, 1.0f, 0.5f + 0.5f * (b - a) / k);
        return b + (a - b) * h - k * h * (1.0f - h);
    }

    /** Overshoot above the threshold through a quadratic soft knee of width `knee` (dB, >= 0). */
    inline float kneeOver (float over, float knee) noexcept
    {
        if (knee <= 0.01f) return juce::jmax (0.0f, over);
        const float h = knee * 0.5f;
        if (over <= -h) return 0.0f;
        if (over >= h) return over;
        const float t = over + h;
        return t * t / (2.0f * knee);
    }

    /** dB slope of the gain change above the threshold: 1/R - 1 (R >= 100 = infinity). */
    inline float slopeFor (float ratio) noexcept
    {
        return ratio >= 99.5f ? -1.0f : 1.0f / juce::jmax (1.0f, ratio) - 1.0f;
    }

    inline bool isFeedback (Algorithm a) noexcept
    {
        return a == Algorithm::fet || a == Algorithm::opto || a == Algorithm::variMu;
    }

    /** Each engine's knee: optical and tube engines are always soft, FET All is harder. */
    inline float engineKnee (Algorithm a, float knee) noexcept
    {
        switch (a)
        {
            case Algorithm::opto:   return knee + 8.0f;
            case Algorithm::variMu: return knee + 14.0f;
            case Algorithm::fetAll: return knee * 0.5f;
            case Algorithm::busVca:
            case Algorithm::punchVca:
            case Algorithm::fet:
            default:                return knee;
        }
    }

    /** Gain change (dB <= 0) for a knee-shaped overshoot `o` and slope `b`, with the engine's curve shape. */
    inline float engineCurve (Algorithm a, float o, float b) noexcept
    {
        switch (a)
        {
            case Algorithm::opto:     // the ratio grows with level (a cell that darkens more the harder it's lit)
                return b * o * (0.55f + 0.45f * smoothstep01 (o / 18.0f));
            case Algorithm::variMu:   // the mu tube's ratio rises gradually with gain reduction
                return b * o * (0.25f + 0.75f * smoothstep01 (o / 24.0f));
            case Algorithm::fetAll:   // over-compression: past the threshold louder gets quieter, then it settles
                return b * (1.18f * juce::jmin (o, 15.0f) + juce::jmax (0.0f, o - 15.0f));
            case Algorithm::busVca:
            case Algorithm::punchVca:
            case Algorithm::fet:
            default:
                return b * o;
        }
    }

    inline float limitRange (float gr, float rangeDb) noexcept
    {
        if (rangeDb >= 47.5f) return gr;
        const float r = juce::jmax (0.0f, rangeDb);
        if (r <= 0.0f) return 0.0f;
        return -smoothMin (-gr, r, 1.5f);
    }

    /** Everything targetFor() needs, worked out once per block. */
    struct Curve
    {
        Algorithm algorithm;
        float threshold, knee, half, slope, range;
        bool soft, limited;

        Curve (const CompSettings& s, bool feedback) noexcept
            : algorithm (s.algorithm), threshold (s.thresholdDb), knee (engineKnee (s.algorithm, s.kneeDb)), half (knee * 0.5f),
              slope (slopeFor (s.ratio)), range (s.rangeDb), soft (knee > 0.01f), limited (s.rangeDb < 47.5f)
        {
            // Feedback engines: see feedbackGr()
            if (feedback) { const float b = juce::jmax (-0.96f, slope); slope = b / (1.0f + b); }
        }
    };

    /** The gain change (dB) a detector level aims for: feedForwardGr() / feedbackGr() without branches on the level, so a
        loop over a block runs four samples at once. */
    template <Algorithm a>
    inline float targetFor (float levelDb, const Curve& c) noexcept
    {
        const float over = levelDb - c.threshold;
        const float t = over + c.half;
        const float bend = t * t / (2.0f * c.knee);
        const float below = over <= -c.half ? 0.0f : bend;
        const float hard = over > 0.0f ? over : 0.0f;
        const float o = c.soft ? (over >= c.half ? over : below) : hard;
        const float gr = engineCurve (a, o, c.slope);
        if (! c.limited) return gr;
        return c.range > 0.0f ? -smoothMin (-gr, c.range, 1.5f) : 0.0f;
    }

    /** The same with branches: better where every sample waits for the one before (the processor guesses the way and goes on). */
    template <Algorithm a>
    inline float targetInLoop (float levelDb, const Curve& c) noexcept
    {
        return limitRange (engineCurve (a, kneeOver (levelDb - c.threshold, c.knee), c.slope), c.range);
    }

    /** Runs f (std::integral_constant<Algorithm, a>) for the algorithm in use. */
    template <typename F>
    inline void withAlgorithm (Algorithm a, F&& f)
    {
        switch (a)
        {
            case Algorithm::busVca:   f (std::integral_constant<Algorithm, Algorithm::busVca>()); break;
            case Algorithm::punchVca: f (std::integral_constant<Algorithm, Algorithm::punchVca>()); break;
            case Algorithm::fet:      f (std::integral_constant<Algorithm, Algorithm::fet>()); break;
            case Algorithm::fetAll:   f (std::integral_constant<Algorithm, Algorithm::fetAll>()); break;
            case Algorithm::opto:     f (std::integral_constant<Algorithm, Algorithm::opto>()); break;
            case Algorithm::variMu:   f (std::integral_constant<Algorithm, Algorithm::variMu>()); break;
        }
    }

    /** Feed-forward curve on the input level (what the knee display shows). */
    inline float feedForwardGr (float inDb, const CompSettings& s) noexcept
    {
        const float o = kneeOver (inDb - s.thresholdDb, engineKnee (s.algorithm, s.kneeDb));
        return limitRange (engineCurve (s.algorithm, o, slopeFor (s.ratio)), s.rangeDb);
    }

    /** Feedback engines detect their own output y. With a slope b' = b / (1 + b) on y, the steady state
        (gr = b' (x + gr - T)) has the slope b on the input, i.e. the same ratio as the knob says. Feedback can't
        reach infinity: the ratio is capped (~25:1), like the hardware. */
    inline float feedbackGr (float outDb, const CompSettings& s) noexcept
    {
        const float b = juce::jmax (-0.96f, slopeFor (s.ratio));
        const float bf = b / (1.0f + b);
        const float o = kneeOver (outDb - s.thresholdDb, engineKnee (s.algorithm, s.kneeDb));
        return limitRange (engineCurve (s.algorithm, o, bf), s.rangeDb);
    }
}

//==============================================================================
float Compressor::staticGainDb (float inDb, const CompSettings& s) noexcept
{
    if (! isFeedback (s.algorithm)) return feedForwardGr (inDb, s);

    // Steady state of a feedback design: h = fb (x + h). q(h) = h - fb (x + h) increases monotonically (fb' <= 0),
    // so bisection always finds it.
    float lo = -90.0f, hi = 0.0f;
    for (int i = 0; i < 26; ++i)
    {
        const float mid = 0.5f * (lo + hi);
        if (mid - feedbackGr (inDb + mid, s) > 0.0f) hi = mid; else lo = mid;
    }
    return 0.5f * (lo + hi);
}

float Compressor::autoMakeupDb (const CompSettings& s) noexcept
{
    // Half the gain reduction a loud drum hit (-6 dBFS detector level) would get: close to the loudness lost on
    // typical drum material, without chasing the programme.
    return juce::jlimit (0.0f, 24.0f, -0.5f * staticGainDb (-6.0f, s));
}

float Compressor::colourAmount (Algorithm a, float grDb) noexcept
{
    const float g = juce::jmax (0.0f, -grDb);
    float c = 0.0f;
    switch (a)
    {
        case Algorithm::busVca:   c = 0.02f + 0.004f * g; break;
        case Algorithm::punchVca: c = 0.03f + 0.006f * g; break;
        case Algorithm::fet:      c = 0.05f + 0.012f * g; break;
        case Algorithm::fetAll:   c = 0.16f + 0.020f * g; break;
        case Algorithm::opto:     c = 0.04f + 0.006f * g; break;
        case Algorithm::variMu:   c = 0.06f + 0.014f * g; break;
    }
    return juce::jmin (0.6f, c);
}

//==============================================================================
void Compressor::prepare (double sampleRate, int maxBlockSize)
{
    fs = sampleRate > 0.0 ? sampleRate : 48000.0;
    for (auto* a : { &gains, &factors, &levels })
        for (auto& g : *a) g.assign ((size_t) juce::jmax (1, maxBlockSize), 0.0f);
    setSettings (settings);
    reset();
}

void Compressor::reset() noexcept
{
    meanSq.fill (0.0f);
    gr.fill (0.0f);
    grSlow.fill (0.0f);
    grOpto.fill (0.0f);
    prevGain.fill (1.0f);
    optoMemory = 0.0f;
    detectorDb = -120.0f;
}

float Compressor::coeff (float ms) const noexcept
{
    return ms <= 0.0f ? 1.0f : (float) (1.0 - std::exp (-1.0 / ((double) ms * 0.001 * fs)));
}

void Compressor::setSettings (const CompSettings& s) noexcept
{
    settings = s;
    feedback = isFeedback (s.algorithm);

    float attack = s.attackMs, release = s.releaseMs, rmsMs = 5.0f;
    switch (s.algorithm)
    {
        case Algorithm::busVca:   rmsBlend = 0.5f; rmsMs = 5.0f; break;
        case Algorithm::punchVca: rmsBlend = 1.0f; rmsMs = 8.0f; break;
        case Algorithm::fet:      rmsBlend = 0.0f; attack = juce::jmax (0.02f, attack); break;
        case Algorithm::fetAll:   rmsBlend = 0.0f; attack = juce::jmax (0.1f, attack); release *= 0.6f; break;
        case Algorithm::opto:     rmsBlend = 0.6f; rmsMs = 10.0f; attack = juce::jmax (2.0f, attack); break;
        case Algorithm::variMu:   rmsBlend = 0.6f; rmsMs = 6.0f; attack = juce::jmax (1.0f, attack); break;
    }

    attCoeff = coeff (attack);
    relCoeff = coeff (release);
    rmsCoeff = coeff (rmsMs);
    // auto release: a fast stage recovers short hits, a slow stage holds sustained compression
    fastRelCoeff = coeff (juce::jmax (10.0f, release * 0.35f));
    slowAttCoeff = coeff (juce::jlimit (150.0f, 1500.0f, release * 10.0f));
    slowRelCoeff = coeff (release * 3.0f);
    // opto: fast part of the release (~50% of the reduction) and slower attack of the slow part
    optoFastRel = coeff (juce::jlimit (40.0f, 90.0f, release * 0.06f));
    optoSlowAtt = coeff (attack * 3.0f);
    // punch VCA: constant-rate release, `release` = time to recover 10 dB
    releaseRateDbPerSample = (float) (10.0 / ((double) juce::jmax (1.0f, release) * 0.001 * fs));
}

/** Attack and release of one channel's gain reduction, taken out of the class for a sample loop. */
struct Compressor::Ballistics
{
    enum Mode { classic, dual, linear, optical };   // dual: Auto Release; linear: Punch VCA's constant rate

    float g, slow;                                  // slow: the second stage of dual and optical
    float att, rel, slowAtt, slowRel, rate;

    /** One sample: target in, gain change (dB) out. */
    template <int mode>
    float step (float t) noexcept
    {
        float out;
        if constexpr (mode == linear)
        {
            if (t < g)
            {
                // programme-dependent attack: bigger jumps are caught faster
                const float k = juce::jlimit (0.5f, 4.0f, (g - t) / 10.0f);
                g += (1.0f - std::pow (1.0f - att, k)) * (t - g);
            }
            else g = juce::jmin (t, g + rate);
            out = g;
        }
        else
        {
            g += (t < g ? att : rel) * (t - g);
            out = g;
            if constexpr (mode == optical || mode == dual)
            {
                slow += (t < slow ? slowAtt : slowRel) * (t - slow);
                out = mode == optical ? 0.5f * (g + slow) : juce::jmin (g, slow);
            }
        }
        return out > -1.0e-6f ? 0.0f : out;
    }

    int mode;
};

Compressor::Ballistics Compressor::ballisticsOf (int channel, float optoSlowRel) const noexcept
{
    const auto c = (size_t) channel;
    if (settings.algorithm == Algorithm::opto)
        return { gr[c], grOpto[c], attCoeff, optoFastRel, optoSlowAtt, optoSlowRel, 0.0f, Ballistics::optical };
    if (settings.autoRelease)
        return { gr[c], grSlow[c], attCoeff, fastRelCoeff, slowAttCoeff, slowRelCoeff, 0.0f, Ballistics::dual };
    return { gr[c], 0.0f, attCoeff, relCoeff, 0.0f, 0.0f, releaseRateDbPerSample,
             settings.algorithm == Algorithm::punchVca ? Ballistics::linear : Ballistics::classic };
}

void Compressor::keep (int channel, const Ballistics& b) noexcept
{
    const auto c = (size_t) channel;
    gr[c] = b.g;
    if (b.mode == Ballistics::optical) grOpto[c] = b.slow;
    if (b.mode == Ballistics::dual)    grSlow[c] = b.slow;
}

/** The detector hears the input: level, target, ballistics and gain one after the other, each over the whole block. */
void Compressor::computeForward (const float* const* detector, int numCh, int n) noexcept
{
    const Curve curve (settings, false);
    const float link = juce::jlimit (0.0f, 1.0f, settings.stereoLink);
    const float rms = rmsCoeff, blend = rmsBlend;

    for (int c = 0; c < numCh; ++c)
    {
        const float* x = detector[c];
        float* l = levels[(size_t) c].data();
        float m = meanSq[(size_t) c];
        for (int i = 0; i < n; ++i)
        {
            m += rms * (x[i] * x[i] - m);
            if (m < 1.0e-20f) m = 0.0f;
            l[i] = m;
        }
        meanSq[(size_t) c] = m;
        if (blend > 0.0f)
            for (int i = 0; i < n; ++i) { const float a = std::abs (x[i]); l[i] = a + blend * (std::sqrt (l[i]) - a); }
        else
            for (int i = 0; i < n; ++i) l[i] = std::abs (x[i]);
    }
    if (numCh == 2)
    {
        float* a = levels[0].data();
        float* b = levels[1].data();
        for (int i = 0; i < n; ++i)
        {
            const float loudest = a[i] > b[i] ? a[i] : b[i];
            a[i] = a[i] + link * (loudest - a[i]);
            b[i] = b[i] + link * (loudest - b[i]);
        }
    }

    withAlgorithm (settings.algorithm, [&] (auto a)
    {
        for (int c = 0; c < numCh; ++c)
        {
            const float* l = levels[(size_t) c].data();
            float* g = gains[(size_t) c].data();
            for (int i = 0; i < n; ++i) g[i] = targetFor<decltype (a)::value> (st::dsp::quickGainToDb (l[i]), curve);
        }
    });

    Ballistics b[2] = { ballisticsOf (0, 0.0f), ballisticsOf (1, 0.0f) };
    float* g[2] = { gains[0].data(), gains[1].data() };
    auto follow = [&] (auto mode)
    {
        constexpr int m = decltype (mode)::value;
        auto b0 = b[0], b1 = b[1];
        if (numCh > 1) for (int i = 0; i < n; ++i) { g[0][i] = b0.step<m> (g[0][i]); g[1][i] = b1.step<m> (g[1][i]); }
        else           for (int i = 0; i < n; ++i) g[0][i] = b0.step<m> (g[0][i]);
        b[0] = b0; b[1] = b1;
    };
    switch (b[0].mode)
    {
        case Ballistics::linear: follow (std::integral_constant<int, Ballistics::linear>()); break;
        case Ballistics::dual:   follow (std::integral_constant<int, Ballistics::dual>()); break;
        default:                 follow (std::integral_constant<int, Ballistics::classic>()); break;
    }
    for (int c = 0; c < numCh; ++c)
    {
        keep (c, b[c]);
        st::dsp::dbToGain (g[c], factors[(size_t) c].data(), n);
        prevGain[(size_t) c] = factors[(size_t) c][(size_t) n - 1];
    }
}

/** The detector hears its own output, so one sample waits for the other. Here every step keeps the library's logarithm and
    exponential: with a fast attack such a loop rings by itself, and the last digit of each step ends up in the sound. */
template <Algorithm a, int numCh>
void Compressor::computeFeedback (const float* const* detector, int n) noexcept
{
    const Curve curve (settings, true);
    const float link = juce::jlimit (0.0f, 1.0f, settings.stereoLink);
    const float dt = (float) (1.0 / fs);
    const float rms = rmsCoeff, blend = rmsBlend;
    constexpr bool opto = a == Algorithm::opto;
    // opto: the slow tail lengthens with how long / hard the cell has been lit (memory, per block)
    const float optoSlowRel = opto ? coeff (settings.releaseMs * (1.0f + optoMemory * (settings.autoRelease ? 2.0f : 1.0f))) : 0.0f;

    auto run = [&] (auto mode)
    {
        Ballistics b[2] = { ballisticsOf (0, optoSlowRel), ballisticsOf (1, optoSlowRel) };
        float m[2] = { meanSq[0], meanSq[1] }, factor[2] = { prevGain[0], prevGain[1] };
        float memory = optoMemory;
        for (int i = 0; i < n; ++i)
        {
            float lin[2] = { 0.0f, 0.0f }, maxLin = 0.0f;
            for (int c = 0; c < numCh; ++c)
            {
                const float x = detector[c][i] * factor[c];
                m[c] += rms * (x * x - m[c]);
                if (m[c] < 1.0e-20f) m[c] = 0.0f;
                const float level = std::abs (x);
                lin[c] = blend > 0.0f ? level + blend * (std::sqrt (m[c]) - level) : level;
                maxLin = juce::jmax (maxLin, lin[c]);
            }

            float outMax = 0.0f;
            for (int c = 0; c < numCh; ++c)
            {
                const float l = lin[c] + link * (maxLin - lin[c]);
                const float out = b[c].template step<decltype (mode)::value> (targetInLoop<a> (st::dsp::gainToDb (l, -120.0f), curve));
                gains[(size_t) c][(size_t) i] = out;
                factor[c] = out < 0.0f ? st::dsp::dbToGain (out) : 1.0f;
                factors[(size_t) c][(size_t) i] = factor[c];
                outMax = juce::jmin (outMax, out);
            }

            if constexpr (opto)
            {
                const float depth = -outMax;
                memory += dt * (depth > 2.0f ? depth / 12.0f : 0.0f) - dt * memory / 4.0f;
                memory = juce::jlimit (0.0f, 3.0f, memory);
            }
        }
        for (int c = 0; c < numCh; ++c)
        {
            keep (c, b[c]);
            meanSq[(size_t) c] = m[c];
            prevGain[(size_t) c] = factor[c];
        }
        optoMemory = memory;
    };
    if constexpr (opto) run (std::integral_constant<int, Ballistics::optical>());
    else if (settings.autoRelease) run (std::integral_constant<int, Ballistics::dual>());
    else run (std::integral_constant<int, Ballistics::classic>());
}

void Compressor::computeGain (const float* const* detector, int numCh, int n) noexcept
{
    numCh = juce::jlimit (1, kMaxChannels, numCh);
    n = juce::jmin (n, (int) gains[0].size());
    if (n <= 0) return;

    float peakIn = 0.0f;
    for (int c = 0; c < numCh; ++c) peakIn = juce::jmax (peakIn, st::dsp::peakOf (detector[c], n));

    auto back = [&] (auto a)
    {
        if (numCh > 1) computeFeedback<decltype (a)::value, 2> (detector, n);
        else           computeFeedback<decltype (a)::value, 1> (detector, n);
    };
    switch (settings.algorithm)
    {
        case Algorithm::fet:    back (std::integral_constant<Algorithm, Algorithm::fet>()); break;
        case Algorithm::opto:   back (std::integral_constant<Algorithm, Algorithm::opto>()); break;
        case Algorithm::variMu: back (std::integral_constant<Algorithm, Algorithm::variMu>()); break;
        case Algorithm::busVca:
        case Algorithm::punchVca:
        case Algorithm::fetAll:
        default:                computeForward (detector, numCh, n); break;
    }

    for (int c = numCh; c < kMaxChannels; ++c)
    {
        std::copy (gains[0].begin(), gains[0].begin() + n, gains[(size_t) c].begin());
        std::copy (factors[0].begin(), factors[0].begin() + n, factors[(size_t) c].begin());
    }
    detectorDb = st::dsp::gainToDb (peakIn, -120.0f);
}

} // namespace stdc
