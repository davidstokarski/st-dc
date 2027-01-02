// The measured Auto Gain, Delta and the release below 5 ms: what they do to the sound, and what sessions, presets and a new
// instance make of them.
//   StDcPluginTests --listening
//   StDcPluginTests --auto-gain     how exact the measured Auto Gain is, on music-like signals
#include "PluginProcessor.h"
#include "TestSignals.h"
#include <st_shell/testing/st_test_app.h>

using namespace stdc;

int runListeningTests (int& numChecks);
void printAutoGain();

namespace
{
int checks = 0, failures = 0;
void check (bool ok, const juce::String& what)
{
    ++checks;
    if (! ok) { ++failures; std::cout << "FAIL: " << what << "\n"; }
}

using Stereo = signals::Stereo;
const char* name (Algorithm a) { return getAlgorithmInfo ((int) a).name; }

/** Runs an engine over a signal; `before` and `after`: called around each block with its first sample. */
Stereo run (Engine& e, const Stereo& in, const std::function<void (int)>& before = {}, const std::function<void (int, int)>& after = {})
{
    Stereo out = in;
    const int total = (int) in[0].size();
    for (int at = 0; at < total; at += 64)
    {
        const int n = juce::jmin (64, total - at);
        if (before) before (at);
        float* p[2] = { out[0].data() + at, out[1].data() + at };
        juce::AudioBuffer<float> main (p, 2, n);
        e.process (main, nullptr, n);
        if (after) after (at, n);
    }
    return out;
}

Stereo noise (int samples, float level = 0.4f)
{
    juce::Random r (3);
    Stereo s;
    for (auto& c : s) for (int i = 0; i < samples; ++i) c.push_back (level * (r.nextFloat() * 2.0f - 1.0f) * (i % 9600 < 4800 ? 1.0f : 0.1f));
    return s;
}

Stereo sine (int samples, float level, double hz, double fs = 48000.0)
{
    Stereo s;
    for (auto& c : s) for (int i = 0; i < samples; ++i) c.push_back (level * (float) std::sin (juce::MathConstants<double>::twoPi * hz * i / fs));
    return s;
}

/** Largest difference of a to b delayed by `late`, from `from` on. */
float worst (const Stereo& a, const Stereo& b, int late, int from)
{
    float w = 0.0f;
    for (size_t c = 0; c < 2; ++c)
        for (int i = juce::jmax (from, late); i < (int) a[c].size(); ++i) w = juce::jmax (w, std::abs (a[c][(size_t) i] - b[c][(size_t) (i - late)]));
    return w;
}

/** The highest second difference: a jump stands out of a low sine. */
float roughest (const Stereo& a, int from)
{
    float w = 0.0f;
    for (int i = juce::jmax (2, from); i < (int) a[0].size(); ++i) w = juce::jmax (w, std::abs (a[0][(size_t) i] - 2.0f * a[0][(size_t) i - 1] + a[0][(size_t) i - 2]));
    return w;
}

CompSettings comp (Algorithm a, float threshold = -24.0f, float ratio = 4.0f, float attack = 5.0f)
{
    CompSettings c;
    c.algorithm = a;
    c.thresholdDb = threshold;
    c.ratio = ratio;
    c.rangeDb = 48.0f;
    c.attackMs = attack;
    c.releaseMs = 120.0f;
    return c;
}

struct Ready
{
    Engine e;
    Ready (const EngineSettings& s, int quality = 0)
    {
        e.setQuality (quality);
        e.prepare (48000.0, 64, 2);
        e.setSettings (s);
        e.reset();
    }
};

//==============================================================================
/** Delta is the input gain's sound times what the gain takes off it, by Mix, however Drive, colour and make-up are set. */
void testDelta()
{
    std::cout << "  Delta\n";
    const auto in = noise (48 * 400);
    for (int q = 0; q < 3; ++q)
        for (int a = 0; a < kNumAlgorithms; ++a)
            for (const bool measured : { false, true })
            {
                EngineSettings s;
                s.comp = comp ((Algorithm) a);
                s.comp.stereoLink = 0.5f;
                s.inputDb = 3.0f;
                s.outputDb = -7.0f;
                s.autoGain = true;
                s.measured = measured;
                s.drive = 0.6f;
                s.character = a % 3;
                s.mix = 0.8f;
                s.delta = true;
                Ready r (s, q);
                Stereo want = in;
                const float gain = st::dsp::dbToGain (s.inputDb) * s.mix;
                const auto out = run (r.e, in, {}, [&] (int at, int n)
                {
                    for (int c = 0; c < 2; ++c)
                        for (int i = 0; i < n; ++i) want[(size_t) c][(size_t) (at + i)] *= gain * (1.0f - r.e.getCompressor().getGain (c)[i]);
                });
                const float off = worst (out, want, r.e.getLatencySamples(), 4000);
                check (off < 2.0e-6f, juce::String ("Delta is what ") + name ((Algorithm) a) + " takes away, oversampling " + juce::String (q) + " (" + juce::String (off, 8) + ")");
            }

    const Stereo silence { std::vector<float> (in[0].size()), std::vector<float> (in[0].size()) };
    EngineSettings s;
    s.comp = comp (Algorithm::fet, 0.0f, 1.0f);
    s.comp.kneeDb = 0.0f;
    s.drive = 0.9f;
    s.outputDb = 6.0f;
    s.delta = true;
    {
        Ready r (s);
        check (worst (run (r.e, in), silence, 0, 2000) < 1.0e-7f, "Delta is silent when nothing is compressed, whatever Drive does");
    }
    s.comp = comp (Algorithm::fet);
    s.bypass = true;
    {
        Ready r (s, 1);
        check (worst (run (r.e, in), in, r.e.getLatencySamples(), 3000) < 1.0e-7f, "bypass wins over Delta");
    }

    // it fades in and out, and leaves nothing behind
    const auto low = sine (48000, 0.5f, 60.0);
    for (int q : { 0, 2 })
        for (const bool measured : { false, true })
        {
            EngineSettings t;
            t.comp = comp (Algorithm::busVca, -20.0f);
            t.autoGain = true;
            t.measured = measured;
            Ready plain (t, q), heard (t, q);
            const auto was = run (plain.e, low);
            const auto now = run (heard.e, low, [&] (int at)
            {
                if (at == 64 * 200 || at == 64 * 400) { t.delta = at == 64 * 200; heard.e.setSettings (t); }
            });
            const float smooth = roughest (was, 64 * 150), moved = roughest (now, 64 * 150);
            check (moved < smooth + 5.0e-4f, "Delta fades in and out without a click (" + juce::String (moved, 6) + ", " + juce::String (smooth, 6) + " without)");
            float off = 0.0f;
            for (int i = 64 * 440; i < 48000; ++i) off = juce::jmax (off, std::abs (was[0][(size_t) i] - now[0][(size_t) i]));
            check (off <= 0.0f, "after listening everything is as if nobody had, to the last bit (" + juce::String (off, 9) + ")");
        }
}

//==============================================================================
/** Loudness of the output against the input (aligned): over a whole piece, and its last four seconds. */
struct AutoGainResult { float whole = 0.0f, settled = 0.0f, atThree = 0.0f, withinBar = 0.0f, gain = 0.0f; };

AutoGainResult autoGainOn (const Stereo& in, EngineSettings s, double fs, bool measured, const LearnedGain* from = nullptr, LearnedGain* learned = nullptr)
{
    s.autoGain = true;
    s.measured = measured;
    Engine e;
    e.prepare (fs, 64, 2);
    e.setSettings (s);
    if (from != nullptr) e.setLearned (*from);
    e.reset();
    std::vector<float> gains;
    const auto out = run (e, in, [&] (int) { gains.push_back (e.makeupDb.load()); });
    const int total = (int) in[0].size(), second = (int) fs;
    auto off = [&] (int a, int b) { return (float) (signals::loudness (out, a, juce::jmin (total, b), fs) - signals::loudness (in, a, juce::jmin (total, b), fs)); };
    AutoGainResult r;
    r.whole = off (0, total);
    r.atThree = off (3 * second, 7 * second);
    r.settled = off (total - 4 * second, total);
    // the most the gain moves within two seconds (a bar at 120), once it has settled
    const size_t bar = (size_t) (2.0 * fs / 64.0);
    for (size_t i = (size_t) (8.0 * fs / 64.0); i + bar < gains.size(); i += bar / 4)
    {
        const auto [lo, hi] = std::minmax_element (gains.begin() + (long) i, gains.begin() + (long) (i + bar));
        r.withinBar = juce::jmax (r.withinBar, *hi - *lo);
    }
    r.gain = gains.back();
    if (learned != nullptr) *learned = e.getLearned();
    return r;
}

void testAutoGain()
{
    std::cout << "  measured Auto Gain\n";
    const double fs = 48000.0;
    // the loudness stays: each kind of music with one setting and engine (--auto-gain has them all)
    const std::pair<float, float> settings[] = { { -18.0f, 4.0f }, { -30.0f, 4.0f }, { -40.0f, 10.0f } };
    int k = 0;
    for (auto& signal : signals::all())
    {
        if (! signal.steady) continue;
        const auto [threshold, ratio] = settings[k % 3];
        const auto in = signal.make (fs, 12.0);
        EngineSettings s;
        s.comp = comp ((Algorithm) (k % kNumAlgorithms), threshold, ratio);
        s.drive = 0.1f * (float) (k % 4);
        s.character = k++ % 3;
        const auto r = autoGainOn (in, s, fs, true);
        check (std::abs (r.atThree) < 0.6f && std::abs (r.settled) < 0.5f && std::abs (r.whole) < 1.0f && r.withinBar < 0.6f,
               juce::String (signal.name) + ", " + name (s.comp.algorithm) + ": as loud as before after 3 s (" + juce::String (r.atThree, 2) + "), at the end (" + juce::String (r.settled, 2)
               + "), all of it (" + juce::String (r.whole, 2) + " LU), and steady (" + juce::String (r.withinBar, 2) + " dB)");
    }
    const auto mix = signals::all()[6].make (fs, 12.0);
    {
        EngineSettings s;
        s.comp = comp (Algorithm::busVca);
        s.outputDb = 4.0f;
        s.mix = 0.6f;
        const float r = autoGainOn (mix, s, fs, true).settled;
        check (std::abs (r - 4.0f) < 0.5f, "the output gain comes on top (" + juce::String (r, 2) + " LU, 4 expected)");
    }
    // a control that is turned: right at once, by what the curve says
    static const char* const names[] = { "Threshold -12 to -30", "Ratio 2 to 10", "Mix 100 to 40", "Drive 0 to 70" };
    for (int what = 0; what < 4; ++what)
    {
        EngineSettings s;
        s.autoGain = s.measured = true;
        s.comp = comp (Algorithm::busVca, what == 0 ? -12.0f : -24.0f, what == 1 ? 2.0f : 4.0f);
        Ready r (s);
        const int turn = 64 * (int) (6.0 * fs / 64.0);
        const auto out = run (r.e, mix, [&] (int at)
        {
            if (at != turn) return;
            if (what == 0) s.comp.thresholdDb = -30.0f;
            if (what == 1) s.comp.ratio = 10.0f;
            if (what == 2) s.mix = 0.4f;
            if (what == 3) s.drive = 0.7f;
            r.e.setSettings (s);
        });
        auto off = [&] (double a, double b) { const int x = turn + (int) (a * fs), y = turn + (int) (b * fs); return (float) (signals::loudness (out, x, y, fs) - signals::loudness (mix, x, y, fs)); };
        const float first = off (0.0, 1.0), then = off (2.0, 5.0);
        check (std::abs (first) < 2.0f && std::abs (then) < 0.7f, juce::String (names[what]) + ": off by " + juce::String (first, 2) + " LU in the first second, " + juce::String (then, 2) + " later");
    }
    // silence teaches nothing, nor does a noise floor
    {
        EngineSettings s;
        s.autoGain = s.measured = true;
        s.comp = comp (Algorithm::busVca, -30.0f);
        Ready r (s);
        run (r.e, mix);
        const float was = r.e.makeupDb.load();
        run (r.e, noise (48000 * 20, 0.0002f));
        check (std::abs (r.e.makeupDb.load() - was) < 0.05f, "silence and noise floors change nothing (" + juce::String (was, 2) + " to " + juce::String (r.e.makeupDb.load(), 2) + " dB)");
    }
}

/** The measured gain while a control moves: where it is going to be once it has heard the new sound, and never a jump into loud sound. */
void testAutoGainMoved()
{
    std::cout << "  measured Auto Gain, moved and automated\n";
    const double fs = 48000.0;
    const Stereo silence { std::vector<float> (48000), std::vector<float> (48000) };
    const auto drums = signals::all()[1].make (fs, 8.0), voice = signals::all()[3].make (fs, 8.0), music = signals::all()[6].make (fs, 8.0);
    auto louder = [&] (const Stereo& out, const Stereo& in, double a, double b) { return (float) (signals::loudness (out, (int) (a * fs), (int) (b * fs), fs) - signals::loudness (in, (int) (a * fs), (int) (b * fs), fs)); };
    auto one = [] (float threshold, float attack)
    {
        EngineSettings s;
        s.autoGain = s.measured = true;
        s.comp = comp (Algorithm::busVca, threshold, 10.0f, attack);
        return s;
    };

    // many small moves are one large one, also while nothing plays
    for (int what = 0; what < 4; ++what)
    {
        static const char* const names[] = { "input down", "input up", "the threshold down", "Mix down" };
        float gain[2] {};
        for (int way = 0; way < 2; ++way)
        {
            auto s = one (what == 1 ? 0.0f : -20.0f, 5.0f);
            Ready r (s);
            run (r.e, music);
            const int steps = way == 0 ? 1 : 400;
            run (r.e, silence, [&] (int at)
            {
                const float x = (float) (at / 64 + 1) / (float) steps;
                if (x > 1.0f) return;
                if (what < 2)  s.inputDb = (what == 0 ? -24.0f : 24.0f) * x;
                if (what == 2) s.comp.thresholdDb = -20.0f - 30.0f * x;
                if (what == 3) s.mix = 1.0f - 0.8f * x;
                r.e.setSettings (s);
            });
            gain[way] = r.e.makeupDb.load();
            run (r.e, music);
            const float settled = r.e.makeupDb.load();
            // (from hardly any compression to a lot of it: nobody knows how much the attack will let through, so rather too little)
            check (gain[way] - settled < 2.5f && settled - gain[way] < (what == 2 ? 5.5f : 2.5f), juce::String (names[what]) + (way == 0 ? ", at once" : ", dragged") + " in silence: the gain is there when it plays (" + juce::String (gain[way], 2) + " dB, " + juce::String (settled, 2) + " later)");
        }
        check (std::abs (gain[0] - gain[1]) < 0.3f, juce::String (names[what]) + ": dragged as at once");
    }

    // a slow attack lets through half of what the curve would take: the ratio up to 1 takes away the gain that was there, not more
    for (auto* in : { &drums, &voice })
        for (float attack : { 30.0f, 100.0f })
        {
            auto s = one (-40.0f, attack);
            Ready r (s);
            run (r.e, *in);
            const float learned = r.e.makeupDb.load();
            s.comp.ratio = 1.0f;
            r.e.setSettings (s);
            const float none = r.e.makeupDb.load();
            s.comp.ratio = 10.0f;
            r.e.setSettings (s);
            const float again = r.e.makeupDb.load();
            check (std::abs (none) < 2.0f && std::abs (again - learned) < 1.0f, juce::String (in == &drums ? "drums" : "voice") + ", attack " + juce::String (attack, 0) + " ms: ratio 10 to 1 and back, "
                   + juce::String (learned, 2) + " to " + juce::String (none, 2) + " to " + juce::String (again, 2) + " dB");
        }

    // a control under automation: the gain goes along with what it does, so that the loudness moves hardly more than without
    {
        float moves[2] {}, least = 100.0f, most = -100.0f;
        for (const bool automated : { false, true })
        {
            auto s = one (-30.0f, 10.0f);
            Ready r (s);
            run (r.e, drums);
            const auto out = run (r.e, drums, [&] (int at)
            {
                s.comp.attackMs = 10.0f + (automated ? 2.0f * (float) std::sin (at * 1.0e-4) : 0.0f);
                r.e.setSettings (s);
                least = juce::jmin (least, r.e.makeupDb.load());
                most = juce::jmax (most, r.e.makeupDb.load());
            });
            float lo = 100.0f, hi = -100.0f;
            for (double t = 0.0; t <= 7.0; t += 0.25)
            {
                const float off = louder (out, drums, t, t + 1.0);
                lo = juce::jmin (lo, off);
                hi = juce::jmax (hi, off);
            }
            moves[automated ? 1 : 0] = hi - lo;
        }
        check (moves[1] < moves[0] + 0.8f, "an automated attack: the loudness moves by " + juce::String (moves[1], 2) + " LU, " + juce::String (moves[0], 2) + " without");
        check (most - least < 2.0f, "the gain itself by " + juce::String (most - least, 2) + " dB");
    }

    // from nothing, or hardly anything, to a lot of compression: what the detector has heard says how far the gain is going to get
    for (int signal : { 0, 1, 5, 6 })
        for (float attack : { 1.0f, 10.0f, 100.0f })
            for (const auto& [from, to] : { std::pair { 0.0f, -40.0f }, { -12.0f, -30.0f } })
            {
                const auto& what = signals::all()[(size_t) signal];
                const auto in = what.make (fs, 8.0);
                auto s = one (from, attack);
                Ready r (s);
                run (r.e, in);
                s.comp.thresholdDb = to;
                r.e.setSettings (s);
                const auto out = run (r.e, in);
                const float first = louder (out, in, 0.0, 1.0), then = louder (out, in, 1.0, 2.0), later = louder (out, in, 3.0, 6.0);
                check (first < 4.5f && then < 2.0f && then > -4.0f && std::abs (later) < 1.6f, juce::String (what.name) + ", attack " + juce::String (attack, 0) + " ms, threshold " + juce::String (from, 0) + " to " + juce::String (to, 0) + ": "
                       + juce::String (first, 2) + " LU in the first second, " + juce::String (then, 2) + " in the next, " + juce::String (later, 2) + " later");
            }
}

/** Delta, Output, Bypass and the Auto Gain switch are no change of what is measured: after them it is as if they had never been
    touched. */
void testNothingForgotten()
{
    std::cout << "  measured Auto Gain, switches beside it\n";
    const auto in = signals::all()[6].make (48000.0, 6.0);
    static const char* const names[] = { "Delta", "Output", "Bypass", "Auto Gain" };
    for (int quality : { 0, 2 })
        for (int what = 0; what < 4; ++what)
        {
            EngineSettings s;
            s.autoGain = s.measured = true;
            s.comp = comp (Algorithm::fet, -30.0f);
            s.drive = 0.3f;
            s.mix = 0.8f;
            Ready still (s, quality), touched (s, quality);
            const auto want = run (still.e, in);
            const auto out = run (touched.e, in, [&] (int at)
            {
                if (at != 64 * 1500 && at != 64 * 2500) return;
                const bool on = at == 64 * 1500;
                if (what == 0) s.delta = on;
                if (what == 1) s.outputDb = on ? 7.0f : 0.0f;
                if (what == 2) s.bypass = on;
                if (what == 3) s.autoGain = ! on;
                touched.e.setSettings (s);
            });
            check (worst (out, want, 0, 64 * 2540) <= 0.0f && touched.e.getLearned().toString() == still.e.getLearned().toString(),
                   juce::String (names[what]) + " there and back leaves nothing behind, oversampling " + juce::String (quality) + " (" + juce::String (worst (out, want, 0, 64 * 2540), 9) + ")");
        }
}

//==============================================================================
/** Engines that hear peaks get faster all the way down to 0.1 ms; Punch VCA and Opto hear an average over 8 and 10 ms and are
    never back before that is. None of them rings. */
void testReleaseBelowFive()
{
    std::cout << "  release below 5 ms\n";
    for (int a = 0; a < kNumAlgorithms; ++a)
    {
        const auto engine = (Algorithm) a;
        const bool averages = engine == Algorithm::punchVca || engine == Algorithm::opto;
        float last = 1.0e9f;
        for (float release : { 50.0f, 5.0f, 2.0f, 0.5f, 0.1f })
        {
            Compressor c;
            c.prepare (48000.0, 64);
            auto s = comp (engine, -30.0f);
            s.attackMs = 0.1f;
            s.releaseMs = release;
            c.setSettings (s);
            c.reset();
            int after = 0;
            std::vector<float> x (64);
            const float* d[2] = { x.data(), x.data() };
            for (int b = 0; b < 4000 && after == 0; ++b)
            {
                std::fill (x.begin(), x.end(), b < 50 ? 0.9f : 0.0001f);
                c.computeGain (d, 2, 64);
                if (b >= 50) for (int i = 0; i < 64; ++i) if (c.getGainDb (0)[i] > -2.0f) { after = (b - 50) * 64 + i; break; }
            }
            const float ms = (float) after / 48.0f;
            check ((averages ? ms < last + 0.1f : ms < last) && ms > 0.0f, juce::String (name (engine)) + ": " + juce::String (release, 1) + " ms lets go no slower than the longer one (" + juce::String (ms, 2) + " after " + juce::String (last, 2) + " ms)");
            last = ms;
        }
        std::cout << "    " << name (engine) << ": back within " << juce::String (last, 2) << " ms at 0.1 ms\n";

        // a steady level gets a steady gain, at any rate, ratio and time (a feedback loop that is too fast would oscillate)
        float swing = 0.0f, off = 0.0f;
        for (double fs : { 44100.0, 48000.0, 96000.0, 192000.0 })
            for (float ratio : { 2.0f, 10.0f, 100.0f })
                for (float release : { 0.1f, 0.3f, 1.0f, 4.9f })
                    for (float attack : { 0.05f, 1.0f, 30.0f })
                        for (const bool automatic : { false, true })
                        {
                            Compressor c;
                            c.prepare (fs, 64);
                            auto s = comp (engine, -30.0f, ratio, attack);
                            s.releaseMs = release;
                            s.autoRelease = automatic;
                            c.setSettings (s);
                            c.reset();
                            std::vector<float> x (64);
                            for (size_t i = 0; i < 64; ++i) x[i] = i % 2 == 0 ? 0.5f : -0.5f;
                            const float* d[2] = { x.data(), x.data() };
                            for (int b = 0; b < (int) (fs * 1.5 / 64.0); ++b) c.computeGain (d, 2, 64);
                            const auto [lo, hi] = std::minmax_element (c.getGainDb (0), c.getGainDb (0) + 64);
                            swing = juce::jmax (swing, *hi - *lo);
                            off = juce::jmax (off, std::abs (*lo - Compressor::staticGainDb (st::dsp::gainToDb (0.5f), s)));
                        }
        check (swing < 0.02f && off < 1.0f, juce::String (name (engine)) + " settles on its curve with a fast release (swings by " + juce::String (swing, 4) + " dB, " + juce::String (off, 2) + " dB off)");
    }

    // the two parameters behind the one knob
    StDcProcessor p;
    auto set = [&p] (const juce::String& id, float v) { auto& q = p.param (id); q.setValueNotifyingHost (q.convertTo0to1 (v)); };
    set (ids::release, 80.0f);
    set (ids::releaseFast, 0.5f);
    check (std::abs (p.getCompSettings().releaseMs - 80.0f) < 0.01f, "above 5 ms the released parameter is the release");
    set (ids::release, 5.0f);
    check (std::abs (p.getCompSettings().releaseMs - 0.5f) < 0.001f, "at its bottom the other one takes over");
    set (ids::releaseFast, 5.0f);
    check (std::abs (p.getCompSettings().releaseMs - 5.0f) < 0.001f, "which is 5 ms too by default");
    set (ids::releaseFast, 1.0f);
    p.selectRole ((int) Role::tom);
    check (p.getCompSettings().releaseMs > 20.0f && std::abs (p.apvts.getRawParameterValue (ids::releaseFast)->load() - 5.0f) < 0.001f, "a part brings its own release, and nothing stays below it");
}

//==============================================================================
void setPlain (StDcProcessor& p, const juce::String& id, float plain) { auto& q = p.param (id); q.setValueNotifyingHost (q.convertTo0to1 (plain)); }
float plain (StDcProcessor& p, const juce::String& id) { return p.apvts.getRawParameterValue (id)->load(); }

std::vector<float> valuesOf (StDcProcessor& p)
{
    std::vector<float> v;
    for (auto* q : p.getParameters()) v.push_back (q->getValue());
    return v;
}

Stereo play (StDcProcessor& p, const Stereo& in, int block = 512)
{
    Stereo out = in;
    juce::MidiBuffer midi;
    for (int at = 0; at < (int) in[0].size(); at += block)
    {
        const int n = juce::jmin (block, (int) in[0].size() - at);
        float* d[2] = { out[0].data() + at, out[1].data() + at };
        juce::AudioBuffer<float> b (d, 2, n);
        p.processBlock (b, midi);
    }
    return out;
}

/** What is broken for a moment is forgotten soon: the sound after it, also when a control moves then, is as it was. */
void testBadInput()
{
    std::cout << "  broken input\n";
    const auto music = signals::all()[6].make (48000.0, 6.0);
    for (const bool measured : { true, false })
        for (float bad : { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), 1.0e30f, 1.0e12f, 100.0f })
        {
            StDcProcessor p;
            p.setPlayConfigDetails (2, 2, 48000.0, 512);
            p.prepareToPlay (48000.0, 512);
            setPlain (p, ids::autoGain, 1.0f);
            setPlain (p, ids::autoGainMode, measured ? 1.0f : 0.0f);
            setPlain (p, ids::threshold, -30.0f);
            auto loudness = [&] { return (float) signals::loudness (play (p, music), 0, (int) music[0].size(), 48000.0); };
            loudness();
            const float before = loudness(), gain = p.getEngine().makeupDb.load();
            play (p, { std::vector<float> (9600, bad), std::vector<float> (9600, bad) });
            loudness();
            loudness();
            setPlain (p, ids::ratio, 4.1f);
            const float after = loudness(), then = p.getEngine().makeupDb.load();
            // (not a number fails as well)
            check (std::abs (after - before) < 1.0f && std::abs (then - gain) < 1.5f, juce::String (measured ? "measured" : "estimated") + ", after " + juce::String (bad) + " at the input: "
                   + juce::String (after, 2) + " LUFS with " + juce::String (then, 2) + " dB of gain, " + juce::String (before, 2) + " with " + juce::String (gain, 2) + " before");
        }
}

