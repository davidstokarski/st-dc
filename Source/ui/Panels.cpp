#include "Panels.h"

namespace stdc
{

namespace
{
    // the arc of the part wheel: degrees from 12 o'clock, px from the centre of the dial
    constexpr float wheelRadius = 120.0f, bandWidth = 40.8f, lightRadius = 17.6f, glyphSize = 20.0f;
    constexpr float firstPart = -57.0f, partStep = 19.0f, bandEnd = 66.0f;
    constexpr float nameBaseline = 24.8f;

    const juce::PathStrokeType roundStroke (float width)
    {
        return { width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded };
    }
}

//==============================================================================
PartWheel::Part::Part (PartWheel& w, int i) : wheel (w), index (i)
{
    setTitle (getRoleInfo (i).name);
    setTooltip (juce::String ("Drum part: picks the compression engine built for it and loads a starting point (undo with ") + st::platform::kCmdKey + "-Z)");
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setWantsKeyboardFocus (true);
    setMouseClickGrabsKeyboardFocus (false);   // a click leaves the keyboard to the host
}

void PartWheel::Part::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu()) st::showMenu (wheel.buildMenu (index), &wheel, {}, true);
    else wheel.select (index);
}

bool PartWheel::Part::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey) { wheel.select (index); return true; }
    const int step = key == juce::KeyPress::rightKey ? 1 : (key == juce::KeyPress::leftKey ? -1 : 0);
    if (step == 0) return false;
    wheel.parts[(size_t) juce::jlimit (0, kNumRoles - 1, index + step)]->grabKeyboardFocus();
    return true;
}

std::unique_ptr<juce::AccessibilityHandler> PartWheel::Part::createAccessibilityHandler()
{
    struct Handler : public juce::AccessibilityHandler
    {
        explicit Handler (Part& p)
            : juce::AccessibilityHandler (p, juce::AccessibilityRole::radioButton,
                                          juce::AccessibilityActions().addAction (juce::AccessibilityActionType::press, [&p] { p.wheel.select (p.index); })
                                                                      .addAction (juce::AccessibilityActionType::toggle, [&p] { p.wheel.select (p.index); })
                                                                      .addAction (juce::AccessibilityActionType::showMenu, [&p] { st::showMenu (p.wheel.buildMenu (p.index), &p.wheel, {}, true); })),
              part (p) {}
        juce::AccessibleState getCurrentState() const override
        {
            const auto state = juce::AccessibilityHandler::getCurrentState().withCheckable();
            return part.wheel.proc.getRole() == part.index ? state.withChecked() : state;
        }
        Part& part;
    };
    return std::make_unique<Handler> (*this);
}

//==============================================================================
PartWheel::PartWheel (StDcProcessor& p) : proc (p)
{
    setTitle ("Drum part");
    setFocusContainerType (FocusContainerType::focusContainer);
    setBufferedToImage (true);

    const float end = juce::degreesToRadians (bandEnd);
    juce::Path arc;
    arc.addCentredArc (centreX, centreY, wheelRadius, wheelRadius, 0.0f, -end, end, true);
    roundStroke (bandWidth + 1.6f).createStrokedPath (band, arc, {}, 4.0f);

    role = shown = before = proc.getRole();
    lit.snap ((float) role);
    nameFade.snap (1.0f);
    for (int i = 0; i < kNumRoles; ++i)
    {
        parts[(size_t) i] = std::make_unique<Part> (*this, i);
        addAndMakeVisible (*parts[(size_t) i]);
    }
}

std::unique_ptr<juce::AccessibilityHandler> PartWheel::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler> (*this, juce::AccessibilityRole::group);
}

void PartWheel::resized()
{
    for (auto& p : parts) p->setBounds (getLocalBounds());   // each takes the mouse on its stretch of the band only
}

