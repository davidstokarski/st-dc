#pragma once
#include "Compressor.h"
#include "Saturation.h"

namespace stdc
{

struct EngineSettings
{
    CompSettings comp;
    float inputDb = 0.0f, outputDb = 0.0f;
    bool autoGain = false;
    bool measured = false;       // Auto Gain goes by the loudness it measures, not by the curve
    float drive = 0.0f;          // 0..1
    int character = 0;
    float mix = 1.0f;            // 0..1
    float scHighPassHz = 20.0f;  // <= 20.5 = off
    bool externalSidechain = false;
    bool delta = false;          // output what the compressor takes away
    bool bypass = false;

    ST_EQUAL_IF_ALL_MEMBERS_ARE (EngineSettings)
};

/** What the measured Auto Gain has learned, kept with the session so that a render begins where playback was. */
struct LearnedGain
{
    st::dsp::LoudnessMatch::Learned match;
    st::dsp::LevelSpread levels;
    static constexpr int size = 9;             // numbers

    bool isEmpty() const noexcept { return match.seconds <= 0.0f; }
    juce::String toString() const;
    static LearnedGain fromString (const juce::String&);
};

/** ST DC's whole signal path, independent of AudioProcessor (offline testable):

      input gain -> [detector: main or side-chain input -> side-chain high-pass] -> Compressor gain (base rate)
      -> oversample -> engine colour + Drive -> downsample -> auto / make-up gain
      -> Mix with the (latency-aligned) dry signal -> measured Auto Gain -> output gain -> Delta -> bypass cross-fade

    Without the measured Auto Gain and Delta it is what it was up to 0.3.9, to the last bit.

    prepare()/setQuality() on the message thread; process() in chunks of <= maxBlock on the audio thread. */
class Engine
{
public:
    void prepare (double sampleRate, int maxBlockSize, int numChannels);
    void reset() noexcept;

    /** 0 = off, 1 = 2x, 2 = 4x. Re-prepares: message thread, processing suspended. */
    void setQuality (int index);
    int getQuality() const noexcept { return quality; }
    int getLatencySamples() const noexcept { return latency; }

    void setSettings (const EngineSettings&) noexcept;
    const EngineSettings& getSettings() const noexcept { return settings; }

    /** Processes `main` in place (n <= maxBlockSize). `sidechain` may be null or have 0 channels. */
    void process (juce::AudioBuffer<float>& main, const juce::AudioBuffer<float>* sidechain, int n) noexcept;

    /** Measured Auto Gain: what it knows (any thread), and a way to begin from it, with the next block. A render goes on learning,
        but what it learns isn't kept: every one begins from the same point. */
    LearnedGain getLearned() const noexcept;
    void setLearned (const LearnedGain&) noexcept;
    void setOffline (bool) noexcept;
    /** The host's reset (any thread): with the next block everything begins from silence and what is kept, so that a render is
        repeatable. Only when the gain is measured: otherwise a reset does nothing, as up to 0.3.9. */
    void startAgain() noexcept { fromSilence = true; }

    // Meters (any thread)
    std::atomic<float> grDb { 0.0f };          // deepest gain reduction of the last block
    std::atomic<float> detectorDb { -120.0f }; // detector (input) peak of the last block
    std::atomic<float> makeupDb { 0.0f };      // current make-up gain (auto)
    st::LevelHistory history;   // what the displays read (gain change <= 0 here)

    const Compressor& getCompressor() const noexcept { return comp; }

private:
    EngineSettings settings;
    Compressor comp;
    Saturator saturator;
    st::dsp::Oversampler oversampler;
    st::dsp::DelayLine dryDelay;
    st::dsp::BlockSectionPlan scPlan;
    std::array<st::dsp::Double2, 2> scS1 {}, scS2 {};   // 12 dB/oct x2 = 24 dB/oct side-chain high-pass (fused L1 tile)
    st::dsp::LinearSmoother inGain, outGain, makeup, mixAmount, bypassAmount;
    st::dsp::LinearSmoother matchGain { 1.0f }, deltaAmount;

    st::dsp::LoudnessMatch match;
    st::dsp::LevelSpread levels;               // what the detector hears while it is loud
    bool offline = false;
    std::atomic<bool> newStart { false };      // begin from what is kept
    std::atomic<bool> newlyGiven { false };    // ...which has come with setLearned(), for the settings as they are then
    std::atomic<bool> fromSilence { false };
    EngineSettings keptFor;                    // otherwise for these
    std::uint32_t heardSince = 0;              // the first frame of the history that belongs to it
    struct Guess { float reach = 0.0f; std::uint32_t at = 0; };
    Guess lastGuess;                           // how far the gain gets along its curve, and the frame that was worked out in
    using Numbers = std::array<std::atomic<float>, LearnedGain::size>;
    Numbers kept {}, given {};                 // the audio thread's own, and what setLearned() brings: neither overwrites the other

    st::dsp::DelayLine deltaDelay;             // past the oversampling
    bool deltaRuns = false;
    int deltaWarmUp = 0;                       // samples until that is full

    juce::AudioBuffer<float> dry, detector, taken;
    std::vector<float> inGainRamp;
    static constexpr double fadeMs = 20.0;
    double fs = 48000.0;
    int maxBlock = 64, channels = 2, quality = 0, latency = 0;
    float lastHpf = -1.0f, lastColour = 0.0f;
    bool prepared = false;

    // history frame accumulation
    int frameLength = 192, frameCount = 0;
    float frameIn = 0.0f, frameOut = 0.0f, frameGr = 0.0f, frameDet = -120.0f;

    void applySettings() noexcept;
    void updateSidechainFilter() noexcept;
    float finish (float* const* d, int numCh, int n, bool inGainMoves, float inGainNow, float grMean) noexcept;

    void beginFromLearned() noexcept;
    void keepLearned() noexcept;
    static void store (Numbers&, const LearnedGain&) noexcept;
    void follow (const EngineSettings& was, const EngineSettings& now) noexcept;
};

} // namespace stdc
