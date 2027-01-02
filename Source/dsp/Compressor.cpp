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
        float threshold, knee, half, invTwoKnee, slope, range, threshStartLin, zeroTarget;
        bool soft, limited;

        Curve (const CompSettings& s, bool feedback) noexcept
            : algorithm (s.algorithm), threshold (s.thresholdDb), knee (engineKnee (s.algorithm, s.kneeDb)), half (knee * 0.5f),
              invTwoKnee (knee > 0.01f ? 0.5f / knee : 0.0f),
              slope (slopeFor (s.ratio)), range (s.rangeDb),
              threshStartLin (st::dsp::dbToGain (s.thresholdDb - (knee > 0.01f ? knee * 0.5f : 0.0f))),
              zeroTarget (limitRange (0.0f, s.rangeDb)),
              soft (knee > 0.01f), limited (s.rangeDb < 47.5f)
        {
            // Feedback engines: see feedbackGr()
            if (feedback) { const float b = juce::jmax (-0.96f, slope); slope = b / (1.0f + b); }
        }
    };

    /** 4-wide SIMD targetFor(). */
    template <Algorithm a>
    inline st::dsp::Float4 targetFor4 (st::dsp::Float4 levelDb, const Curve& c) noexcept
    {
        using namespace st::dsp;
        const Float4 zero = four (0.0f), one = four (1.0f);
        const Float4 over = levelDb - four (c.threshold);
        Float4 o;
        if (c.soft)
        {
            const Float4 h = four (c.half);
            const Float4 t = over + h;
            const Float4 bend = (t * t) * four (c.invTwoKnee);
            const Float4 below = ifLarger (over, -h, bend, zero);
            o = ifLarger (over, h, over, below);
        }
        else
        {
            o = larger (over, zero);
        }
        const Float4 b = four (c.slope);
        Float4 gr;
        if constexpr (a == Algorithm::opto)
        {
            const Float4 x = smaller (larger (o * four (1.0f / 18.0f), zero), one);
            const Float4 ss = x * x * (four (3.0f) - four (2.0f) * x);
            gr = b * o * (four (0.55f) + four (0.45f) * ss);
        }
        else if constexpr (a == Algorithm::variMu)
        {
            const Float4 x = smaller (larger (o * four (1.0f / 24.0f), zero), one);
            const Float4 ss = x * x * (four (3.0f) - four (2.0f) * x);
            gr = b * o * (four (0.25f) + four (0.75f) * ss);
        }
        else if constexpr (a == Algorithm::fetAll)
        {
            const Float4 c15 = four (15.0f);
            gr = b * (four (1.18f) * smaller (o, c15) + larger (o - c15, zero));
        }
        else
        {
            gr = b * o;
        }
        if (! c.limited) return gr;
        if (c.range <= 0.0f) return zero;
        const Float4 ng = -gr, r = four (c.range);
        const Float4 h = smaller (larger (four (0.5f) + four (0.5f / 1.5f) * (r - ng), zero), one);
        return -(r + (ng - r) * h - four (1.5f) * h * (one - h));
    }

    /** The gain change (dB) a detector level aims for: feedForwardGr() / feedbackGr() without branches on the level, so a
        loop over a block runs four samples at once. */
    template <Algorithm a>
    inline float targetFor (float levelDb, const Curve& c) noexcept
    {
        const float over = levelDb - c.threshold;
        const float t = over + c.half;
        const float bend = t * t * c.invTwoKnee;
        const float below = over <= -c.half ? 0.0f : bend;
        const float hard = over > 0.0f ? over : 0.0f;
        const float o = c.soft ? (over >= c.half ? over : below) : hard;
        const float gr = engineCurve (a, o, c.slope);
        if (! c.limited) return gr;
        return c.range > 0.0f ? -smoothMin (-gr, c.range, 1.5f) : 0.0f;
    }

    /** The same with branches and precomputed reciprocals (zero divisions in the serial feedback critical path). */
    template <Algorithm a>
    inline float targetInLoop (float levelDb, const Curve& c) noexcept
    {
        const float over = levelDb - c.threshold;
        float o;
        if (c.soft)
        {
            if (over <= -c.half) return c.zeroTarget;
            if (over >= c.half) o = over;
            else { const float t = over + c.half; o = t * t * c.invTwoKnee; }
        }
        else
        {
            if (over <= 0.0f) return c.zeroTarget;
            o = over;
        }
        float gr;
        if constexpr (a == Algorithm::opto)
        {
            const float x = juce::jlimit (0.0f, 1.0f, o * (1.0f / 18.0f));
            gr = c.slope * o * (0.55f + 0.45f * (x * x * (3.0f - 2.0f * x)));
        }
        else if constexpr (a == Algorithm::variMu)
        {
            const float x = juce::jlimit (0.0f, 1.0f, o * (1.0f / 24.0f));
            gr = c.slope * o * (0.25f + 0.75f * (x * x * (3.0f - 2.0f * x)));
        }
        else if constexpr (a == Algorithm::fetAll)
        {
            gr = c.slope * (1.18f * juce::jmin (o, 15.0f) + juce::jmax (0.0f, o - 15.0f));
        }
        else
        {
            gr = c.slope * o;
        }
        if (! c.limited) return gr;
        if (c.range <= 0.0f) return 0.0f;
        const float ng = -gr, r = c.range;
        if (ng <= r - 1.5f) return gr;
        if (ng >= r + 1.5f) return -r;
        const float h = 0.5f + (0.5f / 1.5f) * (r - ng);
        return -(r + (ng - r) * h - 1.5f * h * (1.0f - h));
    }

    inline st::dsp::Float4 pack2 (float a, float b) noexcept
    {
       #if defined (__aarch64__) || defined (__ARM_NEON)
        float32x4_t v = vdupq_n_f32 (0.0f);
        v = vsetq_lane_f32 (a, v, 0);
        v = vsetq_lane_f32 (b, v, 1);
        return (st::dsp::Float4) v;
       #elif defined (ST_SIMD_SSE2)
        return st::dsp::Float4 (_mm_set_ps (0.0f, 0.0f, b, a));
       #elif defined (__clang__) || defined (__GNUC__)
        return st::dsp::Float4 { a, b, 0.0f, 0.0f };
       #else
        alignas (16) const float t[4] = { a, b, 0.0f, 0.0f };
        return st::dsp::load4 (t);
       #endif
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

Compressor::Timing Compressor::timingOf (const CompSettings& s) noexcept
{
    float attack = s.attackMs, release = s.releaseMs;
    switch (s.algorithm)
    {
        case Algorithm::fet:      attack = juce::jmax (0.02f, attack); break;
        case Algorithm::fetAll:   attack = juce::jmax (0.1f, attack); release *= 0.6f; break;
        case Algorithm::opto:     attack = juce::jmax (2.0f, attack); break;
        case Algorithm::variMu:   attack = juce::jmax (1.0f, attack); break;
        case Algorithm::busVca:
        case Algorithm::punchVca: break;
    }
    return { attack, release, isFeedback (s.algorithm) };
}

void Compressor::setSettings (const CompSettings& s) noexcept
{
    settings = s;
    const auto timing = timingOf (s);
    const float attack = timing.attackMs, release = timing.releaseMs;
    feedback = timing.feedback;
    float rmsMs = 5.0f;
    switch (s.algorithm)
    {
        case Algorithm::busVca:   rmsBlend = 0.5f; rmsMs = 5.0f; break;
        case Algorithm::punchVca: rmsBlend = 1.0f; rmsMs = 8.0f; break;
        case Algorithm::fet:      rmsBlend = 0.0f; break;
        case Algorithm::fetAll:   rmsBlend = 0.0f; break;
        case Algorithm::opto:     rmsBlend = 0.6f; rmsMs = 10.0f; break;
        case Algorithm::variMu:   rmsBlend = 0.6f; rmsMs = 6.0f; break;
    }

    attCoeff = coeff (attack);
    // below 5 ms: a feedback loop settles within a sample at best, and would swing if it were asked for more
    const bool quick = s.releaseMs < limits::releaseMin;
    const float b = juce::jmax (-0.96f, slopeFor (s.ratio));
    fastestRel = quick && feedback ? 1.0f / (1.0f - 1.7f * b / (1.0f + b)) : 1.0f;
    relCoeff = juce::jmin (fastestRel, coeff (release));
    rmsCoeff = coeff (rmsMs);
    rmsPlan.set (1.0 - (double) rmsCoeff, (double) rmsCoeff, 1.0 - (double) rmsCoeff, (double) rmsCoeff);
    attLog2 = attCoeff < 1.0f ? std::log2 ((double) juce::jmax (1.0e-30f, 1.0f - attCoeff)) : -100.0;
    attSmall = 1.0f - std::pow (1.0f - attCoeff, 0.5f);
    attBig   = 1.0f - std::pow (1.0f - attCoeff, 4.0f);
    // auto release: a fast stage recovers short hits, a slow stage holds sustained compression
    // (not below 10 ms, but for a release below 5 ms, which comes down to it from there)
    fastRelCoeff = juce::jmin (fastestRel, coeff (juce::jmax (quick ? juce::jmin (10.0f, 2.0f * s.releaseMs) : 10.0f, release * 0.35f)));
    slowAttCoeff = coeff (juce::jlimit (150.0f, 1500.0f, release * 10.0f));
    slowRelCoeff = juce::jmin (fastestRel, coeff (release * 3.0f));
    // opto: fast part of the release (~50% of the reduction) and slower attack of the slow part
    optoFastRel = coeff (juce::jlimit (40.0f, 90.0f, release * 0.06f));
    optoSlowAtt = coeff (attack * 3.0f);
    // punch VCA: constant-rate release, `release` = time to recover 10 dB
    releaseRateDbPerSample = (float) (10.0 / ((double) juce::jmax (0.1f, release) * 0.001 * fs));
}

/** Attack and release of one channel's gain reduction, taken out of the class for a sample loop. */
struct Compressor::Ballistics
{
    enum Mode { classic, dual, linear, optical };   // dual: Auto Release; linear: Punch VCA's constant rate

    float g, slow;                                  // slow: the second stage of dual and optical
    float att, rel, slowAtt, slowRel, rate, attSmall, attBig;
    double attLog2;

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
                const float k = (g - t) * 0.1f;
                const float c = k <= 0.5f ? attSmall : (k >= 4.0f ? attBig : (1.0f - (float) st::dsp::quickExp2 ((double) k * attLog2)));
                g += c * (t - g);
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
        return { gr[c], grOpto[c], attCoeff, optoFastRel, optoSlowAtt, optoSlowRel, 0.0f, attSmall, attBig, attLog2, Ballistics::optical };
    if (settings.autoRelease)
        return { gr[c], grSlow[c], attCoeff, fastRelCoeff, slowAttCoeff, slowRelCoeff, 0.0f, attSmall, attBig, attLog2, Ballistics::dual };
    return { gr[c], 0.0f, attCoeff, relCoeff, 0.0f, 0.0f, releaseRateDbPerSample, attSmall, attBig, attLog2,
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
    using namespace st::dsp;
    const Curve curve (settings, false);
    const float link = juce::jlimit (0.0f, 1.0f, settings.stereoLink);
    const float blend = rmsBlend;

    if (blend > 0.0f)
    {
        for (int c = 0; c < numCh; ++c)
        {
            const float* x = detector[c];
            float* l = levels[(size_t) c].data();
            int i = 0;
            for (; i + 4 <= n; i += 4) { const Float4 vx = load4 (x + i); store4 (l + i, vx * vx); }
            for (; i < n; ++i) l[i] = x[i] * x[i];
        }
        if (numCh == 2)
        {
            double m0 = meanSq[0], m1 = meanSq[1];
            rmsPlan.processStereo (m0, m1, levels[0].data(), levels[1].data(), n);
            meanSq[0] = m0 < 1.0e-20 ? 0.0f : (float) m0;
            meanSq[1] = m1 < 1.0e-20 ? 0.0f : (float) m1;
        }
        else
        {
            double m0 = meanSq[0];
            rmsPlan.processMono (m0, levels[0].data(), n);
            meanSq[0] = m0 < 1.0e-20 ? 0.0f : (float) m0;
        }
        const Float4 vBlend = four (blend), vZero = four (0.0f);
        for (int c = 0; c < numCh; ++c)
        {
            const float* x = detector[c];
            float* l = levels[(size_t) c].data();
            int i = 0;
            for (; i + 4 <= n; i += 4)
            {
                const Float4 a = magnitude (load4 (x + i));
                const Float4 r = squareRoot (larger (load4 (l + i), vZero));
                store4 (l + i, a + vBlend * (r - a));
            }
            for (; i < n; ++i)
            {
                const float a = std::abs (x[i]);
                l[i] = a + blend * (std::sqrt (juce::jmax (0.0f, l[i])) - a);
            }
        }
    }
    else
    {
        for (int c = 0; c < numCh; ++c)
        {
            const float* x = detector[c];
            float* l = levels[(size_t) c].data();
            int i = 0;
            for (; i + 4 <= n; i += 4) store4 (l + i, magnitude (load4 (x + i)));
            for (; i < n; ++i) l[i] = std::abs (x[i]);
        }
    }

    Ballistics b[2] = { ballisticsOf (0, 0.0f), ballisticsOf (1, 0.0f) };
    const bool linkedMono = numCh == 2 && link >= 1.0f
                            && juce::exactlyEqual (b[0].g, b[1].g)
                            && juce::exactlyEqual (b[0].slow, b[1].slow);

    if (numCh == 2)
    {
        float* a = levels[0].data();
        float* bb = levels[1].data();
        if (linkedMono)
        {
            int i = 0;
            for (; i + 4 <= n; i += 4) store4 (a + i, larger (load4 (a + i), load4 (bb + i)));
            for (; i < n; ++i) a[i] = a[i] > bb[i] ? a[i] : bb[i];
        }
        else if (link > 0.0f)
        {
            const Float4 vLink = four (link);
            int i = 0;
            for (; i + 4 <= n; i += 4)
            {
                const Float4 va = load4 (a + i), vb = load4 (bb + i);
                const Float4 mx = larger (va, vb);
                store4 (a + i,  va + vLink * (mx - va));
                store4 (bb + i, vb + vLink * (mx - vb));
            }
            for (; i < n; ++i)
            {
                const float mx = a[i] > bb[i] ? a[i] : bb[i];
                a[i]  += link * (mx - a[i]);
                bb[i] += link * (mx - bb[i]);
            }
        }
    }

    const int todo = linkedMono ? 1 : numCh;
    const Float4 vTiny = four (1.0e-30f), vFloor = four (-120.0f);
    withAlgorithm (settings.algorithm, [&] (auto a)
    {
        constexpr Algorithm algo = decltype (a)::value;
        for (int c = 0; c < todo; ++c)
        {
            const float* l = levels[(size_t) c].data();
            float* g = gains[(size_t) c].data();
            int i = 0;
            for (; i + 4 <= n; i += 4)
            {
                const Float4 db = larger (quickGainToDb (larger (load4 (l + i), vTiny)), vFloor);
                store4 (g + i, targetFor4<algo> (db, curve));
            }
            for (; i < n; ++i) g[i] = targetFor<algo> (quickGainToDb (l[i]), curve);
        }
    });

    float* g[2] = { gains[0].data(), gains[1].data() };
    auto follow = [&] (auto mode)
    {
        constexpr int m = decltype (mode)::value;
        auto b0 = b[0], b1 = b[1];
        if (todo > 1) for (int i = 0; i < n; ++i) { g[0][i] = b0.step<m> (g[0][i]); g[1][i] = b1.step<m> (g[1][i]); }
        else          for (int i = 0; i < n; ++i) g[0][i] = b0.step<m> (g[0][i]);
        b[0] = b0;
        b[1] = todo > 1 ? b1 : b0;
    };
    switch (b[0].mode)
    {
        case Ballistics::linear: follow (std::integral_constant<int, Ballistics::linear>()); break;
        case Ballistics::dual:   follow (std::integral_constant<int, Ballistics::dual>()); break;
        default:                 follow (std::integral_constant<int, Ballistics::classic>()); break;
    }
    for (int c = 0; c < todo; ++c)
    {
        keep (c, b[c]);
        dbToGain (g[c], factors[(size_t) c].data(), n);
        prevGain[(size_t) c] = factors[(size_t) c][(size_t) n - 1];
    }
    if (linkedMono)
    {
        keep (1, b[0]);
        std::memcpy (gains[1].data(), gains[0].data(), (size_t) n * sizeof (float));
        std::memcpy (factors[1].data(), factors[0].data(), (size_t) n * sizeof (float));
        prevGain[1] = prevGain[0];
    }
    lastLinkedMono = linkedMono;
}

/** Feedback loop:
    - Touchy fast high-ratio loops use exact libm log/exp step by step with threshold short-circuiting.
    - Peak-only feedback (`fet`, rmsBlend == 0) precomputes dB(|in|) once over the block so the sample loop is pure dB addition (zero log/exp/sqrt).
    - RMS-blended feedback (`opto`, `variMu`) tracks M = m / gain^2 with a 3rd-order Taylor step in Float4 SIMD, keeping log/sqrt off the critical path. */
template <Algorithm a, int numCh>
void Compressor::computeFeedback (const float* const* detector, int n) noexcept
{
    using namespace st::dsp;
    const Curve curve (settings, true);
    const float link = juce::jlimit (0.0f, 1.0f, settings.stereoLink);
    const float dt = (float) (1.0 / fs);
    const float optoCharge = dt * (1.0f / 12.0f), optoDecay = dt * 0.25f;
    const float rms = rmsCoeff, blend = rmsBlend;
    const float startLin = curve.threshStartLin;
    const float startDb = curve.threshold - (curve.soft ? curve.half : 0.0f);
    const float zeroTgt = curve.zeroTarget;
    constexpr bool opto = a == Algorithm::opto;
    constexpr bool useRms = a != Algorithm::fet;

    const float rawB = juce::jmax (-0.96f, slopeFor (settings.ratio));
    const bool touchy = attCoeff * (1.0f - 1.7f * rawB / (1.0f + rawB)) >= 1.0f;
    // opto: the slow tail lengthens with how long / hard the cell has been lit (memory, per block)
    const float optoSlowRel = opto ? juce::jmin (fastestRel, coeff (settings.releaseMs * (1.0f + optoMemory * (settings.autoRelease ? 2.0f : 1.0f)))) : 0.0f;

    auto updateOptoMemory = [&] (const float* ga, const float* gb, bool linked) noexcept
    {
        if constexpr (opto)
        {
            float memory = optoMemory;
            if (linked || numCh == 1)
            {
                for (int i = 0; i < n; ++i)
                {
                    const float depth = -ga[i];
                    memory += (depth > 2.0f ? depth * optoCharge : 0.0f) - memory * optoDecay;
                    memory = juce::jlimit (0.0f, 3.0f, memory);
                }
            }
            else
            {
                for (int i = 0; i < n; ++i)
                {
                    const float outMax = ga[i] < gb[i] ? ga[i] : gb[i];
                    const float depth = -outMax;
                    memory += (depth > 2.0f ? depth * optoCharge : 0.0f) - memory * optoDecay;
                    memory = juce::jlimit (0.0f, 3.0f, memory);
                }
            }
            optoMemory = memory;
        }
    };

    auto run = [&] (auto mode)
    {
        constexpr int mMode = decltype (mode)::value;
        Ballistics b[2] = { ballisticsOf (0, optoSlowRel), ballisticsOf (1, optoSlowRel) };
        float* g0 = gains[0].data();
        float* g1 = numCh > 1 ? gains[1].data() : nullptr;
        float* f0 = factors[0].data();
        float* f1 = numCh > 1 ? factors[1].data() : nullptr;
        const float* d0 = detector[0];
        const float* d1 = numCh > 1 ? detector[1] : nullptr;

        const bool linkedOne = numCh == 2 && link >= 1.0f
                               && juce::exactlyEqual (b[0].g, b[1].g)
                               && juce::exactlyEqual (b[0].slow, b[1].slow)
                               && juce::exactlyEqual (prevGain[0], prevGain[1]);
        lastLinkedMono = linkedOne;

        // ---- 1) Peak-only feedback (FET, non-touchy): dB(|x * g|) == dB(|x|) + gDb, zero log/exp inside loop!
        if constexpr (! useRms)
        {
            if (! touchy)
            {
                float* l0 = levels[0].data();
                float* l1 = numCh > 1 ? levels[1].data() : nullptr;
                if (linkedOne)
                {
                    int i = 0;
                    for (; i + 4 <= n; i += 4)
                        store4 (l0 + i, larger (magnitude (load4 (d0 + i)), magnitude (load4 (d1 + i))));
                    for (; i < n; ++i) l0[i] = juce::jmax (std::abs (d0[i]), std::abs (d1[i]));
                    gainToDb (l0, l0, n, -600.0f);

                    auto b0 = b[0];
                    float out = prevGain[0] < 1.0f ? quickGainToDb (prevGain[0], -120.0f) : 0.0f;
                    for (int k = 0; k < n; ++k)
                    {
                        const float lvl = l0[k] + out;
                        const float tgt = lvl > startDb ? targetInLoop<a> (lvl, curve) : zeroTgt;
                        out = b0.template step<mMode> (tgt);
                        g0[k] = out;
                    }
                    keep (0, b0); keep (1, b0);
                    dbToGain (g0, f0, n);
                    std::memcpy (g1, g0, (size_t) n * sizeof (float));
                    std::memcpy (f1, f0, (size_t) n * sizeof (float));
                    prevGain[0] = prevGain[1] = f0[n - 1];
                    return;
                }
                else if constexpr (numCh == 1)
                {
                    int i = 0;
                    for (; i + 4 <= n; i += 4) store4 (l0 + i, magnitude (load4 (d0 + i)));
                    for (; i < n; ++i) l0[i] = std::abs (d0[i]);
                    gainToDb (l0, l0, n, -600.0f);

                    auto b0 = b[0];
                    float out = prevGain[0] < 1.0f ? quickGainToDb (prevGain[0], -120.0f) : 0.0f;
                    for (int k = 0; k < n; ++k)
                    {
                        const float lvl = l0[k] + out;
                        const float tgt = lvl > startDb ? targetInLoop<a> (lvl, curve) : zeroTgt;
                        out = b0.template step<mMode> (tgt);
                        g0[k] = out;
                    }
                    keep (0, b0);
                    dbToGain (g0, f0, n);
                    prevGain[0] = f0[n - 1];
                    return;
                }
                else
                {
                    // Unlinked stereo FET: precompute |d0|, |d1| dB in SIMD; linear link only when 0 < link < 1
                    int i = 0;
                    for (; i + 4 <= n; i += 4)
                    {
                        store4 (l0 + i, magnitude (load4 (d0 + i)));
                        store4 (l1 + i, magnitude (load4 (d1 + i)));
                    }
                    for (; i < n; ++i) { l0[i] = std::abs (d0[i]); l1[i] = std::abs (d1[i]); }
                    if (link <= 0.0f)
                    {
                        gainToDb (l0, l0, n, -600.0f);
                        gainToDb (l1, l1, n, -600.0f);
                        auto b0 = b[0], b1 = b[1];
                        float out0 = prevGain[0] < 1.0f ? quickGainToDb (prevGain[0], -120.0f) : 0.0f;
                        float out1 = prevGain[1] < 1.0f ? quickGainToDb (prevGain[1], -120.0f) : 0.0f;
                        for (int k = 0; k < n; ++k)
                        {
                            const float lv0 = l0[k] + out0, lv1 = l1[k] + out1;
                            out0 = b0.template step<mMode> (lv0 > startDb ? targetInLoop<a> (lv0, curve) : zeroTgt);
                            out1 = b1.template step<mMode> (lv1 > startDb ? targetInLoop<a> (lv1, curve) : zeroTgt);
                            g0[k] = out0; g1[k] = out1;
                        }
                        keep (0, b0); keep (1, b1);
                        dbToGain (g0, f0, n);
                        dbToGain (g1, f1, n);
                        prevGain[0] = f0[n - 1]; prevGain[1] = f1[n - 1];
                        return;
                    }
                }
            }
        }

        // ---- 2) RMS-blended feedback (Opto & Vari-Mu, non-touchy): M = m / gain^2 with 3rd-order Taylor step in Float4!
        if constexpr (useRms)
        {
            if (! touchy && (linkedOne || numCh == 1 || rawB > -0.95f))
            {
                const Float4 one = four (1.0f), tiny = four (1.0e-30f);
                const Float4 vRms = four (rms), keep1 = four (1.0f - rms);
                const Float4 vPeak = four (1.0f - blend), vAvg = four (blend);
                const Float4 toNepers = four (-0.23025850929940458f), toDb = four (8.685889638065035f);
                const float gInit0 = juce::jmax (1.0e-12f, prevGain[0]);
                const float gInit1 = numCh > 1 ? juce::jmax (1.0e-12f, prevGain[1]) : 1.0f;
                const float uInit0 = prevGain[0] < 1.0f ? quickGainToDb (gInit0, -120.0f) : 0.0f;
                const float uInit1 = (numCh > 1 && prevGain[1] < 1.0f) ? quickGainToDb (gInit1, -120.0f) : 0.0f;

                Float4 square = pack2 (meanSq[0] / (gInit0 * gInit0),
                                       numCh > 1 ? meanSq[1] / (gInit1 * gInit1) : 0.0f);
                Float4 u = pack2 (uInit0, uInit1), applied = u;

                auto b0 = b[0], b1 = b[1];
                if (linkedOne)
                {
                    float uScalar = uInit0;
                    float appliedScalar = uInit0;
                    for (int i = 0; i < n; ++i)
                    {
                        const Float4 x = pack2 (d0[i], d1[i]);
                        const Float4 power = vRms * (x * x);
                        const Float4 kept = keep1 * square;
                        const Float4 guess = power + kept + tiny;
                        const Float4 root = squareRoot (guess);
                        const Float4 heard = larger (vPeak * magnitude (x) + vAvg * root, tiny);
                        const float dz = -0.23025850929940458f * (uScalar - appliedScalar);
                        const float az = std::abs (dz);
                        float lv;
                        if (az < 1.0e-7f)
                        {
                            square = guess;
                            const float h0 = lane (heard, 0), h1 = lane (heard, 1);
                            const float hm = h0 > h1 ? h0 : h1;
                            lv = quickGainToDb (hm, -120.0f) + uScalar;
                        }
                        else if (az < 0.02f)
                        {
                            const Float4 z = four (dz);
                            const Float4 vu = four (uScalar);
                            const Float4 f = kept / guess;
                            const Float4 bv = (vAvg * root) / heard;
                            const Float4 h1 = four (0.5f) * f * bv, f2 = f * f;
                            const Float4 h2 = bv * (four (0.25f) * f - four (0.125f) * f2);
                            const Float4 h3 = bv * (four (1.0f / 12.0f) * f - four (0.125f) * f2 + four (0.0625f) * f2 * f);
                            const Float4 c1 = toDb * h1;
                            const Float4 c2 = toDb * (h2 - four (0.5f) * h1 * h1);
                            const Float4 c3 = toDb * (h3 - h1 * h2 + four (1.0f / 3.0f) * h1 * h1 * h1);
                            const Float4 level = (quickGainToDb (heard) + vu) + z * (c1 + z * (c2 + z * c3));
                            square = guess + kept * (z * (one + z * (four (0.5f) + z * (four (1.0f / 6.0f) + z * four (1.0f / 24.0f)))));
                            const float l0 = lane (level, 0), l1 = lane (level, 1);
                            lv = l0 > l1 ? l0 : l1;
                        }
                        else
                        {
                            const Float4 z = four (dz);
                            square = power + kept * quickDbToGain (toDb * z);
                            const Float4 h = larger (vPeak * magnitude (x) + vAvg * squareRoot (square), tiny);
                            const float h0 = lane (h, 0), h1 = lane (h, 1);
                            lv = quickGainToDb (h0 > h1 ? h0 : h1, -120.0f) + uScalar;
                        }
                        appliedScalar = uScalar;
                        const float tgt = lv > startDb ? targetInLoop<a> (lv, curve) : zeroTgt;
                        uScalar = b0.template step<mMode> (tgt);
                        g0[i] = uScalar;
                    }
                    const float endGain = quickDbToGain (appliedScalar);
                    const float g2 = endGain * endGain;
                    meanSq[0] = lane (square, 0) * g2; if (meanSq[0] < 1.0e-20f) meanSq[0] = 0.0f;
                    meanSq[1] = lane (square, 1) * g2; if (meanSq[1] < 1.0e-20f) meanSq[1] = 0.0f;
                    keep (0, b0); keep (1, b0);
                    dbToGain (g0, f0, n);
                    std::memcpy (g1, g0, (size_t) n * sizeof (float));
                    std::memcpy (f1, f0, (size_t) n * sizeof (float));
                    prevGain[0] = prevGain[1] = f0[n - 1];
                    updateOptoMemory (g0, g1, true);
                    return;
                }
                else if constexpr (numCh == 1)
                {
                    float sq = meanSq[0] / (gInit0 * gInit0);
                    float uScalar = uInit0, appliedScalar = uInit0;
                    const float peakW = 1.0f - blend, keepS = 1.0f - rms;
                    for (int i = 0; i < n; ++i)
                    {
                        const float xi = d0[i], ax = std::abs (xi);
                        const float pwr = rms * (xi * xi);
                        const float kpt = keepS * sq;
                        const float gs = pwr + kpt + 1.0e-30f;
                        const float dz = -0.23025850929940458f * (uScalar - appliedScalar);
                        const float az = std::abs (dz);
                        float lv;
                        if (az < 1.0e-7f)
                        {
                            sq = gs;
                            const float hd = juce::jmax (peakW * ax + blend * std::sqrt (gs), 1.0e-30f);
                            lv = quickGainToDb (hd, -120.0f) + uScalar;
                        }
                        else if (az < 0.02f)
                        {
                            const float rt = std::sqrt (gs);
                            const float hd = juce::jmax (peakW * ax + blend * rt, 1.0e-30f);
                            const float f = kpt / gs, bv = (blend * rt) / hd;
                            const float h1 = 0.5f * f * bv, f2 = f * f;
                            const float h2 = bv * (0.25f * f - 0.125f * f2);
                            const float h3 = bv * ((1.0f / 12.0f) * f - 0.125f * f2 + 0.0625f * f2 * f);
                            const float c1 = 8.685889638065035f * h1;
                            const float c2 = 8.685889638065035f * (h2 - 0.5f * h1 * h1);
                            const float c3 = 8.685889638065035f * (h3 - h1 * h2 + (1.0f / 3.0f) * h1 * h1 * h1);
                            lv = (quickGainToDb (hd, -120.0f) + uScalar) + dz * (c1 + dz * (c2 + dz * c3));
                            sq = gs + kpt * (dz * (1.0f + dz * (0.5f + dz * ((1.0f / 6.0f) + dz * (1.0f / 24.0f)))));
                        }
                        else
                        {
                            sq = pwr + kpt * quickExp (dz);
                            const float hd = juce::jmax (peakW * ax + blend * std::sqrt (sq), 1.0e-30f);
                            lv = quickGainToDb (hd, -120.0f) + uScalar;
                        }
                        appliedScalar = uScalar;
                        const float tgt = lv > startDb ? targetInLoop<a> (lv, curve) : zeroTgt;
                        uScalar = b0.template step<mMode> (tgt);
                        g0[i] = uScalar;
                    }
                    const float endGain = quickDbToGain (appliedScalar);
                    meanSq[0] = sq * (endGain * endGain);
                    if (meanSq[0] < 1.0e-20f) meanSq[0] = 0.0f;
                    keep (0, b0);
                    dbToGain (g0, f0, n);
                    prevGain[0] = f0[n - 1];
                    updateOptoMemory (g0, g0, true);
                    return;
                }
                else
                {
                    // Unlinked stereo RMS-blended feedback (both channels in Float4 lanes 0..1, zero stack stalls, single sqrt!)
                    for (int i = 0; i < n; ++i)
                    {
                        const Float4 x = pack2 (d0[i], d1[i]);
                        const Float4 power = vRms * (x * x);
                        const Float4 kept = keep1 * square;
                        const Float4 z = toNepers * (u - applied);
                        if (juce::jmax (std::abs (lane (z, 0)), std::abs (lane (z, 1))) < 0.02f)
                        {
                            const Float4 expZ = one + z * (one + z * (four (0.5f) + z * (four (1.0f / 6.0f) + z * four (1.0f / 24.0f))));
                            square = power + kept * expZ;
                        }
                        else
                        {
                            square = power + kept * quickDbToGain (toDb * z);
                        }
                        applied = u;
                        const Float4 lin = vPeak * magnitude (x) + vAvg * squareRoot (larger (square, tiny));
                        const Float4 own = lin * quickDbToGain (u);
                        const float o0 = lane (own, 0), o1 = lane (own, 1), mx = o0 > o1 ? o0 : o1;
                        const Float4 dbs = quickGainToDb (larger (pack2 (o0 + link * (mx - o0), o1 + link * (mx - o1)), tiny));
                        const float db0 = lane (dbs, 0), db1 = lane (dbs, 1);
                        const float out0 = b0.template step<mMode> (db0 > startDb ? targetInLoop<a> (db0, curve) : zeroTgt);
                        const float out1 = b1.template step<mMode> (db1 > startDb ? targetInLoop<a> (db1, curve) : zeroTgt);
                        g0[i] = out0; g1[i] = out1;
                        u = pack2 (out0, out1);
                    }
                    const Float4 endGain = quickDbToGain (applied);
                    const Float4 endM = square * (endGain * endGain);
                    meanSq[0] = lane (endM, 0); if (meanSq[0] < 1.0e-20f) meanSq[0] = 0.0f;
                    meanSq[1] = lane (endM, 1); if (meanSq[1] < 1.0e-20f) meanSq[1] = 0.0f;
                    keep (0, b0); keep (1, b1);
                    dbToGain (g0, f0, n);
                    dbToGain (g1, f1, n);
                    prevGain[0] = f0[n - 1]; prevGain[1] = f1[n - 1];
                    updateOptoMemory (g0, g1, false);
                    return;
                }
            }
        }

        // ---- 3) Fallback: touchy loops (or partially-linked stereo FET), exact step-by-step
        float m[2] = { meanSq[0], meanSq[1] }, factor[2] = { prevGain[0], prevGain[1] };
        float memory = optoMemory;
        for (int i = 0; i < n; ++i)
        {
            float lin[2] = { 0.0f, 0.0f }, maxLin = 0.0f;
            for (int c = 0; c < numCh; ++c)
            {
                const float x = detector[c][i] * factor[c];
                const float level = std::abs (x);
                if constexpr (useRms)
                {
                    m[c] += rms * (x * x - m[c]);
                    if (m[c] < 1.0e-20f) m[c] = 0.0f;
                    lin[c] = level + blend * (std::sqrt (m[c]) - level);
                }
                else
                {
                    lin[c] = level;
                }
                maxLin = maxLin > lin[c] ? maxLin : lin[c];
            }

            float outMax = 0.0f;
            for (int c = 0; c < numCh; ++c)
            {
                const float l = lin[c] + link * (maxLin - lin[c]);
                const float tgt = l > startLin
                                      ? limitRange (engineCurve (a, kneeOver (gainToDb (l, -120.0f) - curve.threshold, curve.knee), curve.slope), curve.range)
                                      : zeroTgt;
                const float out = b[c].template step<mMode> (tgt);
                gains[(size_t) c][(size_t) i] = out;
                factor[c] = out < 0.0f ? dbToGain (out) : 1.0f;
                factors[(size_t) c][(size_t) i] = factor[c];
                outMax = out < outMax ? out : outMax;
            }

            if constexpr (opto)
            {
                const float depth = -outMax;
                memory += (depth > 2.0f ? depth * optoCharge : 0.0f) - memory * optoDecay;
                memory = juce::jlimit (0.0f, 3.0f, memory);
            }
        }
        for (int c = 0; c < numCh; ++c)
        {
            keep (c, b[c]);
            if constexpr (useRms) meanSq[(size_t) c] = m[c];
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