juce::Point<float> PartWheel::getPartCentre (float index) const
{
    return juce::Point<float> (centreX, centreY).getPointOnCircumference (wheelRadius, juce::degreesToRadians (firstPart + partStep * index));
}

int PartWheel::partAt (juce::Point<float> p) const
{
    if (! band.contains (p)) return -1;
    const float degrees = juce::radiansToDegrees (juce::Point<float> (centreX, centreY).getAngleToPoint (p));
    return juce::jlimit (0, kNumRoles - 1, juce::roundToInt ((degrees - firstPart) / partStep));
}

juce::Rectangle<int> PartWheel::around (float index, float radius) const
{
    return juce::Rectangle<float> (2.0f * radius, 2.0f * radius).withCentre (getPartCentre (index)).expanded (1.5f).getSmallestIntegerContainer();
}

juce::Rectangle<int> PartWheel::nameArea() const
{
    return juce::Rectangle<int> (110, 24).withCentre ({ juce::roundToInt (centreX), juce::roundToInt (nameBaseline - 5.0f) });
}

void PartWheel::tick (double dt)
{
    // follows clicks, automation, undo and presets alike
    if (const int now = proc.getRole(); now != role)
    {
        for (const int i : { role, now })
            if (auto* handler = parts[(size_t) i]->getAccessibilityHandler())
                handler->notifyAccessibilityEvent (juce::AccessibilityEvent::valueChanged);
        role = now;
    }

    lit.setTarget ((float) role);
    if (const float from = lit.current; ! juce::exactlyEqual (from, lit.target))
    {
        std::array<float, (size_t) kNumRoles> was;
        for (int i = 0; i < kNumRoles; ++i) was[(size_t) i] = closeness (i);
        lit.tick (dt, 16.0f);
        repaint (around (from, lightRadius));
        repaint (around (lit.current, lightRadius));
        for (int i = 0; i < kNumRoles; ++i)
            if (! juce::exactlyEqual (was[(size_t) i], closeness (i))) repaint (around ((float) i, glyphSize * 0.5f));
    }

    int pointed = hover;
    for (int i = 0; i < kNumRoles; ++i)
    {
        if (pointed < 0 && parts[(size_t) i]->hasKeyboardFocus (false)) pointed = i;
        auto& b = bright[(size_t) i];
        b.setTarget (i == pointed ? 1.0f : 0.0f);
        if (juce::exactlyEqual (b.current, b.target)) continue;
        b.tick (dt, 22.0f);
        repaint (around ((float) i, glyphSize * 0.5f));
    }

    if (const int wanted = pointed >= 0 ? pointed : role; wanted != shown)
    {
        before = shown;
        shown = wanted;
        nameFade.snap (0.0f);
        nameFade.setTarget (1.0f);
    }
    if (nameFade.current < 1.0f)
    {
        nameFade.tick (dt, 18.0f);
        repaint (nameArea());
    }
}

void PartWheel::renderBase (float scale)
{
    baseScale = scale;
    base = juce::Image (juce::Image::ARGB, juce::roundToInt ((float) width * scale), juce::roundToInt ((float) height * scale), true);
    juce::Graphics g (base);
    g.addTransform (juce::AffineTransform::scale (scale));

    const auto& t = st::Theme::get();
    const float end = juce::degreesToRadians (bandEnd);
    juce::Path arc, inner;
    arc.addCentredArc (centreX, centreY, wheelRadius, wheelRadius, 0.0f, -end, end, true);
    roundStroke (bandWidth).createStrokedPath (inner, arc, {}, 4.0f);

    juce::DropShadow (t.silkWell.withAlpha (0.6f), 22, { 0, 8 }).drawForPath (g, band);
    g.setColour (t.silkWell.withAlpha (0.55f));
    g.fillPath (band);
    g.setColour (juce::Colours::white.withAlpha (0.17f));
    g.fillPath (band);
    g.setColour (t.bg2.interpolatedWith (t.bg3, 0.3f).withAlpha (0.97f));
    g.fillPath (inner);
}

