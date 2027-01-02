#include "Strip.h"
#include "Style.h"

namespace stdc
{

DcStrip::DcStrip (StDcProcessor& p) : CardView (p), proc (p), history (p.getEngine().history) {}

void DcStrip::paintPicture (juce::Graphics& g, juce::Rectangle<float> r, Mode mode)
{
    const auto& t = st::Theme::get();
    const bool small = mode == Mode::small, open = mode == Mode::open, tall = r.getHeight() > 80.0f;
    const float reduction = juce::jmin (0.0f, history.gainDb());
    const auto live = style::grColour();

    if (! small)
    {
        // a bar per moment: the hit, and what is taken off its top
        const auto a = hitsArea (r);
        const int n = juce::jlimit (12, 60, juce::roundToInt (a.getWidth() / (open ? 7.0f : 5.0f)));
        history.steps (n, level, change);
        const float bottom = r.getY() + r.getHeight() * 0.8f, step = a.getWidth() / (float) (n - 1);
        juce::Path hits, taken;
        for (int i = 0; i < n; ++i)
        {
            const float x = a.getX() + step * (float) i, top = juce::jmin (bottom - 1.0f, yOf (juce::jmin (0.0f, level[(size_t) i]), r));
            hits.startNewSubPath (x, bottom);
            hits.lineTo (x, top);
            if (const float cut = juce::jmin (bottom - top, -change[(size_t) i] / rangeDb * r.getHeight() * 0.9f); cut > 1.0f && level[(size_t) i] > -rangeDb)
            {
                taken.startNewSubPath (x, top);
                taken.lineTo (x, top + cut);
            }
        }
        const juce::PathStrokeType stroke (open ? 2.8f : 2.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
        g.setColour (t.spectrum.withAlpha (0.45f));
        g.strokePath (hits, stroke);
        g.setColour (live);
        g.strokePath (taken, stroke);

        const float threshold = proc.param (ids::threshold).convertFrom0to1 (proc.param (ids::threshold).getValue()), y = juce::jmin (bottom, yOf (threshold, r));
        st::paint::fadedLine (g, { a.getX(), y }, { r.getRight() - (open ? 26.0f : 10.0f), y }, t.accent.withAlpha (0.7f), 1.1f, 0.1f);
        if (open) st::card::pill (g, { r.getRight() - 52.0f, y }, t.accent, true, true, activeHandle() == 0);
        if (a.getWidth() > 110.0f) st::card::text (g, getRoleInfo (proc.getRole()).name, a.getX() - 1.0f, r.getBottom() - 9.0f, 12.0f, t.text);
        st::card::text (g, st::card::signedText (reduction) + " dB", r.getRight() - (open ? 34.0f : 12.0f), r.getBottom() - 9.0f, 12.0f, live.interpolatedWith (juce::Colours::white, 0.35f),
                        juce::Justification::right);
    }

    const float radius = small ? (tall ? 28.0f : 15.0f) : 31.0f;
    const juce::Point<float> c (small ? r.getCentreX() : r.getX() + 48.0f, tall ? r.getY() + r.getHeight() * 0.6f : r.getBottom() - 19.0f);
    st::card::ring (g, c, radius, 0.0f, juce::jlimit (0.0f, 1.0f, -reduction / 20.0f), live);
    style::drawRoleGlyph (g, proc.getRole(), juce::Rectangle<float> (1.16f * radius, 1.16f * radius).withCentre (c), t.curve, 1.5f);
}

juce::Rectangle<float> DcStrip::partArea (int role, juce::Rectangle<float> heading) const
{
    const float step = juce::jmin (28.0f, heading.getWidth() / (float) kNumRoles);
    return { heading.getX() + step * (float) role, heading.getY() - 1.0f, step, 24.0f };
}

void DcStrip::paintHeading (juce::Graphics& g, juce::Rectangle<float> heading)
{
    const auto& t = st::Theme::get();
    for (int i = 0; i < kNumRoles; ++i)
    {
        const auto c = partArea (i, heading).getCentre();
        const bool on = i == proc.getRole();
        if (on)
        {
            g.setColour (t.silkMark.withAlpha (0.2f));
            g.fillEllipse (juce::Rectangle<float> (24.0f, 24.0f).withCentre (c));
        }
        style::drawRoleGlyph (g, i, juce::Rectangle<float> (15.0f, 15.0f).withCentre (c), on ? t.text : t.silkInkQuiet, 1.4f);
    }
}

bool DcStrip::headingPressed (juce::Point<float> at, juce::Rectangle<float> heading)
{
    for (int i = 0; i < kNumRoles; ++i)
        if (partArea (i, heading).contains (at))
        {
            if (i != proc.getRole()) proc.selectRole (i);
            return true;
        }
    return false;
}

st::CardView::Heading DcStrip::getHeading() const { return { getRoleInfo (proc.getRole()).name, {}, st::Theme::get().accent, {} }; }

std::vector<st::CardView::Handle> DcStrip::getHandles (juce::Rectangle<float> r) const
{
    auto& p = proc.param (ids::threshold);
    Handle h;
    h.area = juce::Rectangle<float> (42.0f, 22.0f).withCentre ({ r.getRight() - 52.0f, juce::jmin (r.getY() + r.getHeight() * 0.8f, yOf (p.convertFrom0to1 (p.getValue()), r)) });
    h.name = "Threshold";
    h.y = &p;
    h.yValue = [r] (float y) { return ((r.getY() - y) / r.getHeight() + 0.16f) / 0.62f * rangeDb; };
    return { h };
}

std::vector<st::CardView::KnobSpec> DcStrip::getKnobs() const
{
    auto db = [] (float v) { return st::card::signedText (v); };
    return { { &proc.param (ids::threshold), "Threshold", {}, false, db }, { &proc.param (ids::ratio), "Ratio" }, { &proc.param (ids::attack), "Attack" },
             { &proc.param (ids::release), "Release", {}, false, {}, {}, &proc.param (ids::releaseFast) }, { &proc.param (ids::mix), "Mix" }, { &proc.param (ids::outputGain), "Output", {}, true, db } };
}

} // namespace stdc
