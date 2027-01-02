// How the window feels: what a drag, Shift and the wheel do to each control, by the shell's numbers (ui/Gestures.h).
//   StDcPluginTests --feel
#include "PluginEditor.h"
#include "ui/Strip.h"
#include <st_shell/testing/st_gestures.h>
#include <st_shell/testing/st_test_app.h>

using namespace stdc;
using st::testing::mouseEvent;

int runFeelTests (int& numChecks);

namespace
{
int checks = 0, failures = 0;
void check (bool ok, const juce::String& what)
{
    ++checks;
    if (! ok) { ++failures; std::cout << "FAIL: " << what << "\n"; }
}

constexpr int shift = juce::ModifierKeys::shiftModifier;

struct Window
{
    Window()
    {
        p.setPlayConfigDetails (2, 2, 48000.0, 512);
        p.prepareToPlay (48000.0, 512);
        ed.reset (p.createEditor());
        e = dynamic_cast<StDcEditor*> (ed.get());
        ed->setSize (StDcEditor::designWidth, StDcEditor::designHeight);
        e->driveFramesManually();
        frames();
    }
    void frames (int n = 30) { for (int i = 0; i < n; ++i) e->stepFrame (1.0 / 60.0); }
    float plain (const juce::String& id) { return p.apvts.getRawParameterValue (id)->load(); }
    void set (const juce::String& id, float v) { auto& q = p.param (id); q.setValueNotifyingHost (q.convertTo0to1 (v)); }
    /** What changed until now is no part of what comes. */
    void fresh() { p.apvts.copyState(); p.undoManager.clearUndoHistory(); }
    int undoSteps() { int n = 0; p.apvts.copyState(); while (p.undoManager.canUndo() && n < 20) { p.undoManager.undo(); ++n; } return n; }

    /** The control of a parameter. */
    st::ParameterControl* find (const juce::String& id, juce::Component* in = nullptr)
    {
        if (in == nullptr) in = ed.get();
        if (auto* c = dynamic_cast<st::ParameterControl*> (in); c != nullptr && c->getParameter().paramID == id) return c;
        for (auto* child : in->getChildren()) if (auto* c = find (id, child)) return c;
        return nullptr;
    }