void PartWheel::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const float scale = juce::jmax (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    if (base.isNull() || std::abs (scale - baseScale) > 0.01f) renderBase (scale);
    g.drawImage (base, getLocalBounds().toFloat());

    // the light behind the selected part (glides)
    const auto light = juce::Rectangle<float> (2.0f * lightRadius, 2.0f * lightRadius).withCentre (getPartCentre (lit.current));
    g.setColour (t.accent.withAlpha (0.2f));
    g.fillEllipse (light);
    g.setColour (t.accent.withAlpha (0.65f));
    g.drawEllipse (light, 1.12f);

    const auto selected = t.accent.interpolatedWith (juce::Colours::white, 0.3f);
    for (int i = 0; i < kNumRoles; ++i)
    {
        const auto area = juce::Rectangle<float> (glyphSize, glyphSize).withCentre (getPartCentre ((float) i));
        if (! g.clipRegionIntersects (area.expanded (1.0f).getSmallestIntegerContainer())) continue;
        const float on = closeness (i);
        const auto quiet = t.silkInkQuiet.interpolatedWith (t.text, bright[(size_t) i].current);
        style::drawRoleGlyph (g, i, area, quiet.interpolatedWith (selected, on), 1.08f + 0.28f * on);
    }

    if (! g.clipRegionIntersects (nameArea())) return;
    auto name = [&] (int part, float alpha)
    {
        if (alpha < 0.01f) return;
        const auto font = st::fonts::semibold (14.5f);
        const juce::String text (getRoleInfo (part).name);
        juce::GlyphArrangement ga;
        ga.addLineOfText (font, text, centreX - st::fonts::stringWidth (font, text) * 0.5f, nameBaseline);
        juce::Path p;
        ga.createPath (p);
        g.setColour (t.bg1.withAlpha (alpha));          // a dark edge, so it reads on the levels behind it
        g.strokePath (p, roundStroke (3.2f));
        g.setColour (t.text.withAlpha (alpha));
        g.fillPath (p);
    };
    name (before, 1.0f - nameFade.current);
    name (shown, nameFade.current);
}

juce::PopupMenu PartWheel::buildMenu (int part) const
{
    // (the actions may run after the editor is gone, so they hold the processor, not this)
    auto& target = proc;
    juce::PopupMenu m;
    m.addSectionHeader (getRoleInfo (part).name);
    m.addItem (juce::PopupMenu::Item ("Select and load starting point").setAction ([&target, part] { target.selectRole (part); }));
    m.addItem (juce::PopupMenu::Item ("Select, keep current settings").setAction ([&target, part]
    {
        auto& p = target.param (ids::role);
        target.undoManager.beginNewTransaction ("Drum part");
        p.beginChangeGesture();
        p.setValueNotifyingHost (p.convertTo0to1 ((float) part));
        p.endChangeGesture();
    }));
    return m;
}

//==============================================================================
PanelKnob::PanelKnob (juce::RangedAudioParameter& p, juce::UndoManager* um, const juce::String& label)
    : st::Knob (p, um, label), caption (label)
{
}

void PanelKnob::place (float centreX, float centreY, int width)
{
    const int top = (int) std::floor (centreY - radius - 3.0f), x = juce::roundToInt (centreX - (float) width * 0.5f);
    centre = { centreX - (float) x, centreY - (float) top };
    setBounds (x, top, width, juce::roundToInt (centre.y + captionDrop + (float) captionHeight * 0.5f));
    repaint();
}

