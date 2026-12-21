#include "Engine.h"

namespace stdc
{

void Engine::prepare (double sampleRate, int maxBlockSize, int numChannels)
{
    fs = sampleRate > 0.0 ? sampleRate : 48000.0;
    maxBlock = juce::jmax (1, maxBlockSize);
    channels = juce::jlimit (1, 2, numChannels);

    oversampler.prepare (fs, maxBlock, channels, 2);
    oversampler.setFactorIndex (quality);
    latency = oversampler.getLatencySamples (quality);

    int maxLatency = 0;
    for (int q = 0; q < 3; ++q) maxLatency = juce::jmax (maxLatency, oversampler.getLatencySamples (q));
    dryDelay.prepare (channels, maxLatency + 1);
    dryDelay.setDelay (latency);

    comp.prepare (fs, maxBlock);
    saturator.prepare (fs * (double) st::dsp::Oversampler::factorForIndex (quality), channels);
    scS1.fill (st::dsp::pair (0.0));
    scS2.fill (st::dsp::pair (0.0));
    lastHpf = -1.0f;

    dry.setSize (channels, maxBlock, false, true, true);
    inGainRamp.assign ((size_t) maxBlock, 1.0f);
    detector.setSize (channels, maxBlock, false, true, true);

    for (auto* s : { &inGain, &outGain, &makeup, &mixAmount, &bypassAmount })
        s->prepare (fs, 20.0);

    frameLength = juce::jmax (16, juce::roundToInt (fs * 0.004));
    history.setFrameRate (fs / frameLength);
    prepared = true;
    applySettings();
    reset();
}

void Engine::reset() noexcept
{
    comp.reset();
    saturator.reset();
    oversampler.reset();
    dryDelay.reset();
    scS1.fill (st::dsp::pair (0.0));
    scS2.fill (st::dsp::pair (0.0));
    inGain.setCurrentAndTarget (st::dsp::dbToGain (settings.inputDb));
    outGain.setCurrentAndTarget (st::dsp::dbToGain (settings.outputDb));
    mixAmount.setCurrentAndTarget (settings.mix);
    bypassAmount.setCurrentAndTarget (settings.bypass ? 1.0f : 0.0f);
    makeup.setCurrentAndTarget (st::dsp::dbToGain (makeupDb.load()));
    lastColour = 0.0f;
    frameCount = 0;
    frameIn = frameOut = frameGr = 0.0f;
    frameDet = -120.0f;
}

void Engine::setQuality (int index)
{
    quality = juce::jlimit (0, 2, index);
    if (! prepared) return;
    oversampler.setFactorIndex (quality);
    latency = oversampler.getLatencySamples (quality);
    dryDelay.setDelay (latency);
    saturator.prepare (fs * (double) st::dsp::Oversampler::factorForIndex (quality), channels);
    oversampler.reset();
    dryDelay.reset();
}

void Engine::updateSidechainFilter() noexcept
{
    const float hz = settings.scHighPassHz;
    if (std::abs (hz - lastHpf) < 0.01f) return;
    lastHpf = hz;
    const auto c = st::dsp::BiquadCoeffs::design (st::dsp::BiquadType::highPass, fs,
                                                  juce::jlimit (20.0, fs * 0.45, (double) hz), 0.7071);
    scPlan = st::dsp::BlockSectionPlan::fromBiquad (c.b0, c.b1, c.b2, c.a1, c.a2);
}

void Engine::setSettings (const EngineSettings& s) noexcept
{
    if (s == settings) return;   // called for every chunk: nothing below needs doing while nothing moves
    settings = s;
    applySettings();
}

void Engine::applySettings() noexcept
{
    const auto& s = settings;
    comp.setSettings (s.comp);
    inGain.setTarget (st::dsp::dbToGain (s.inputDb));
    outGain.setTarget (st::dsp::dbToGain (s.outputDb));
    mixAmount.setTarget (juce::jlimit (0.0f, 1.0f, s.mix));
    bypassAmount.setTarget (s.bypass ? 1.0f : 0.0f);

    float mk = 0.0f;
    if (s.autoGain)
        mk = Compressor::autoMakeupDb (s.comp) + Saturator::driveCompensationDb (s.drive);
    makeupDb.store (mk, std::memory_order_relaxed);
    makeup.setTarget (st::dsp::dbToGain (mk));
    updateSidechainFilter();
}

void Engine::process (juce::AudioBuffer<float>& main, const juce::AudioBuffer<float>* sidechain, int n) noexcept
{
    using namespace st::dsp;
    n = juce::jmin (n, maxBlock);
    const int numCh = juce::jmin (channels, main.getNumChannels());
    if (n <= 0 || numCh <= 0) return;

    // ---- input gain; keep raw input in `dry` when mix/bypass or latency needs it
    float* d[2] = { main.getWritePointer (0), numCh > 1 ? main.getWritePointer (1) : nullptr };
    const bool inGainMoves = inGain.isSmoothing();
    const float inGainNow = inGain.getCurrent();
    const bool anySmoothing = inGainMoves || makeup.isSmoothing() || mixAmount.isSmoothing()
                              || outGain.isSmoothing() || bypassAmount.isSmoothing();
    const bool needDry = anySmoothing || latency > 0 || mixAmount.getCurrent() < 1.0f || bypassAmount.getCurrent() > 0.0f;

    float inPeak = 0.0f;
    if (inGainMoves) inGain.fillRamp (inGainRamp.data(), n);
    for (int c = 0; c < numCh; ++c)
    {
        float* x = d[c];
        if (needDry)
        {
            float* dr = dry.getWritePointer (c);
            std::memcpy (dr, x, (size_t) n * sizeof (float));
            if (latency > 0) dryDelay.processChannel (c, dr, n);
        }
        if (inGainMoves)
        {
            const float* ramp = inGainRamp.data();
            Float4 vMax = four (0.0f);
            int i = 0;
            for (; i + 4 <= n; i += 4)
            {
                const Float4 vx = load4 (x + i) * load4 (ramp + i);
                store4 (x + i, vx);
                vMax = larger (vMax, magnitude (vx));
            }
            float pk = juce::jmax (juce::jmax (lane (vMax, 0), lane (vMax, 1)), juce::jmax (lane (vMax, 2), lane (vMax, 3)));
            for (; i < n; ++i) { x[i] *= ramp[i]; pk = juce::jmax (pk, std::abs (x[i])); }
            inPeak = juce::jmax (inPeak, pk);
        }
        else if (! juce::exactlyEqual (inGainNow, 1.0f))
        {
            const Float4 vg = four (inGainNow);
            Float4 vMax = four (0.0f);
            int i = 0;
            for (; i + 4 <= n; i += 4)
            {
                const Float4 vx = load4 (x + i) * vg;
                store4 (x + i, vx);
                vMax = larger (vMax, magnitude (vx));
            }
            float pk = juce::jmax (juce::jmax (lane (vMax, 0), lane (vMax, 1)), juce::jmax (lane (vMax, 2), lane (vMax, 3)));
            for (; i < n; ++i) { x[i] *= inGainNow; pk = juce::jmax (pk, std::abs (x[i])); }
            inPeak = juce::jmax (inPeak, pk);
        }
        else
        {
            inPeak = juce::jmax (inPeak, peakOf (x, n));
        }
    }
    if (needDry && latency > 0) dryDelay.advance (n);

    // ---- detector: main signal or the side-chain input, high-passed
    const bool ext = settings.externalSidechain && sidechain != nullptr && sidechain->getNumChannels() > 0
                     && sidechain->getNumSamples() >= n;
    const bool useHpf = settings.scHighPassHz > 20.5f;
    const float* detPtrs[2];
    if (! ext && ! useHpf)
    {
        detPtrs[0] = d[0];
        detPtrs[1] = d[1];
    }
    else if (useHpf)
    {
        const float* src0 = ext ? sidechain->getReadPointer (0) : d[0];
        const float* src1 = numCh > 1 ? (ext ? sidechain->getReadPointer (juce::jmin (1, sidechain->getNumChannels() - 1)) : d[1]) : nullptr;
        float* dst0 = detector.getWritePointer (0);
        float* dst1 = numCh > 1 ? detector.getWritePointer (1) : nullptr;
        if (numCh > 1)
        {
            alignas (16) Double2 tile[64];
            int start = 0;
            for (; start < n; start += 64)
            {
                const int len = juce::jmin (64, n - start);
                int i = 0;
                for (; i + 4 <= len; i += 4)
                {
                    Double2 l01, l23, r01, r23;
                    widen (load4 (src0 + start + i), l01, l23);
                    widen (load4 (src1 + start + i), r01, r23);
                    tile[i]     = zipLow  (l01, r01);
                    tile[i + 1] = zipHigh (l01, r01);
                    tile[i + 2] = zipLow  (l23, r23);
                    tile[i + 3] = zipHigh (l23, r23);
                }
                for (; i < len; ++i) tile[i] = pair ((double) src0[start + i], (double) src1[start + i]);
                scPlan.processDouble2 (scS1[0], scS2[0], tile, len);
                for (int j = 0; j < len; ++j) tile[j] = roundToFloat (tile[j]);
                scPlan.processDouble2 (scS1[1], scS2[1], tile, len);
                i = 0;
                for (; i + 4 <= len; i += 4)
                {
                    store4 (dst0 + start + i, narrow (zipLow  (tile[i], tile[i + 1]), zipLow  (tile[i + 2], tile[i + 3])));
                    store4 (dst1 + start + i, narrow (zipHigh (tile[i], tile[i + 1]), zipHigh (tile[i + 2], tile[i + 3])));
                }
                for (; i < len; ++i)
                {
                    dst0[start + i] = (float) first  (tile[i]);
                    dst1[start + i] = (float) second (tile[i]);
                }
            }
            for (int k = 0; k < 2; ++k)
            {
                scS1[(size_t) k] = pair (flushDenormal (first (scS1[(size_t) k])), flushDenormal (second (scS1[(size_t) k])));
                scS2[(size_t) k] = pair (flushDenormal (first (scS2[(size_t) k])), flushDenormal (second (scS2[(size_t) k])));
            }
        }
        else
        {
            std::memcpy (dst0, src0, (size_t) n * sizeof (float));
            double s1a = first (scS1[0]), s2a = first (scS2[0]);
            double s1b = first (scS1[1]), s2b = first (scS2[1]);
            scPlan.processMono (s1a, s2a, dst0, n);
            scPlan.processMono (s1b, s2b, dst0, n);
            scS1[0] = pair (s1a, 0.0); scS2[0] = pair (s2a, 0.0);
            scS1[1] = pair (s1b, 0.0); scS2[1] = pair (s2b, 0.0);
        }
        detPtrs[0] = dst0;
        detPtrs[1] = dst1;
    }
    else
    {
        detPtrs[0] = sidechain->getReadPointer (0);
        detPtrs[1] = numCh > 1 ? sidechain->getReadPointer (juce::jmin (1, sidechain->getNumChannels() - 1)) : nullptr;
    }

    // ---- gain computer + ballistics (base rate), applied before the colour stage
    comp.computeGain (detPtrs, numCh, n);
    float grMin = 0.0f, grSum = 0.0f;
    if (numCh == 2 && comp.wasLinkedMono())
    {
        float* x0 = d[0];
        float* x1 = d[1];
        const float* g = comp.getGainDb (0);
        const float* f = comp.getGain (0);
        Float4 vMin = four (0.0f), vSum = four (0.0f);
        int i = 0;
        for (; i + 4 <= n; i += 4)
        {
            const Float4 vf = load4 (f + i);
            store4 (x0 + i, load4 (x0 + i) * vf);
            store4 (x1 + i, load4 (x1 + i) * vf);
            const Float4 vg = load4 (g + i);
            vMin = smaller (vMin, vg);
            vSum += vg;
        }
        grMin = juce::jmin (juce::jmin (lane (vMin, 0), lane (vMin, 1)), juce::jmin (lane (vMin, 2), lane (vMin, 3)));
        grSum = lane (vSum, 0) + lane (vSum, 1) + lane (vSum, 2) + lane (vSum, 3);
        for (; i < n; ++i)
        {
            x0[i] *= f[i]; x1[i] *= f[i];
            grMin = g[i] < grMin ? g[i] : grMin;
            grSum += g[i];
        }
        grSum *= 2.0f;
    }
    else
    {
        for (int c = 0; c < numCh; ++c)
        {
            float* x = d[c];
            const float* g = comp.getGainDb (c);
            const float* f = comp.getGain (c);
            Float4 vMin = four (grMin), vSum = four (0.0f);
            int i = 0;
            for (; i + 4 <= n; i += 4)
            {
                store4 (x + i, load4 (x + i) * load4 (f + i));
                const Float4 vg = load4 (g + i);
                vMin = smaller (vMin, vg);
                vSum += vg;
            }
            grMin = juce::jmin (juce::jmin (lane (vMin, 0), lane (vMin, 1)), juce::jmin (lane (vMin, 2), lane (vMin, 3)));
            grSum += lane (vSum, 0) + lane (vSum, 1) + lane (vSum, 2) + lane (vSum, 3);
            for (; i < n; ++i)
            {
                x[i] *= f[i];
                grMin = g[i] < grMin ? g[i] : grMin;
                grSum += g[i];
            }
        }
    }
    const float grMean = grSum / (float) (n * numCh);

    // ---- oversampled colour: engine harmonics + drive (bypass oversampler completely at 1x)
    {
        const auto algo = settings.comp.algorithm;
        const float colour = Compressor::colourAmount (algo, grMean);
        const bool asym = algo == Algorithm::fet || algo == Algorithm::fetAll || algo == Algorithm::opto || algo == Algorithm::variMu;
        if (quality == 0)
        {
            saturator.process (d, numCh, n, settings.drive, settings.character, lastColour, colour, asym);
        }
        else
        {
            juce::dsp::AudioBlock<float> block (d, (size_t) numCh, (size_t) n);
            auto up = oversampler.processUp (block);
            float* upPtrs[2] = { up.getChannelPointer (0), numCh > 1 ? up.getChannelPointer (1) : nullptr };
            saturator.process (upPtrs, numCh, (int) up.getNumSamples(), settings.drive, settings.character, lastColour, colour, asym);
            oversampler.processDown (block);
        }
        lastColour = colour;
    }

    // ---- make-up, mix, output, bypass (fused with outPeak)
    float outPeak = 0.0f;
    {
        const float* raw[2] = { dry.getReadPointer (0), numCh > 1 ? dry.getReadPointer (1) : nullptr };
        if (anySmoothing)
        {
            auto finish = [] (float wet, float untouched, float ig, float mx, float og, float bp)
            {
                const float in = untouched * ig;
                const float y = (in + mx * (wet - in)) * og;
                return y + bp * (untouched - y);
            };
            if (! inGainMoves) std::fill_n (inGainRamp.begin(), n, inGainNow);
            for (int i = 0; i < n; ++i)
            {
                const float mk = makeup.getNext(), mx = mixAmount.getNext(), og = outGain.getNext(), bp = bypassAmount.getNext();
                for (int c = 0; c < numCh; ++c) d[c][i] = finish (d[c][i] * mk, raw[c][i], inGainRamp[(size_t) i], mx, og, bp);
            }
            for (int c = 0; c < numCh; ++c) outPeak = juce::jmax (outPeak, peakOf (d[c], n));
        }
        else
        {
            const float ig = inGainNow, mk = makeup.getCurrent(), mx = mixAmount.getCurrent(), og = outGain.getCurrent(), bp = bypassAmount.getCurrent();
            const float wetG = (1.0f - bp) * og * mx * mk;
            const float dryG = (1.0f - bp) * og * (1.0f - mx) * ig + bp;
            if (dryG == 0.0f)
            {
                if (juce::exactlyEqual (wetG, 1.0f))
                {
                    for (int c = 0; c < numCh; ++c) outPeak = juce::jmax (outPeak, peakOf (d[c], n));
                }
                else
                {
                    const Float4 vW = four (wetG);
                    for (int c = 0; c < numCh; ++c)
                    {
                        float* x = d[c];
                        Float4 vMax = four (0.0f);
                        int i = 0;
                        for (; i + 4 <= n; i += 4)
                        {
                            const Float4 vx = load4 (x + i) * vW;
                            store4 (x + i, vx);
                            vMax = larger (vMax, magnitude (vx));
                        }
                        float pk = juce::jmax (juce::jmax (lane (vMax, 0), lane (vMax, 1)), juce::jmax (lane (vMax, 2), lane (vMax, 3)));
                        for (; i < n; ++i) { x[i] *= wetG; pk = juce::jmax (pk, std::abs (x[i])); }
                        outPeak = juce::jmax (outPeak, pk);
                    }
                }
            }
            else
            {
                const Float4 vW = four (wetG), vD = four (dryG);
                for (int c = 0; c < numCh; ++c)
                {
                    float* x = d[c];
                    const float* r = raw[c];
                    Float4 vMax = four (0.0f);
                    int i = 0;
                    for (; i + 4 <= n; i += 4)
                    {
                        const Float4 vx = vW * load4 (x + i) + vD * load4 (r + i);
                        store4 (x + i, vx);
                        vMax = larger (vMax, magnitude (vx));
                    }
                    float pk = juce::jmax (juce::jmax (lane (vMax, 0), lane (vMax, 1)), juce::jmax (lane (vMax, 2), lane (vMax, 3)));
                    for (; i < n; ++i) { x[i] = wetG * x[i] + dryG * r[i]; pk = juce::jmax (pk, std::abs (x[i])); }
                    outPeak = juce::jmax (outPeak, pk);
                }
            }
        }
    }

    // ---- meters + history
    grDb.store (grMin, std::memory_order_relaxed);
    detectorDb.store (comp.getDetectorDb(), std::memory_order_relaxed);
    frameIn = juce::jmax (frameIn, inPeak);
    frameOut = juce::jmax (frameOut, outPeak);
    frameGr = juce::jmin (frameGr, grMin);
    frameDet = juce::jmax (frameDet, comp.getDetectorDb());
    frameCount += n;
    while (frameCount >= frameLength)
    {
        frameCount -= frameLength;
        history.push ({ st::dsp::gainToDb (frameIn, -120.0f), st::dsp::gainToDb (frameOut, -120.0f), frameGr, frameDet });
        frameIn = frameOut = frameGr = 0.0f;
        frameDet = -120.0f;
    }
}

} // namespace stdc