int presetNamed (StDcProcessor& p, const juce::String& wanted)
{
    const auto& list = p.presets.getPresets();
    for (size_t i = 0; i < list.size(); ++i) if (list[i].name == wanted) return (int) i;
    return -1;
}

void testNewInstance()
{
    std::cout << "  a new instance, Init, parts and sessions\n";
    StDcProcessor p;
    p.setPlayConfigDetails (2, 2, 48000.0, 512);
    auto isInit = [&] (const juce::String& what)
    {
        check (std::abs (plain (p, ids::stereoLink) - 50.0f) < 0.001f && plain (p, ids::autoGainMode) > 0.5f, what + ": channels linked by half, Auto Gain measures");
        check (! p.presets.isModified(), what + ": not modified");
    };
    isInit ("a new instance");
    check (! p.undoManager.canUndo(), "nothing to undo in a new instance");
    check (std::abs (p.param (ids::stereoLink).getDefaultValue() - 1.0f) < 1.0e-6f && p.param (ids::autoGainMode).getDefaultValue() < 0.5f, "the defaults are the released ones");
    p.selectRole ((int) Role::bus);
    check (std::abs (plain (p, ids::stereoLink) - 50.0f) < 0.001f && plain (p, ids::autoGain) > 0.5f && plain (p, ids::autoGainMode) > 0.5f, "a part leaves the link alone; its Auto Gain measures");
    for (int i : { 1, 0 }) { p.presets.loadPreset (i); if (p.presets.getCurrentName() == "Init") isInit ("preset Init"); }
    p.presets.loadPreset (presetNamed (p, "Room Crush"));
    check (plain (p, ids::autoGainMode) > 0.5f && std::abs (plain (p, ids::stereoLink) - 100.0f) < 0.001f, "other factory presets measure, and link as they did");

    // a session keeps the estimate that it has, and a part picked there too while its Auto Gain is on
    setPlain (p, ids::autoGain, 1.0f);
    setPlain (p, ids::autoGainMode, 0.0f);
    juce::MemoryBlock session;
    p.getStateInformation (session);
    StDcProcessor q;
    q.setStateInformation (session.getData(), (int) session.getSize());
    check (plain (q, ids::autoGainMode) < 0.5f, "a session keeps its Auto Gain mode");
    q.selectRole ((int) Role::snare);
    check (plain (q, ids::autoGainMode) < 0.5f, "a part picked there as well");
    q.setAutoGain (false);
    q.setAutoGain (true);
    check (plain (q, ids::autoGainMode) > 0.5f, "switched on anew it measures");
    q.setAutoGainMode (AutoGain::curve);
    q.setAutoGain (false);
    q.setAutoGain (true);
    check (plain (q, ids::autoGainMode) < 0.5f, "unless the estimate was chosen");

    // Delta is no part of the sound
    setPlain (p, ids::delta, 1.0f);
    p.presets.loadPreset (2);
    check (plain (p, ids::delta) > 0.5f, "a preset leaves Delta on");
    p.ab.select (1);
    st::pumpMessages (0.01);
    setPlain (p, ids::delta, 0.0f);
    p.ab.select (0);
    st::pumpMessages (0.01);
    check (plain (p, ids::delta) < 0.5f, "A / B leave it as it is");

    // what has been learned goes with the session, and changes nothing that a user could see
    const auto music = signals::all()[1].make (48000.0, 6.0);
    p.presets.loadPreset (1);
    setPlain (p, ids::autoGain, 1.0f);
    setPlain (p, ids::threshold, -32.0f);
    p.prepareToPlay (48000.0, 512);
    st::pumpMessages (0.2);
    p.undoManager.clearUndoHistory();
    p.presets.slotRestored (valuesOf (p));
    play (p, music);
    st::pumpMessages (0.2);
    check (p.getEngine().getLearned().match.seconds > 1.0f, "playing teaches it");
    check (! p.presets.isModified() && ! p.undoManager.canUndo(), "without an undo step, and the preset isn't modified");
    p.getStateInformation (session);
    auto render = [&]
    {
        StDcProcessor r;
        r.setPlayConfigDetails (2, 2, 48000.0, 512);
        r.setNonRealtime (true);
        r.setStateInformation (session.getData(), (int) session.getSize());
        r.prepareToPlay (48000.0, 512);
        auto first = play (r, music);
        check (r.getEngine().getLearned().toString() == p.getEngine().getLearned().toString(), "a render keeps what the session knew");
        r.prepareToPlay (48000.0, 512);
        check (worst (play (r, music), first, 0, 0) <= 0.0f, "the same instance renders the same again");
        r.reset();
        check (worst (play (r, music), first, 0, 0) <= 0.0f, "and after the host's reset alone");
        return first;
    };
    const auto a = render(), b = render();
    check (worst (a, b, 0, 0) <= 0.0f, "two renders of a session are the same");
    const float whole = (float) (signals::loudness (a, 0, (int) a[0].size(), 48000.0) - signals::loudness (music, 0, (int) a[0].size(), 48000.0));
    check (std::abs (whole) < 0.5f, "a render begins at the right level (" + juce::String (whole, 2) + " LU over all of it)");

    // a control that moves while nothing plays, and the host's reset after it
    const float before = p.getEngine().makeupDb.load();
    setPlain (p, ids::threshold, -22.0f);
    p.reset();
    play (p, noise (512, 0.0f));
    const float now = p.getEngine().makeupDb.load();
    check (now < before - 2.0f, "a threshold moved while it stood is known (" + juce::String (before, 1) + " to " + juce::String (now, 1) + " dB)");
}
}