void PanelKnob::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const bool hot = isShowingValue();
    style::paintKnobFace (g, centre, radius, hot ? 0.045f : 0.0f);

    const float r = radius - 4.0f, angle = style::knobAngle (getDialPosition());
    g.setColour (t.accent);
    if (fromCentre && std::abs (angle) < 0.01f)
    {
        juce::Path mark;
        style::addRadial (mark, centre, 0.0f, radius - 5.6f, radius - 2.8f);
        g.strokePath (mark, juce::PathStrokeType (2.24f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    else
        style::strokeArc (g, centre, r, fromCentre ? 0.0f : -style::knobTravel, angle, 2.24f);

    g.setColour (hot ? t.text : t.silkInk);
    style::textOn (g, hot ? getValueText() : caption, st::fonts::semibold (12.4f), centre.x, centre.y + captionDrop + 3.6f);
}

//==============================================================================
ThresholdDial::ThresholdDial (StDcProcessor& p)
    : st::Knob (p.param (ids::threshold), &p.undoManager, "Threshold"), live (p.getEngine().history)
{
}

bool ThresholdDial::hitTest (int x, int y)
{
    return middle().getDistanceFrom ({ (float) x, (float) y }) <= outerRadius;
}

void ThresholdDial::childBoundsChanged (juce::Component* child)
{
    // the text field for typing a value opens over the number (st::Knob puts it at the bottom edge)
    const auto place = juce::Rectangle<int> (84, 26).withCentre ({ size / 2, juce::roundToInt (centreY - 3.0f) });
    if (child != nullptr && child->getBounds() != place) child->setBounds (place);
}

void ThresholdDial::addTick (juce::Path& p, int i) const
{
    style::addRadial (p, middle(), style::knobAngle ((float) i / (float) (numTicks - 1)), 59.2f, i % 12 == 0 ? 69.6f : 65.6f);
}

juce::Rectangle<int> ThresholdDial::tickArea (int first, int last) const
{
    juce::Path p;
    for (int i = juce::jmax (0, first); i <= juce::jmin (numTicks - 1, last); ++i) addTick (p, i);
    return p.getBounds().expanded (2.0f).getSmallestIntegerContainer();
}

void ThresholdDial::tick (double dt)
{
    live.update (dt, 0.2f);   // (as in the spectrum, so both readings agree)
    const float db = live.grDb;

    // tick i lights at i / 72 of the scale; none at rest
    const float scaled = juce::jlimit (0.0f, 1.0f, std::abs (db) / fullScaleDb) * (float) (numTicks - 1);
    const float now = std::abs (db) < 0.02f ? 0.0f : juce::jmin ((float) numTicks, scaled + juce::jmin (1.0f, scaled));
    if (std::abs (now - lit) > 0.04f || (now <= 0.0f && lit > 0.0f))
    {
        repaint (tickArea ((int) std::floor (juce::jmin (lit, now)), (int) std::ceil (juce::jmax (lit, now))));
        lit = now;
    }

    // the number changes 12 times a second at most, so it can be read
    sinceText += dt;
    if (sinceText < 1.0 / 12.0) return;
    const auto text = "GR " + juce::String (std::abs (db), 1);
    if (text == liveText) return;
    sinceText = 0.0;
    liveText = text;
    repaint (textArea());
}

void ThresholdDial::renderBase (float scale)
{
    baseScale = scale;
    const int px = juce::roundToInt ((float) size * scale);
    base = juce::Image (juce::Image::ARGB, px, px, true);
    juce::Graphics g (base);
    g.addTransform (juce::AffineTransform::scale (scale));

    const auto c = middle();
    const auto disc = juce::Rectangle<float> (2.0f * outerRadius, 2.0f * outerRadius).withCentre (c);
    juce::Path outline;
    outline.addEllipse (disc);
    juce::DropShadow (juce::Colours::black.withAlpha (0.6f), juce::roundToInt (22.0f), { 0, 8 }).drawForPath (g, outline);
    g.setColour (style::dialWell());
    g.fillEllipse (disc);
    g.setColour (juce::Colours::white.withAlpha (0.14f));
    g.drawEllipse (disc, 0.8f);

    juce::Path ticks;
    for (int i = 0; i < numTicks; ++i) addTick (ticks, i);
    g.setColour (style::dialTick());
    g.strokePath (ticks, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    style::paintKnobFace (g, c, 54.4f);
}

void ThresholdDial::paint (juce::Graphics& g)
{
    const auto value = getParameter().getCurrentValueAsText();
    still.draw (g, *this, getLocalBounds(), { value, getNormalised(), isShowingValue(), getNumChildComponents() > 0 }, [&] (juce::Graphics& p) { paintStill (p, value); });

    // the ring
    const juce::PathStrokeType tickStroke (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
    const auto gainColour = style::grColour();
    if (const int whole = (int) lit; lit > 0.0f)
    {
        juce::Path on, next;
        for (int i = 0; i < whole; ++i) addTick (on, i);
        g.setColour (gainColour);
        g.strokePath (on, tickStroke);
        if (whole < numTicks)
        {
            addTick (next, whole);
            g.setColour (gainColour.withAlpha (lit - (float) whole));
            g.strokePath (next, tickStroke);
        }
    }
    stillText.draw (g, *this, textArea(), liveText, [&] (juce::Graphics& p)
    {
        p.setColour (gainColour);
        style::textOn (p, liveText, st::fonts::semibold (11.6f), middle().x, middle().y + 56.8f);
    });
}

/** The dial itself with its value: the ring and its number touch none of that. */
void ThresholdDial::paintStill (juce::Graphics& g, const juce::String& value)
{
    const auto& t = st::Theme::get();
    const float scale = juce::jmax (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    if (base.isNull() || std::abs (scale - baseScale) > 0.01f) renderBase (scale);
    g.drawImage (base, getLocalBounds().toFloat());

    const auto c = middle();
    if (isShowingValue())
    {
        g.setColour (juce::Colours::white.withAlpha (0.03f));
        g.fillEllipse (juce::Rectangle<float> (108.0f, 108.0f).withCentre (c));
    }
    const float angle = style::knobAngle (getNormalised());
    g.setColour (t.accent);
    style::strokeArc (g, c, 47.2f, -style::knobTravel, angle, 3.52f);
    juce::Path mark;
    style::addRadial (mark, c, angle, 43.2f, 51.2f);
    g.setColour (t.silkMark);
    g.strokePath (mark, juce::PathStrokeType (2.08f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    if (getNumChildComponents() == 0)   // not while a value is being typed
    {
        g.setColour (t.text);
        style::textOn (g, value.upToFirstOccurrenceOf (" ", false, false), st::fonts::semibold (29.0f), c.x, c.y + 5.6f);
    }
    g.setColour (t.textDim);
    style::textOn (g, "Threshold", st::fonts::medium (12.1f), c.x, c.y + 22.4f);
}

//==============================================================================
ControlBar::ControlBar (StDcProcessor& p) : proc (p)
{
    const auto& t = st::Theme::get();
    auto* um = &proc.undoManager;

    addAndMakeVisible (left);
    addAndMakeVisible (right);
    {
        auto d = std::make_unique<ThresholdDial> (proc);
        dial = d.get();
        dial->setTooltip ("Level where compression starts (also draggable in the display). The ring shows the live gain reduction.");
        addAndMakeVisible (*dial);
        knobs.push_back (std::move (d));
    }
    knob (left, ids::inputGain, "Input", "Input gain into the compressor (the Mix dry signal gets it too)").setFromCentre (true);
    knob (left, ids::ratio, "Ratio", "How hard levels above the threshold are reduced");
    knob (left, ids::knee, "Knee", "Width of the soft transition around the threshold");
    knob (left, ids::range, "Range", "Maximum gain reduction");
    knob (left, ids::attack, "Attack", "How fast gain reduction starts. Longer lets more of the hit through.");
    knob (left, ids::release, "Release", "How fast gain reduction recovers. Below about 5 ms it follows single cycles of the lows and distorts.").setLowerRange (&proc.param (ids::releaseFast));
    knob (right, ids::drive, "Drive", "Saturation after compression (pick the character above)");
    knob (right, ids::mix, "Mix", "Parallel compression: blend of dry and compressed signal (latency aligned)");
    knob (right, ids::outputGain, "Output", "Output gain").setFromCentre (true);
    knob (right, ids::stereoLink, "Link", "Stereo link: 100% = one gain for both sides").getResetValue = [] { return 50.0f; };      // as a new instance
    knob (right, ids::scHighPass, "SC HPF", "Side-chain high-pass: the detector ignores the lows (less kick pumping)");

    engine = std::make_unique<st::Dropdown> (proc.param (ids::engine), um);
    engine->setGreyStyle (true);
    engine->setTooltip ("Engine: By Drum Part follows the selected part; or pick any engine for this part");
    engine->buildMenu = [] (int current)
    {
        juce::PopupMenu m;
        m.addItem (juce::PopupMenu::Item ("By Drum Part").setID (1).setTicked (current == 0));
        m.addSectionHeader ("Engine");
        for (int i = 0; i < kNumAlgorithms; ++i)
        {
            const auto& a = getAlgorithmInfo (i);
            m.addItem (juce::PopupMenu::Item (juce::String (a.name) + juce::String (juce::CharPointer_UTF8 ("  \xe2\x80\x94  ")) + a.character)
                           .setID (i + 2).setTicked (current == i + 1));
        }
        return m;
    };
    character = std::make_unique<st::Dropdown> (proc.param (ids::character), um);
    character->setGreyStyle (true);
    character->setTooltip ("Saturation character: Tube (even harmonics), Tape (soft, darker), Transformer (thick low end)");

    autoRelease = std::make_unique<st::ToggleChip> (proc.param (ids::autoRelease), um, "Auto", t.accent2);
    autoRelease->setGreyStyle (true);
    autoRelease->setTooltip ("Programme-dependent release: short hits recover fast, sustained compression slowly");
    external = std::make_unique<st::ToggleChip> (proc.param (ids::scExternal), um, "External", t.accent2);
    external->setGreyStyle (true);
    external->setTooltip ("Detect on the side-chain input (e.g. duck the reverb from the dry drums)");

    setInterceptsMouseClicks (false, true);   // between and above the panels the display and the part wheel get the mouse
    left.addAndMakeVisible (*engine);
    left.addAndMakeVisible (*autoRelease);
    for (juce::Component* c : { (juce::Component*) character.get(), (juce::Component*) &autoGain, (juce::Component*) external.get() })
        right.addAndMakeVisible (c);
}

PanelKnob& ControlBar::knob (Side& side, const juce::String& id, const char* label, const char* tip)
{
    auto k = std::make_unique<PanelKnob> (proc.param (id), &proc.undoManager, label);
    auto& ref = *k;
    ref.setTooltip (tip);
    side.addAndMakeVisible (ref);
    knobs.push_back (std::move (k));
    return ref;
}

void ControlBar::forgetPictures()
{
    dial->forgetPictures();
    left.repaint();
    right.repaint();
}

st::Knob* ControlBar::getKnob (const juce::String& id) const
{
    for (auto& k : knobs)
        if (k->getParameter().getParameterID() == id) return k.get();
    return nullptr;
}

void ControlBar::resized()
{
    dial->setBounds ((getWidth() - ThresholdDial::size) / 2, 0, ThresholdDial::size, ThresholdDial::size);
    left.setBounds (getGlassBounds (0));
    right.setBounds (getGlassBounds (1));

    auto at = [this] (const juce::String& id, float x) { static_cast<PanelKnob*> (getKnob (id))->place (x, 69.0f, 60); };
    constexpr int tabY = 10, tabH = 21;

    at (ids::inputGain, 36.8f);
    engine->setBounds (86, tabY, 161, tabH);
    at (ids::ratio, 107.2f);
    at (ids::knee, 166.4f);
    at (ids::range, 225.6f);
    at (ids::attack, 297.6f);
    autoRelease->setBounds (340, tabY, 46, tabH);
    at (ids::release, 363.2f);
    left.dividers = { 72.0f, 260.8f };

    character->setBounds (88, tabY, 102, tabH);
    at (ids::drive, 131.6f);
    at (ids::mix, 205.2f);
    autoGain.setBounds (242, tabY, 73, tabH);
    at (ids::outputGain, 278.8f);
    right.dividers = { 328.4f };
    external->setBounds (378, tabY, 69, tabH);
    at (ids::stereoLink, 376.4f);
    at (ids::scHighPass, 448.4f);
}

ControlBar::AutoGainChip::AutoGainChip (StDcProcessor& p) : st::ToggleChip (p.param (ids::autoGain), &p.undoManager, "Auto Gain", st::Theme::get().accent2), proc (p)
{
    setGreyStyle (true);
    extendContextMenu = [this] (juce::PopupMenu& m)
    {
        // (the action may run after the editor is gone)
        const int mode = juce::roundToInt (proc.apvts.getRawParameterValue (ids::autoGainMode)->load());
        for (const auto& [value, text] : { std::pair<AutoGain, const char*> { AutoGain::measured, "Measure the loudness" }, { AutoGain::curve, "Estimate from the curve" } })
            m.addItem (juce::PopupMenu::Item (text).setTicked (mode == (int) value).setAction ([&target = proc, v = value] { target.setAutoGainMode (v); }));
        m.addSeparator();
    };
}

void ControlBar::AutoGainChip::mouseUp (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu()) { st::ToggleChip::mouseUp (e); return; }
    if (getLocalBounds().contains (e.getPosition())) proc.setAutoGain (! isOn());
}

/** The make-up gain it adds right now, in its tooltip. */
void ControlBar::AutoGainChip::showGain()
{
    const bool measured = proc.apvts.getRawParameterValue (ids::autoGainMode)->load() > 0.5f;
    const int tenths = isOn() ? juce::roundToInt (proc.getEngine().makeupDb.load() * 10.0f) : 9999;
    if (const int now = 2 * tenths + (measured ? 1 : 0); now == std::exchange (shown, now)) return;
    setTooltip (juce::String (measured ? "Make-up gain by measured loudness: as loud as the input, to compare honestly." : "Make-up gain estimated from threshold, ratio, knee and drive. Right-click to measure it instead.")
                + (isOn() ? " Now " + st::card::signedText ((float) tenths * 0.1f) + " dB." : juce::String()));
}

void ControlBar::Side::paint (juce::Graphics& g)
{
    for (const float x : dividers)
        st::paint::fadedLine (g, { x, 22.0f }, { x, 106.0f }, juce::Colours::white.withAlpha (0.10f), 0.8f, 0.2f);
}

//==============================================================================
FooterBar::FooterBar (StDcProcessor& p)
    : quality (p.param (ids::quality), &p.undoManager),
      delta (p.param (ids::delta), &p.undoManager, "Delta"),
      bypass (p.param (ids::bypass), &p.undoManager, "Bypass")
{
    quality.setFlatStyle (true);
    quality.setCaption ("Oversampling");
    quality.setTakesWheel (false);      // it changes the latency
    quality.setTooltip ("Oversampling for the colour stage: less aliasing from Drive / FET distortion, adds latency");
    delta.setPressAndHold (true);
    delta.setTooltip ("Delta: hear only what compression takes away, without Drive and make-up gain. Click to switch it, or press and hold to listen until you let go.");
    bypass.setTooltip ("Bypass (latency compensated)");
    range.setDropdownArrow (true);
    speed.setDropdownArrow (true);

    range.onClick = [this]
    {
        juce::PopupMenu m;
        for (float r : { 24.0f, 48.0f, 72.0f })
            m.addItem (juce::PopupMenu::Item (juce::String ((int) r) + " dB").setTicked (std::abs (r - rangeDb) < 0.5f)
                           .setAction ([this, r] { setDisplay (r, seconds); if (onDisplayChanged) onDisplayChanged (rangeDb, seconds); }));
        st::showMenu (m, &range);
    };
    speed.onClick = [this]
    {
        juce::PopupMenu m;
        for (float s : { 2.0f, 4.0f, 8.0f, 16.0f })
            m.addItem (juce::PopupMenu::Item (juce::String ((int) s) + " s").setTicked (std::abs (s - seconds) < 0.1f)
                           .setAction ([this, s] { setDisplay (rangeDb, s); if (onDisplayChanged) onDisplayChanged (rangeDb, seconds); }));
        st::showMenu (m, &speed);
    };
    multi.onClick = [this] { if (onMultiView) onMultiView(); };

    for (juce::Component* c : { (juce::Component*) &quality, (juce::Component*) &range, (juce::Component*) &speed,
                                (juce::Component*) &multi, (juce::Component*) &delta, (juce::Component*) &bypass })
        addAndMakeVisible (c);
    refreshText();
}

void FooterBar::setDisplay (float r, float s)
{
    rangeDb = r;
    seconds = s;
    refreshText();
}

void FooterBar::refreshText()
{
    range.setButtonText (juce::String ((int) rangeDb) + " dB");
    range.setDimmedText ("Range  ");
    speed.setButtonText (juce::String ((int) seconds) + " s");
    speed.setDimmedText ("Time  ");
    repaint();
}

static constexpr float footerDividers[] = { 177.6f, 318.4f, 842.0f, 926.4f };

void FooterBar::paint (juce::Graphics& g)
{
    for (float x : footerDividers)
        st::paint::fadedLine (g, { x, 10.0f }, { x, 31.0f }, juce::Colours::white.withAlpha (0.09f), 0.8f, 0.2f);
}

void FooterBar::resized()
{
    const int h = getHeight() - 1;
    quality.setBounds (18, 1, 158, h);
    range.setBounds (184, 1, 134, h);
    speed.setBounds (323, 1, 108, h);
    multi.setBounds (698, 1, 140, h);
    delta.setBounds (847, 1, 75, h);
    bypass.setBounds (931, 1, 90, h);
}

FooterBar::TextLink::TextLink (const juce::String& text, const juce::String& tooltip) : juce::Button (text)
{
    setTooltip (tooltip);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void FooterBar::TextLink::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    const auto& t = st::Theme::get();
    g.setColour (highlighted || down ? t.text : t.silkInk);
    style::textOn (g, getButtonText(), st::fonts::semibold (14.0f), (float) getWidth() * 0.5f, (float) getHeight() * 0.5f + 4.2f);
}

FooterBar::LightChip::LightChip (juce::RangedAudioParameter& p, juce::UndoManager* um, const juce::String& text)
    : st::ToggleChip (p, um, text, st::Theme::get().accent), name (text)
{
    setFlatStyle (true);
}

void FooterBar::LightChip::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto font = st::fonts::semibold (14.0f);
    const float w = st::fonts::stringWidth (font, name), x = (float) getWidth() * 0.5f, y = (float) getHeight() * 0.5f;
    if (isOn())
    {
        g.setColour (t.accent);
        g.fillEllipse (juce::Rectangle<float> (4.8f, 4.8f).withCentre ({ x - w * 0.5f - 9.0f, y + 0.3f }));
    }
    g.setColour (isOn() ? t.accent.interpolatedWith (juce::Colours::white, 0.45f) : isMouseOver() ? t.text : t.silkInkQuiet);
    style::textOn (g, name, font, x, y + 4.2f);
}

} // namespace stdc