    StDcProcessor p;
    std::unique_ptr<juce::AudioProcessorEditor> ed;
    StDcEditor* e = nullptr;
};

void drag (juce::Component& c, juce::Point<float> from, juce::Point<float> by, int mods = 0)
{
    c.mouseDown (mouseEvent (c, from, 1, mods));
    for (int i = 1; i <= 10; ++i) c.mouseDrag (mouseEvent (c, from + by * (0.1f * (float) i), 1, mods));
    c.mouseUp (mouseEvent (c, from + by, 1, mods));
}

void wheel (juce::Component& c, juce::Point<float> at, int notches, int mods = 0, bool inertia = false)
{
    for (int i = 0; i < notches; ++i) c.mouseWheelMove (mouseEvent (c, at, 1, mods), { 0.0f, 0.2f, false, inertia, inertia });
}

/** The side chain's handle (its place is the view's own business). */
juce::Point<float> findHandle (SpectrumView& s)
{
    for (float x = 0.0f; x < (float) s.getWidth(); x += 1.0f)
        for (float y = 2.0f; y < (float) s.getHeight(); y += 2.0f)
        {
            s.mouseMove (mouseEvent (s, { x, y }));
            if (s.getMouseCursor() != juce::MouseCursor::NormalCursor) return { x + 4.0f, y + 2.0f };
        }
    return {};
}

void testDisplays()
{
    std::cout << "  the handles in the displays\n";
    Window w;
    auto& h = w.e->getHistory();
    w.set (ids::threshold, -20.0f);
    w.frames();
    w.fresh();
    const float perPx = h.getRangeDb() / 448.0f;
    const auto pill = h.handleBounds().getCentre();
    drag (h, pill, { 0.0f, 40.0f });
    const float moved = -20.0f - w.plain (ids::threshold);
    w.frames();
    check (std::abs (h.handleBounds().getCentreY() - pill.y - 40.0f) < 1.0f, "the threshold's handle stays under the pointer (" + juce::String (moved / 40.0f, 3) + " dB per px)");
    juce::ignoreUnused (perPx);

    // Shift in the middle of a drag: no jump, a fifth from there on
    w.set (ids::threshold, -20.0f);
    w.frames();
    const auto at = h.handleBounds().getCentre();
    h.mouseDown (mouseEvent (h, at));
    h.mouseDrag (mouseEvent (h, at.translated (0.0f, 20.0f)));
    const float half = w.plain (ids::threshold);
    h.mouseDrag (mouseEvent (h, at.translated (0.0f, 20.0f), 1, shift));
    check (std::abs (w.plain (ids::threshold) - half) < 0.011f, "Shift pressed on the way makes no jump");
    h.mouseDrag (mouseEvent (h, at.translated (0.0f, 40.0f), 1, shift));
    h.mouseUp (mouseEvent (h, at.translated (0.0f, 40.0f), 1, shift));
    check (std::abs ((half - w.plain (ids::threshold)) - 0.2f * (-20.0f - half)) < 0.02f, "and is a fifth from there on");
    w.p.undoManager.undo();

    // the wheel: 0.2 dB a notch, a quarter with Shift, nothing once the fingers are off
    w.set (ids::threshold, -20.0f);
    w.frames();
    const auto there = h.handleBounds().getCentre();
    wheel (h, there, 1);
    check (std::abs (w.plain (ids::threshold) + 19.8f) < 0.011f, "a notch on the threshold's handle is 0.2 dB (" + juce::String (w.plain (ids::threshold), 2) + ")");
    wheel (h, there, 2, shift);
    check (std::abs (w.plain (ids::threshold) + 19.7f) < 0.011f, "a quarter of it with Shift (" + juce::String (w.plain (ids::threshold), 2) + ")");
    wheel (h, there, 5, 0, true);
    check (std::abs (w.plain (ids::threshold) + 19.7f) < 0.011f, "nothing after the fingers have left the trackpad");
    wheel (h, { 300.0f, 30.0f }, 3);
    check (std::abs (w.plain (ids::threshold) + 19.7f) < 0.011f, "nothing away from the handle");

    // the handle moves away under the pointer: the turn stays with it, and ends when the pointer moves
    w.set (ids::threshold, -20.0f);
    w.e->getHistory().setRangeDb (24.0f);
    w.frames();
    const auto still = h.handleBounds().getCentre();
    for (int i = 0; i < 40; ++i) { wheel (h, still, 1); w.frames (2); }
    check (std::abs (w.plain (ids::threshold) + 12.0f) < 0.05f, "40 notches in one place are 8 dB (" + juce::String (w.plain (ids::threshold) + 20.0f, 2) + ")");
    wheel (h, still.translated (30.0f, 0.0f), 3);
    check (std::abs (w.plain (ids::threshold) + 12.0f) < 0.05f, "elsewhere the wheel has let go of it");
    w.e->getHistory().setRangeDb (48.0f);
    w.set (ids::threshold, -20.0f);
    w.frames();

    // one drag is one undo step, a turn of the wheel another
    w.fresh();
    drag (h, h.handleBounds().getCentre(), { 0.0f, 30.0f });
    w.frames();
    wheel (h, h.handleBounds().getCentre(), 1);
    wheel (h, h.handleBounds().getCentre(), 1);
    st::WheelTurn::endAny();
    check (w.undoSteps() == 2, "a drag and a turn of the wheel are two undo steps");

    // the side chain's high-pass
    auto& s = w.e->getSpectrum();
    w.set (ids::scHighPass, 100.0f);
    w.frames (60);
    const auto handle = findHandle (s);
    check (! handle.isOrigin(), "the side chain's handle is there");
    drag (s, handle, { 30.0f, 0.0f });
    const float wide = std::log2 (w.plain (ids::scHighPass) / 100.0f);
    w.set (ids::scHighPass, 100.0f);
    w.frames();
    drag (s, handle, { 30.0f, 0.0f }, shift);
    const float fine = std::log2 (w.plain (ids::scHighPass) / 100.0f);
    check (wide > 0.3f && std::abs (fine - 0.2f * wide) < 0.02f, "Shift drags it a fifth as far (" + juce::String (wide, 3) + " and " + juce::String (fine, 3) + " octaves)");
    w.set (ids::scHighPass, 100.0f);
    w.frames();
    const float before = w.p.param (ids::scHighPass).getValue();
    wheel (s, handle, 1);
    check (std::abs (w.p.param (ids::scHighPass).getValue() - before - 0.005f) < 0.001f, "a notch of the wheel is 0.5 % of its range");
}

/** The handles answer like knobs, the threshold anywhere along its line: type, reset, menu. */
void testHandles()
{
    std::cout << "  typing, reset and menu on the handles\n";
    // the host is asked for its items when a parameter's menu is made: so it can be seen without opening one
    struct HostContext : juce::AudioProcessorEditorHostContext
    {
        std::unique_ptr<juce::HostProvidedContextMenu> getContextMenuForParameter (const juce::AudioProcessorParameter* p) const override
        {
            asked = dynamic_cast<const juce::AudioProcessorParameterWithID*> (p)->paramID;
            return {};
        }
        mutable juce::String asked;
    } host;
    Window w;
    w.ed->setHostContext (&host);
    auto& h = w.e->getHistory();
    auto& s = w.e->getSpectrum();
    w.set (ids::scHighPass, 100.0f);
    w.set (ids::threshold, -30.0f);
    w.frames (60);

    auto answers = [&] (juce::Component& c, const std::function<juce::Point<float>()>& place, const juce::String& id, float value, const juce::String& text, float typed, const juce::String& what)
    {
        const auto start = [&] { st::ValueEntry::closeAny(); st::pumpMessages (0.01); w.set (id, value); w.frames(); w.fresh(); };
        const float standard = w.p.param (id).convertFrom0to1 (w.p.param (id).getDefaultValue());
        for (const int mods : { (int) juce::ModifierKeys::commandModifier, (int) juce::ModifierKeys::altModifier })
        {
            start();
            st::testing::click (c, place(), mods);
            check (std::abs (w.plain (id) - standard) < 0.01f, what + (mods == juce::ModifierKeys::altModifier ? ": Alt" : ": Cmd") + "-click resets");
            check (w.undoSteps() == 1 && std::abs (w.plain (id) - value) < 0.05f, what + ": one undo step");
        }
        start();
        const auto at = place();
        st::testing::click (c, at, juce::ModifierKeys::commandModifier);
        c.mouseDoubleClick (mouseEvent (c, at, 2, juce::ModifierKeys::commandModifier));
        check (st::testing::openField (c) == nullptr, what + ": two quick resets open no field");

        start();
        st::testing::doubleClick (c, place());
        auto* field = st::testing::openField (c);
        check (field != nullptr && std::abs (w.plain (id) - value) < 0.05f && c.getLocalBounds().contains (field->getBounds()), what + ": a double-click opens a field and changes nothing");
        if (field != nullptr)
        {
            field->setText (text, false);
            field->onReturnKey();
            check (std::abs (w.plain (id) - typed) < 0.05f, what + ": " + text + " typed is " + juce::String (w.plain (id), 2));
            check (w.undoSteps() == 1, what + ": typing is one undo step");
        }
        start();
        st::testing::doubleClick (c, place());
        if ((field = st::testing::openField (c)) != nullptr) field->onReturnKey();
        check (w.undoSteps() == 0, what + ": a field left as it is changes nothing");
    };
    for (const float x : { 60.0f, 430.0f, 700.0f })
        answers (h, [&h, x] { return juce::Point<float> (x, h.handleBounds().getCentreY()); }, ids::threshold, -30.0f, "-12,5", -12.5f, "the threshold's line at " + juce::String (x, 0));
    answers (h, [&h] { return h.handleBounds().getCentre(); }, ids::threshold, -47.5f, "-20 dB", -20.0f, "its handle, low down");
    answers (s, [&s] { return findHandle (s); }, ids::scHighPass, 100.0f, "250 Hz", 250.0f, "the side chain's handle");
    answers (s, [&s] { return findHandle (s); }, ids::scHighPass, 500.0f, "off", 20.0f, "the side chain's handle at its end");
    w.set (ids::scHighPass, 20.0f);
    w.frames (60);
    st::testing::doubleClick (s, findHandle (s));
    check (st::testing::openField (s) != nullptr && st::testing::openField (s)->getX() > 64, "while it is off, its name opens the field as well, beside the name");
    st::ValueEntry::closeAny();
    st::pumpMessages (0.01);

    // the line drags and turns where it is, and lets the rest of the display alone
    w.set (ids::threshold, -30.0f);
    w.set (ids::scHighPass, 100.0f);
    w.frames (60);
    const juce::Point<float> line (200.0f, h.handleBounds().getCentreY());
    drag (h, line, { 0.0f, 40.0f });
    w.frames();
    check (std::abs (h.handleBounds().getCentreY() - line.y - 40.0f) < 1.0f, "the line stays under the pointer");
    w.set (ids::threshold, -30.0f);
    wheel (h, line, 5);
    check (std::abs (w.plain (ids::threshold) + 29.0f) < 0.02f, "five notches on the line are 1 dB");
    w.set (ids::threshold, -30.0f);
    w.fresh();
    for (const float away : { -14.0f, 14.0f })
    {
        drag (h, line.translated (0.0f, away), { 0.0f, 40.0f });
        st::testing::doubleClick (h, line.translated (0.0f, away));
        st::testing::click (h, line.translated (0.0f, away), juce::ModifierKeys::commandModifier);
    }
    check (std::abs (w.plain (ids::threshold) + 30.0f) < 0.01f && st::testing::openField (h) == nullptr && w.undoSteps() == 0, "beside the line nothing happens");

   #if JUCE_MAC     // (there a menu opens a message later, and not at all when the window has gone by then)
    for (auto& [c, at, id] : { std::tuple<juce::Component*, juce::Point<float>, juce::String> { &h, line, ids::threshold }, { &h, h.handleBounds().getCentre(), ids::threshold }, { &s, findHandle (s), ids::scHighPass } })
    {
        host.asked.clear();
        const float before = w.plain (id);
        drag (*c, at, { 30.0f, 30.0f }, juce::ModifierKeys::rightButtonModifier);
        check (host.asked == id && juce::exactlyEqual (w.plain (id), before), id + ": a right-click opens its menu and moves nothing");
    }
    host.asked.clear();
    h.mouseDown (mouseEvent (h, line.translated (0.0f, 40.0f), 1, juce::ModifierKeys::rightButtonModifier));
    check (host.asked.isEmpty(), "none away from the line");
   #endif
    w.ed->setHostContext (nullptr);
    w.ed.reset();
}

/** Oversampling changes the latency: never by a stray turn of the wheel. Bypass is no part of the sound. */
void testLatencyAndBypass()
{
    std::cout << "  the wheel over Oversampling; Bypass over presets and A / B\n";
    Window w;
    auto* quality = w.find (ids::quality);
    auto* character = w.find (ids::character);
    check (quality != nullptr && character != nullptr, "both menus are there");
    if (quality == nullptr || character == nullptr) return;
    w.set (ids::quality, 1.0f);
    w.set (ids::character, 1.0f);
    for (auto* c : { quality, character }) wheel (*c, c->getLocalBounds().toFloat().getCentre(), 1);
    check (std::abs (w.plain (ids::quality) - 1.0f) < 0.01f, "the wheel leaves Oversampling alone");
    check (std::abs (w.plain (ids::character)) < 0.01f, "and turns Character");

    for (const float on : { 1.0f, 0.0f })
    {
        w.set (ids::bypass, on);
        w.p.presets.loadPreset (2);
        check (std::abs (w.plain (ids::bypass) - on) < 0.01f, juce::String ("a preset leaves Bypass ") + (on > 0.5f ? "on" : "off"));
        w.p.ab.select (1);
        st::pumpMessages (0.01);
        w.set (ids::bypass, 1.0f - on);
        w.p.ab.select (0);
        st::pumpMessages (0.01);
        check (std::abs (w.plain (ids::bypass) - 1.0f + on) < 0.01f, "A / B leave it as it is");
        w.p.ab.select (1);
        st::pumpMessages (0.01);
        w.p.ab.select (0);
    }
}

void testControls()
{
    std::cout << "  knobs and chips\n";
    Window w;
    for (auto& [id, px, want] : { std::tuple { ids::threshold, 60.0f, 6.0f }, { ids::outputGain, 48.0f, 4.8f }, { ids::inputGain, 48.0f, 4.8f } })
    {
        auto* k = dynamic_cast<st::Knob*> (w.find (id));
        check (k != nullptr, id + " has a knob");
        if (k == nullptr) continue;
        w.set (id, id == ids::threshold ? -30.0f : 0.0f);
        const float from = w.plain (id);
        drag (*k, k->getDialBounds().getCentre(), { 0.0f, -px });
        check (w.plain (id) - from > 0.0f && w.plain (id) - from <= want + 0.05f, id + ": " + juce::String (px, 0) + " px are " + juce::String (w.plain (id) - from, 2) + " dB, never more than 0.1 a pixel");
    }

    // the release goes on below 5 ms on the same knob, and comes back
    auto* release = dynamic_cast<st::Knob*> (w.find (ids::release));
    check (release != nullptr, "Release has a knob");
    if (release != nullptr)
    {
        w.set (ids::release, 12.0f);
        w.frames();
        w.fresh();
        drag (*release, release->getDialBounds().getCentre(), { 0.0f, 480.0f });
        check (std::abs (w.plain (ids::release) - 5.0f) < 0.01f && std::abs (w.plain (ids::releaseFast) - 0.1f) < 0.001f && std::abs (w.p.getCompSettings().releaseMs - 0.1f) < 0.001f,
               "dragged all the way down it is 0.1 ms (" + juce::String (w.p.getCompSettings().releaseMs, 3) + ")");
        check (release->getValueText().startsWith ("0.1"), "and says so (" + release->getValueText() + ")");
        check (w.undoSteps() == 1 && std::abs (w.plain (ids::release) - 12.0f) < 0.05f && std::abs (w.plain (ids::releaseFast) - 5.0f) < 0.001f, "which is one undo step");
        for (auto& [text, main, low] : { std::tuple { "0.4 ms", 5.0f, 0.4f }, { "2", 5.0f, 2.0f }, { "5", 5.0f, 5.0f }, { "60 ms", 60.0f, 5.0f } })
        {
            st::testing::doubleClick (*release, release->getDialBounds().getCentre());
            auto* field = st::testing::openField (*release);
            check (field != nullptr, "the release can be typed");
            if (field == nullptr) break;
            field->setText (text, false);
            if (field->onReturnKey) field->onReturnKey();
            check (std::abs (w.plain (ids::release) - main) < 0.05f && std::abs (w.plain (ids::releaseFast) - low) < 0.005f,
                   juce::String (text) + " typed is " + juce::String (w.plain (ids::release), 2) + " and " + juce::String (w.plain (ids::releaseFast), 2) + " ms");
        }
        st::testing::click (*release, release->getDialBounds().getCentre(), juce::ModifierKeys::commandModifier);
        check (std::abs (w.plain (ids::releaseFast) - 5.0f) < 0.001f, "a reset leaves nothing below 5 ms");
    }

    // Delta: a click switches, pressing and holding listens until it is let go; Auto Gain
    auto* delta = w.find (ids::delta);
    auto* autoGain = w.find (ids::autoGain);
    check (delta != nullptr && autoGain != nullptr, "Delta and Auto Gain have a chip");
    if (delta == nullptr || autoGain == nullptr) return;
    const auto centre = delta->getLocalBounds().toFloat().getCentre();
    st::testing::click (*delta, centre);
    check (w.plain (ids::delta) > 0.5f, "a click switches Delta on");
    st::testing::click (*delta, centre);
    check (w.plain (ids::delta) < 0.5f, "and off");
    delta->mouseDown (mouseEvent (*delta, centre));
    st::pumpMessages (0.6);
    check (w.plain (ids::delta) > 0.5f, "pressed and held it is on");
    delta->mouseUp (mouseEvent (*delta, centre));
    check (w.plain (ids::delta) < 0.5f, "until it is let go");

    w.set (ids::autoGain, 0.0f);
    w.set (ids::autoGainMode, 0.0f);
    st::testing::click (*autoGain, autoGain->getLocalBounds().toFloat().getCentre());
    check (w.plain (ids::autoGain) > 0.5f && w.plain (ids::autoGainMode) > 0.5f, "Auto Gain switched on measures");

    // its menu stays open when the window closes
    juce::PopupMenu menu;
    autoGain->extendContextMenu (menu);
    w.ed.reset();
    for (juce::PopupMenu::MenuItemIterator it (menu, true); it.next();)
        if (const auto& item = it.getItem(); item.text == "Estimate from the curve" && item.action) item.action();
    check (w.plain (ids::autoGainMode) < 0.5f, "its menu chooses the estimate, also after the window has closed");
}

/** The window closes while something is held: every gesture ends, and what was only listened to is off again. */
void testClosedWhileHeld()
{
    std::cout << "  closed while something is held\n";
    struct Gestures : juce::AudioProcessorParameter::Listener
    {
        int open = 0;
        void parameterValueChanged (int, float) override {}
        void parameterGestureChanged (int, bool begins) override { open += begins ? 1 : -1; }
    };
    static const char* const names[] = { "a knob", "Release", "Delta", "the threshold's handle", "the side chain's handle" };
    for (int what = 0; what < 5; ++what)
    {
        Window w;
        w.set (ids::scHighPass, 100.0f);
        w.frames (60);
        Gestures g;
        for (auto* q : w.p.getParameters()) q->addListener (&g);
        juce::Component* c = what == 0 ? w.find (ids::ratio) : what == 1 ? w.find (ids::release) : w.find (ids::delta);
        juce::Point<float> at = c->getLocalBounds().toFloat().getCentre();
        if (what == 3) { c = &w.e->getHistory(); at = w.e->getHistory().handleBounds().getCentre(); }
        if (what == 4) { c = &w.e->getSpectrum(); at = findHandle (w.e->getSpectrum()); }
        c->mouseDown (mouseEvent (*c, at));
        const int held = g.open;
        w.ed.reset();
        check (held > 0 && g.open == 0, juce::String (names[what]) + ": " + juce::String (held) + " gestures while held, " + juce::String (g.open) + " afterwards");
        check (w.plain (ids::delta) < 0.5f, juce::String (names[what]) + ": Delta is off");
        for (auto* q : w.p.getParameters()) q->removeListener (&g);
    }
}

/** The wheel as it comes from the system: a handle stays in hand while it moves away from under the resting mouse. */
void testWheel()
{
    std::cout << "  the wheel under a resting mouse\n";
    Window w;
    w.set (ids::scHighPass, 60.0f);
    w.ed->setVisible (true);
    w.ed->addToDesktop (juce::ComponentPeer::windowIsTemporary);
    st::pumpMessages (0.06);
    w.frames (60);
    auto turn = [&w] (juce::Component& c, juce::Point<float> at, int notches, int mods = 0) { st::testing::turnWheel (c, at, notches, [&w] { st::pumpMessages (0.005); w.frames (2); }, mods); };
    auto& h = w.e->getHistory();
    auto& s = w.e->getSpectrum();
    h.setRangeDb (24.0f);
    for (const int mods : { 0, shift })
    {
        const float part = mods == 0 ? 1.0f : 0.25f;
        w.set (ids::threshold, -20.0f);
        w.set (ids::scHighPass, 60.0f);
        w.frames (60);
        const float highPass = w.p.param (ids::scHighPass).getValue();
        turn (h, h.handleBounds().getCentre(), 60, mods);
        check (std::abs (w.plain (ids::threshold) + 20.0f - 12.0f * part) < 0.03f && juce::exactlyEqual (w.p.param (ids::scHighPass).getValue(), highPass),
               "60 notches on the threshold are " + juce::String (12.0f * part, 0) + " dB: " + juce::String (w.plain (ids::threshold) + 20.0f, 2));
        const float threshold = w.plain (ids::threshold);
        turn (s, findHandle (s), 60, mods);
        check (std::abs (w.p.param (ids::scHighPass).getValue() - highPass - 0.3f * part) < 0.004f && juce::exactlyEqual (w.plain (ids::threshold), threshold),
               "60 on the side chain's handle right after it are " + juce::String (30.0f * part, 1) + " % of its range: " + juce::String (100.0f * (w.p.param (ids::scHighPass).getValue() - highPass), 2));
        turn (h, h.handleBounds().getCentre(), 5, mods);
        check (std::abs (w.plain (ids::threshold) - threshold - part) < 0.02f, "and back on the threshold it is that again: " + juce::String (w.plain (ids::threshold) - threshold, 2));
    }
    w.ed->removeFromDesktop();
}

/** A text field that is only looked at, or emptied. */
void testUntouchedFields()
{
    std::cout << "  text fields left as they are\n";
    Window w;
    const int tried = st::testing::checkUntouchedFields (*w.ed, check);
    check (tried > 8, juce::String (tried) + " values have a text field");
}

/** The card in the Multiview: the same release, the same steps. */
void testCard()
{
    std::cout << "  the card\n";
    StDcProcessor p;
    p.setPlayConfigDetails (2, 2, 48000.0, 512);
    DcStrip strip (p);
    strip.setSize (600, DcStrip::openHeight);
    strip.tick (1.0 / 60.0);
    st::Knob* release = nullptr;
    for (int i = 0; auto* k = strip.getKnob (i); ++i) if (k->getParameter().paramID == ids::release) release = k;
    check (release != nullptr, "the card has a Release");
    if (release == nullptr) return;
    drag (*release, release->getDialBounds().getCentre(), { 0.0f, 480.0f });
    check (std::abs (p.getCompSettings().releaseMs - 0.1f) < 0.001f, "which goes down to 0.1 ms as well (" + juce::String (p.getCompSettings().releaseMs, 2) + ")");
}
}

int runFeelTests (int& numChecks)
{
    std::cout << "Feel\n";
    checks = failures = 0;
    testDisplays();
    testHandles();
    testLatencyAndBypass();
    testControls();
    testClosedWhileHeld();
    testWheel();
    testUntouchedFields();
    testCard();
    numChecks += checks;
    return failures;
}