/** The table for the eye. */
void printAutoGain()
{
    const double fs = 48000.0;
    std::cout << "error of the output's loudness in LU: whole piece (from nothing) | seconds 3 to 7 | last 4 s | whole piece, second time | most within a bar | estimate: whole piece\n";
    float worstAt = 0.0f, worstEnd = 0.0f, worstBar = 0.0f, worstAgain = 0.0f;
    for (const auto& signal : signals::all())
    {
        const auto in = signal.make (fs, 24.0);
        int k = 0;
        for (auto [threshold, ratio] : { std::pair { -12.0f, 2.0f }, { -18.0f, 4.0f }, { -30.0f, 4.0f }, { -40.0f, 10.0f } })
            for (auto a : { Algorithm::busVca, Algorithm::punchVca, Algorithm::fet, Algorithm::fetAll, Algorithm::opto, Algorithm::variMu })
            {
                EngineSettings s;
                s.comp = comp (a, threshold, ratio, 10.0f);
                s.drive = 0.12f * (float) (k % 5);
                s.character = k++ % 3;
                LearnedGain learned;
                const auto m = autoGainOn (in, s, fs, true, nullptr, &learned), again = autoGainOn (in, s, fs, true, &learned), c = autoGainOn (in, s, fs, false);
                std::cout << juce::String (signal.name).paddedRight (' ', 16) << juce::String (name (a)).paddedRight (' ', 12) << juce::String (threshold, 0) << " dB " << juce::String (ratio, 0) << ":1  "
                          << juce::String (m.whole, 2).paddedLeft (' ', 7) << juce::String (m.atThree, 2).paddedLeft (' ', 7) << juce::String (m.settled, 2).paddedLeft (' ', 7)
                          << juce::String (again.whole, 2).paddedLeft (' ', 7) << juce::String (m.withinBar, 2).paddedLeft (' ', 7) << juce::String (c.whole, 2).paddedLeft (' ', 8)
                          << "   gain " << juce::String (m.gain, 1) << "\n";
                if (! signal.steady) continue;
                worstAt = juce::jmax (worstAt, std::abs (m.atThree));
                worstEnd = juce::jmax (worstEnd, std::abs (m.settled));
                worstBar = juce::jmax (worstBar, m.withinBar);
                worstAgain = juce::jmax (worstAgain, std::abs (again.whole));
            }
    }
    std::cout << "steady ones, worst: after 3 s " << juce::String (worstAt, 2) << ", at the end " << juce::String (worstEnd, 2) << ", second time " << juce::String (worstAgain, 2) << ", within a bar " << juce::String (worstBar, 2) << "\n";
}

int runListeningTests (int& numChecks)
{
    std::cout << "Auto Gain, Delta, fast release\n";
    checks = failures = 0;
    testDelta();
    testAutoGain();
    testAutoGainMoved();
    testNothingForgotten();
    testBadInput();
    testReleaseBelowFive();
    testNewInstance();
    numChecks += checks;
    return failures;
}
