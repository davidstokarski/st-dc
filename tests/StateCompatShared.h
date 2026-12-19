// What fixtures/capture/capture.cpp (built with the released source) and StateCompat.cpp (the current code) both do: make the
// sessions and play the reference sound. Changing anything here makes the references in fixtures/ useless.
// Uses only what 0.1.0 already had.
#pragma once
#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace compat
{
using namespace stdc;

//==============================================================================
// Sessions

inline void set (StDcProcessor& p, const juce::String& id, float plain)
{
    auto& q = p.param (id);
    q.setValueNotifyingHost (q.convertTo0to1 (plain));
}
using Values = std::vector<std::pair<juce::String, float>>;
inline void set (StDcProcessor& p, const Values& values) { for (auto& [id, v] : values) set (p, id, v); }

/** One step the user can undo. */
inline void edit (StDcProcessor& p, const juce::String& id, float plain)
{
    p.undoManager.beginNewTransaction();
    set (p, id, plain);
    p.apvts.copyState();   // the undo manager hears of it now, not with the next timer
}

/** A click on a drum part: one step too. */
inline void pick (StDcProcessor& p, Role role)
{
    p.selectRole ((int) role);
    p.apvts.copyState();
}

/** The window the way a user leaves it: its size, and the footer's Range and Time. Those two are native menus, which nothing here
    can click: they are put where the editor keeps them, then the editor opens with them and writes them itself. */
inline void window (StDcProcessor& p, float scale, float rangeDb, float seconds)
{
    p.uiState.setProperty ("displayRange", rangeDb, nullptr);
    p.uiState.setProperty ("displaySeconds", seconds, nullptr);
    std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
    ed->setSize (juce::roundToInt ((float) StDcEditor::designWidth * scale), juce::roundToInt ((float) StDcEditor::designHeight * scale));
}

inline int presetIndex (StDcProcessor& p, const juce::String& name)
{
    const auto& list = p.presets.getPresets();
    for (size_t i = 0; i < list.size(); ++i) if (list[i].name == name) return (int) i;
    return -1;
}

struct Session
{
    juce::String name;
    std::function<void (StDcProcessor&)> make;
    bool savesPreset = false;   // writes to the user's preset folder: only the capture tool makes it, in a spare home
};

/** Worth hearing, and nothing at its default but the external side chain and Bypass. */
inline Values audible()
{
    return { { ids::role, 2.0f }, { ids::engine, 2.0f }, { ids::inputGain, 2.35f }, { ids::threshold, -27.41f }, { ids::ratio, 5.37f }, { ids::knee, 4.21f },
             { ids::range, 17.3f }, { ids::attack, 2.345f }, { ids::release, 87.65f }, { ids::autoRelease, 1.0f }, { ids::scHighPass, 73.21f }, { ids::stereoLink, 62.5f },
             { ids::drive, 34.56f }, { ids::character, 1.0f }, { ids::mix, 81.3f }, { ids::outputGain, -1.86f }, { ids::autoGain, 1.0f }, { ids::quality, 1.0f } };
}

constexpr const char* kPartNames[] = { "bus", "kick", "snare", "tom", "cymbals", "room", "verb" };   // in the order of Role

inline const std::vector<Session>& sessions()
{
    static const std::vector<Session> all = []
    {
        std::vector<Session> v;
        auto add = [&v] (const juce::String& name, std::function<void (StDcProcessor&)> f) { v.push_back ({ name, std::move (f) }); };
        auto values = [&add] (const juce::String& name, const Values& x) { add (name, [x] (StDcProcessor& p) { set (p, x); }); };

        add ("default", [] (StDcProcessor&) {});
        add ("dense", [] (StDcProcessor& p)   // nothing at its default, the window's settings neither
        {
            set (p, { { ids::role, 4.0f }, { ids::engine, 6.0f }, { ids::inputGain, 5.25f }, { ids::threshold, -33.37f }, { ids::ratio, 7.77f }, { ids::knee, 11.11f },
                      { ids::range, 31.4f }, { ids::attack, 41.234f }, { ids::release, 432.1f }, { ids::autoRelease, 1.0f }, { ids::scHighPass, 133.7f },
                      { ids::stereoLink, 37.5f }, { ids::scExternal, 1.0f }, { ids::drive, 44.44f }, { ids::character, 2.0f }, { ids::mix, 66.6f },
                      { ids::outputGain, -4.56f }, { ids::autoGain, 1.0f }, { ids::quality, 2.0f }, { ids::bypass, 1.0f } });
            window (p, 1.25f, 72.0f, 16.0f);
        });
        values ("dense_audible", audible());

        // every parameter at the same point of its range: 0 and 100 are the extremes
        for (int percent : { 0, 10, 25, 50, 75, 90, 100 })
            add ("sweep" + juce::String (percent).paddedLeft ('0', 3), [percent] (StDcProcessor& p)
            {
                for (auto* q : p.getParameters()) q->setValueNotifyingHost ((float) percent * 0.01f);
            });

        // a click on each drum part, then small changes; a part that only switched the engine (automation, "keep current settings")
        for (int r = 0; r < kNumRoles; ++r)
            add (juce::String ("part_") + kPartNames[r], [r] (StDcProcessor& p) { pick (p, (Role) r); });
        add ("part_edited", [] (StDcProcessor& p)
        {
            pick (p, Role::kick);
            set (p, { { ids::threshold, -28.28f }, { ids::attack, 3.14f }, { ids::mix, 70.0f }, { ids::outputGain, 1.5f } });
        });
        add ("part_kept_settings", [] (StDcProcessor& p) { set (p, audible()); set (p, ids::engine, 0.0f); set (p, ids::role, 6.0f); });

        // every engine chosen by hand, on parts that have another one
        for (int e = 1; e <= kNumAlgorithms; ++e)
            values ("engine" + juce::String (e), { { ids::role, (float) (e % kNumRoles) }, { ids::engine, (float) e }, { ids::threshold, -25.0f - (float) e }, { ids::ratio, 2.0f + (float) (e * e) },
                                                   { ids::attack, 0.1f * (float) (e * e * e) }, { ids::release, 40.0f * (float) e }, { ids::autoRelease, (float) (e & 1) },
                                                   { ids::knee, 3.3f * (float) (e - 1) }, { ids::range, 48.0f - 5.0f * (float) e }, { ids::stereoLink, 20.0f * (float) (e - 1) } });

        // every character at every oversampling
        for (int k = 0; k < 9; ++k)
            values ("colour" + juce::String (k), { { ids::threshold, -24.0f }, { ids::role, (float) (k % kNumRoles) }, { ids::character, (float) (k % 3) }, { ids::quality, (float) (k / 3) },
                                                   { ids::drive, 20.0f + 10.0f * (float) k }, { ids::mix, 100.0f - 7.0f * (float) (k % 4) }, { ids::autoGain, (float) (k & 1) } });

        values ("external", { { ids::threshold, -31.0f }, { ids::ratio, 8.0f }, { ids::scExternal, 1.0f }, { ids::scHighPass, 210.0f }, { ids::stereoLink, 45.0f }, { ids::role, 6.0f } });
        values ("levels",   { { ids::inputGain, 9.5f }, { ids::outputGain, -7.25f }, { ids::threshold, -12.0f }, { ids::ratio, 100.0f }, { ids::knee, 0.0f }, { ids::range, 48.0f } });
        values ("bypass",   { { ids::threshold, -27.5f }, { ids::inputGain, -3.0f }, { ids::drive, 50.0f }, { ids::bypass, 1.0f }, { ids::quality, 2.0f } });

        // presets: from the factory, changed, saved by the user
        add ("preset_factory", [] (StDcProcessor& p) { p.presets.loadPreset (presetIndex (p, "Room Crush")); });
        add ("preset_edited", [] (StDcProcessor& p)
        {
            p.presets.loadPreset (presetIndex (p, "Verb Ducker (Side-Chain)"));
            set (p, ids::release, 333.3f);
        });
        add ("preset_saved", [] (StDcProcessor& p) { set (p, audible()); p.presets.saveUserPreset ("My Drums"); });
        v.back().savesPreset = true;

        // A / B: only the active side is in a session
        auto twoSides = [] (StDcProcessor& p)
        {
            pick (p, Role::kick);   // A
            set (p, { { ids::threshold, -16.0f }, { ids::outputGain, -1.0f } });
            p.ab.select (1);
            pick (p, Role::room);   // B
            set (p, { { ids::threshold, -36.0f }, { ids::engine, 5.0f }, { ids::mix, 55.0f }, { ids::quality, 2.0f } });
        };
        add ("ab_on_b", twoSides);
        add ("ab_on_a", [twoSides] (StDcProcessor& p) { twoSides (p); p.ab.select (0); });
        add ("ab_copied", [twoSides] (StDcProcessor& p) { twoSides (p); p.ab.copyActiveToOther(); p.ab.toggle(); set (p, ids::knee, 1.5f); });

        // undo and redo: the session holds where the user stopped
        add ("undone", [] (StDcProcessor& p)
        {
            edit (p, ids::threshold, -15.0f);
            edit (p, ids::ratio, 9.0f);
            edit (p, ids::threshold, -29.0f);
            edit (p, ids::autoGain, 1.0f);
            edit (p, ids::attack, 0.33f);
            for (int i = 0; i < 3; ++i) p.undoManager.undo();
            p.undoManager.redo();
        });
        add ("undone_part", [] (StDcProcessor& p)
        {
            pick (p, Role::snare);
            edit (p, ids::threshold, -33.0f);
            pick (p, Role::cymbals);
            pick (p, Role::verb);
            p.undoManager.undo();
            p.undoManager.undo();   // back to the snare with its own threshold
        });

        // the window
        add ("window_small", [] (StDcProcessor& p) { pick (p, Role::tom); window (p, 0.75f, 24.0f, 2.0f); });
        add ("window_large", [] (StDcProcessor& p) { pick (p, Role::bus); window (p, 1.5f, 72.0f, 8.0f); });
        add ("window_opened", [] (StDcProcessor& p) { set (p, ids::threshold, -20.2f); window (p, 1.0f, 48.0f, 4.0f); });
        return v;
    }();
    return all;
}

//==============================================================================
// Sound

struct RenderSpec
{
    const char* name;
    const char* state;
    double rate;
    int block, channels;
    int sidechain;        // channels on the side-chain input, 0 = not connected
    bool silentKey;       // the side chain is connected, but silent (what a host gives an AU without a key)
    bool automation;      // parameters move while it plays
};

inline const std::vector<RenderSpec>& renderSpecs()
{
    static const std::vector<RenderSpec> specs = []
    {
        std::vector<RenderSpec> v
        {
            { "default",           "default",       48000.0, 512, 2, 0, false, false },
            { "dense",             "dense",         48000.0, 512, 2, 2, false, false },   // bypassed
            { "dense_audible",     "dense_audible", 48000.0, 512, 2, 0, false, false },
            { "dense_44k_333",     "dense_audible", 44100.0, 333, 2, 0, false, false },
            { "dense_96k_1024",    "dense_audible", 96000.0, 1024, 2, 0, false, false },
            { "dense_mono",        "dense_audible", 48000.0, 512, 1, 0, false, false },
            { "automation",        "dense_audible", 48000.0, 512, 2, 0, false, true },
            { "external",          "external",      48000.0, 512, 2, 2, false, false },
            { "external_mono_key", "external",      48000.0, 512, 2, 1, false, false },
            { "external_no_key",   "external",      48000.0, 512, 2, 0, false, false },   // on, nothing connected
            { "external_silent",   "external",      48000.0, 512, 2, 2, true, false },
        };
        for (auto* s : { "part_bus", "part_kick", "part_snare", "part_tom", "part_cymbals", "part_room", "part_verb", "part_edited", "part_kept_settings",
                         "engine1", "engine2", "engine3", "engine4", "engine5", "engine6",
                         "colour0", "colour1", "colour2", "colour3", "colour4", "colour5", "colour6", "colour7", "colour8",
                         "levels", "bypass", "sweep025", "preset_factory", "ab_on_b", "ab_on_a" })
            v.push_back ({ s, s, 48000.0, 512, 2, 0, false, false });
        return v;
    }();
    return specs;
}

constexpr int kRenderBlocks = 64;

/** The pieces kept as samples: the hits at the start, in the middle, a quiet stretch and the last one. */
constexpr int kKeptBlocks[] = { 1, 24, 45, 63 };
constexpr int kKeptSamples = 64;

/** A drum loop made of nothing but sums and products: kick (falling sine), snare (noise over a tone) and hat (short noise) in turn,
    one hit every 5000 samples, each bar louder than the one before, left louder than right. The side chain has hits of its own. */
struct Drums
{
    juce::Random random { 7 };
    int n = 0;
    float body = 0.0f, noise = 0.0f, key = 0.0f, cosine = 1.0f, sine = 0.0f, step = 0.0f, bodyDecay = 1.0f, noiseDecay = 1.0f;

    void fill (juce::AudioBuffer<float>& buf, int mainChannels, bool silentKey)
    {
        for (int i = 0; i < buf.getNumSamples(); ++i, ++n)
        {
            if (n % 5000 == 0)
            {
                const int hit = n / 5000, part = hit % 3;
                const float level = 0.45f + 0.15f * (float) (hit / 3 % 4);
                body = level * (part == 0 ? 1.0f : part == 1 ? 0.4f : 0.0f);
                noise = level * (part == 0 ? 0.1f : part == 1 ? 0.8f : 0.5f);
                step = part == 0 ? 0.03f : 0.025f;
                bodyDecay = part == 0 ? 0.9993f : 0.998f;
                noiseDecay = part == 0 ? 0.97f : part == 1 ? 0.9988f : 0.996f;
                cosine = 1.0f;
                sine = 0.0f;
            }
            if (n % 7000 == 1500) key = 0.9f;
            cosine -= step * sine;   // a sine without a library call
            sine += step * cosine;
            step = 0.006f + (step - 0.006f) * 0.9985f;
            body *= bodyDecay;
            noise *= noiseDecay;
            key *= 0.9990f;
            const float centre = body * sine;
            for (int c = 0; c < buf.getNumChannels(); ++c)
            {
                const float r = 2.0f * random.nextFloat() - 1.0f;
                buf.setSample (c, i, c >= mainChannels ? (silentKey ? 0.0f : (c == mainChannels ? 1.0f : 0.5f) * key * r)
                                                       : (c == 0 ? 1.0f : 0.6f) * (centre + (noise + 0.002f) * r));
            }
        }
    }
};

/** Automation before block `b`: calls set (parameter ID, normalised value). Nothing here makes the plug-in re-prepare. */
template <typename Set>
void automate (int b, Set&& set)
{
    const float t = (float) b / (float) kRenderBlocks;
    set ("threshold", 0.7f - 0.5f * t);
    set ("mix", 1.0f - 0.5f * t);
    set ("output_gain", 0.5f - 0.05f * (float) (b % 3));
    if (b % 5 == 0) set ("attack", (float) (b / 5 % 4) / 3.0f);
    if (b % 6 == 3) set ("release", (float) (b / 6 % 4) / 3.0f);
    if (b % 7 == 2) { set ("ratio", t); set ("knee", 1.0f - t); }
    if (b % 8 == 0) set ("role", (float) (b / 8 % 7) / 6.0f);
    if (b % 10 == 4) set ("character", (float) (b / 10 % 3) / 2.0f);
    if (b % 10 == 9) set ("drive", t);
    if (b % 12 == 6) set ("sc_hpf", t);
    if (b % 12 == 11) set ("range", 1.0f - 0.8f * t);
    if (b == 2) set ("engine", 0.0f);
    if (b == 12) set ("auto_release", 0.0f);
    if (b == 20) set ("auto_release", 1.0f);
    if (b == 24) set ("auto_gain", 0.0f);
    if (b == 32) set ("auto_gain", 1.0f);
    if (b == 36) set ("stereo_link", 0.0f);
    if (b == 40) set ("stereo_link", 1.0f);
    if (b == 46) set ("bypass", 1.0f);
    if (b == 50) set ("bypass", 0.0f);
    if (b == 56) set ("engine", 4.0f / 6.0f);
    if (b == 58) set ("input_gain", 0.6f);
}

inline juce::uint32 fnv (const void* data, size_t size, juce::uint32 h = 2166136261u)
{
    const auto* bytes = static_cast<const juce::uint8*> (data);
    for (size_t i = 0; i < size; ++i) h = (h ^ bytes[i]) * 16777619u;
    return h;
}

struct Rendered
{
    std::vector<juce::uint32> hashes;   // one per block: FNV-1a of the raw floats, left then right
    std::vector<float> kept;            // kKeptSamples of each kept block, left then right
    float peak = 0.0f;

    void add (const juce::AudioBuffer<float>& b, int index, int channels)
    {
        juce::uint32 h = 2166136261u;
        for (int c = 0; c < channels; ++c)
        {
            h = fnv (b.getReadPointer (c), (size_t) b.getNumSamples() * sizeof (float), h);
            peak = juce::jmax (peak, b.getMagnitude (c, 0, b.getNumSamples()));
        }
        hashes.push_back (h);
        for (int k : kKeptBlocks)
            if (k == index)
                for (int c = 0; c < channels; ++c) kept.insert (kept.end(), b.getReadPointer (c), b.getReadPointer (c) + kKeptSamples);
    }
};

/** Plays the blocks. `process` gets a buffer with the main channels first, then the side chain. */
template <typename Process, typename Set>
Rendered play (const RenderSpec& spec, Process&& process, Set&& set)
{
    juce::AudioBuffer<float> buf (spec.channels + spec.sidechain, spec.block);
    Drums drums;
    Rendered out;
    for (int b = 0; b < kRenderBlocks; ++b)
    {
        if (spec.automation) automate (b, set);
        drums.fill (buf, spec.channels, spec.silentKey);
        process (buf, b);
        out.add (buf, b, spec.channels);
    }
    return out;
}

/** Switches the channels on the way a host does, then prepares. False if the plug-in doesn't take them. */
inline bool prepare (StDcProcessor& p, double rate = 48000.0, int block = 512, int channels = 2, int sidechain = 0)
{
    const auto channelSet = [] (int n) { return n == 0 ? juce::AudioChannelSet::disabled() : juce::AudioChannelSet::canonicalChannelSet (n); };
    juce::AudioProcessor::BusesLayout layout;
    layout.inputBuses.add (channelSet (channels));
    layout.inputBuses.add (channelSet (sidechain));
    layout.outputBuses.add (channelSet (channels));
    const bool ok = p.setBusesLayout (layout) && p.getTotalNumInputChannels() == channels + sidechain;
    p.setRateAndBufferSizeDetails (rate, block);
    p.prepareToPlay (rate, block);
    return ok;
}

/** Loads a session into a running, new instance, starts playback again and plays the reference signal.
    `pump` (seconds) runs the message loop. */
template <typename Pump>
Rendered render (const RenderSpec& spec, const juce::MemoryBlock& state, bool editorOpen, int& latency, Pump&& pump)
{
    StDcProcessor p;
    juce::AudioBuffer<float> buf (spec.channels + spec.sidechain, spec.block);
    juce::MidiBuffer midi;
    auto silence = [&] (int blocks) { for (int i = 0; i < blocks; ++i) { buf.clear(); p.processBlock (buf, midi); } };
    prepare (p, spec.rate, spec.block, spec.channels, spec.sidechain);
    silence (2);
    p.setStateInformation (state.getData(), (int) state.getSize());
    silence (2);
    pump (0.03);
    silence (2);
    std::unique_ptr<juce::AudioProcessorEditor> ed (editorOpen ? p.createEditor() : nullptr);
    p.releaseResources();
    p.prepareToPlay (spec.rate, spec.block);
    auto out = play (spec, [&] (juce::AudioBuffer<float>& b, int index)
                     {
                         p.processBlock (b, midi);
                         if (editorOpen && index % 16 == 0) pump (0.005);
                     },
                     [&p] (const char* id, float v) { p.param (id).setValueNotifyingHost (v); });
    latency = p.getLatencySamples();
    return out;
}

/** The parameters of a saved state as the file has them (the whole <STATE>), to compare two saves to the last digit. */
inline juce::String stateXml (const juce::MemoryBlock& mb)
{
    const auto xml = juce::AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
    auto* s = xml != nullptr ? xml->getChildByName ("STATE") : nullptr;
    return s != nullptr ? s->toString (juce::XmlElement::TextFormat().singleLine().withoutHeader()) : juce::String();
}

} // namespace compat
