#include "Style.h"

namespace stdc::style
{

void applyTheme()
{
    // The same graphite as the rest of the family, in ST Comp's and ST Master's two hues: warm white for everything you
    // set, purple for gain reduction.
    auto& t = st::Theme::get();
    t.style = st::Theme::Style::silk;             // smoked glass, lifted tabs, open knob outlines, sentence case
    t.displayTop  = juce::Colour (0xff27252c);
    t.displayGlow = juce::Colour (0xff3b3a43);
    t.bg0 = juce::Colour (0xff111013);
    t.bg1 = juce::Colour (0xff18171b);
    t.bg2 = juce::Colour (0xff1f1e23);
    t.bg3 = juce::Colour (0xff29282e);
    t.bg4 = juce::Colour (0xff36353c);
    t.stroke = juce::Colour (0xff36353b);
    t.strokeSoft = juce::Colour (0xff201f24);
    t.highlight = juce::Colour (0x12ffffff);
    t.glassPanel = juce::Colour (0xa8292830);
    t.text = juce::Colour (0xffeeedf1);
    t.textDim = juce::Colour (0xffa3a1aa);
    t.textFaint = juce::Colour (0xff8f8d97);
    t.spectrum = juce::Colour (0xffd9d7e0);       // levels, spectrum, meters
    t.curve = juce::Colour (0xfff4f1f8);
    t.accent = juce::Colour (0xffe6dccd);         // warm white: knobs, threshold, selected part, lit buttons
    t.accent2 = juce::Colour (0xffe6dccd);
    t.danger = juce::Colour (0xffe9857c);         // over 0 dB
    t.positive = juce::Colour (0xff5b9bf0);
    t.warning = juce::Colour (0xffd8d04f);
}

juce::Colour grColour() { return juce::Colour (0xffa873f2); }

juce::Colour dialWell() { const auto& t = st::Theme::get(); return t.bg0.interpolatedWith (t.bg1, 0.25f); }
juce::Colour dialTick() { const auto& t = st::Theme::get(); return t.silkTick.interpolatedWith (t.bg0, 0.15f); }

void paintBackdrop (juce::Graphics& g, juce::Rectangle<float> r, float headerHeight, float footerHeight)
{
    const auto& t = st::Theme::get();
    const float top = r.getY() + headerHeight, bottom = r.getBottom() - footerHeight;
    juce::ColourGradient base (t.displayTop, 0.0f, top, t.silkWell, 0.0f, bottom, false);
    base.addColour (0.42, t.bg1);
    base.addColour (0.75, t.bg0);
    g.setGradientFill (base);
    g.fillRect (r);

    const auto strip = t.bg0.interpolatedWith (t.bg1, 0.7f);
    g.setGradientFill (juce::ColourGradient (t.bg1.interpolatedWith (t.bg2, 0.4f), 0.0f, r.getY(), strip, 0.0f, top, false));
    g.fillRect (r.withBottom (top));
    g.setColour (juce::Colours::white.withAlpha (0.06f));
    g.fillRect (r.getX(), top, r.getWidth(), 0.8f);

    g.setColour (strip);
    g.fillRect (r.withTop (bottom));
    g.setColour (juce::Colours::white.withAlpha (0.07f));
    g.fillRect (r.getX(), bottom, r.getWidth(), 0.8f);
}

void strokeArc (juce::Graphics& g, juce::Point<float> c, float radius, float from, float to, float width)
{
    if (to < from) std::swap (from, to);
    to = juce::jmax (to, from + 0.35f / radius);
    juce::Path p;
    p.addCentredArc (c.x, c.y, radius, radius, 0.0f, from, to, true);
    g.strokePath (p, juce::PathStrokeType (width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void addRadial (juce::Path& p, juce::Point<float> c, float angle, float r0, float r1)
{
    p.startNewSubPath (c.getPointOnCircumference (r0, angle));
    p.lineTo (c.getPointOnCircumference (r1, angle));
}

void paintKnobFace (juce::Graphics& g, juce::Point<float> c, float radius, float lift)
{
    const auto& t = st::Theme::get();
    const auto light = juce::Colours::white.withAlpha (lift);
    g.setGradientFill (juce::ColourGradient (t.silkFaceTop.withAlpha (0.96f).overlaidWith (light), c.x, c.y - radius,
                                             t.silkFace.withAlpha (0.96f).overlaidWith (light), c.x, c.y + radius, false));
    g.fillEllipse (juce::Rectangle<float> (2.0f * radius, 2.0f * radius).withCentre (c));
    g.setColour (t.silkOutline);
    strokeArc (g, c, radius, -knobTravel - 0.0175f, knobTravel + 0.0175f, 1.04f);
}

void textOn (juce::Graphics& g, const juce::String& text, const juce::Font& font, float centreX, float baseline)
{
    const float w = st::fonts::stringWidth (font, text);
    juce::GlyphArrangement ga;
    ga.addLineOfText (font, text, centreX - w * 0.5f, baseline);
    ga.draw (g);
}

//==============================================================================
void drawRoleGlyph (juce::Graphics& g, int role, juce::Rectangle<float> a, juce::Colour c, float stroke)
{
    const auto r = a.withSizeKeepingCentre (juce::jmin (a.getWidth(), a.getHeight()), juce::jmin (a.getWidth(), a.getHeight()));
    const float s = r.getWidth();
    const float x0 = r.getX(), y0 = r.getY();
    auto P = [&] (float fx, float fy) { return juce::Point<float> (x0 + fx * s, y0 + fy * s); };
    juce::Path p;
    g.setColour (c);
    const juce::PathStrokeType st (stroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);

    switch ((Role) role)
    {
        case Role::bus:   // three stacked faders merging: a bus
        {
            for (int i = 0; i < 3; ++i)
            {
                const float x = 0.22f + 0.28f * (float) i;
                p.startNewSubPath (P (x, 0.15f)); p.lineTo (P (x, 0.85f));
                const float y = 0.35f + 0.18f * (float) ((i * 2) % 3);
                g.fillRoundedRectangle (juce::Rectangle<float> (s * 0.18f + stroke, s * 0.08f + stroke).withCentre (P (x, y)), 1.0f + stroke * 0.5f);
            }
            break;
        }
        case Role::kick:   // kick drum from the front: shell + head + beater
        {
            p.addEllipse (juce::Rectangle<float> (s * 0.72f, s * 0.72f).withCentre (P (0.5f, 0.52f)));
            p.addEllipse (juce::Rectangle<float> (s * 0.34f, s * 0.34f).withCentre (P (0.5f, 0.52f)));
            p.startNewSubPath (P (0.5f, 0.06f)); p.lineTo (P (0.5f, 0.3f));
            break;
        }
        case Role::snare:   // snare from the side: short cylinder with sticks crossing
        {
            p.addEllipse (juce::Rectangle<float> (s * 0.76f, s * 0.2f).withCentre (P (0.5f, 0.45f)));
            p.startNewSubPath (P (0.12f, 0.45f)); p.lineTo (P (0.12f, 0.7f));
            p.startNewSubPath (P (0.88f, 0.45f)); p.lineTo (P (0.88f, 0.7f));
            p.addCentredArc (x0 + 0.5f * s, y0 + 0.7f * s, 0.38f * s, 0.1f * s, 0.0f, juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi * 3.0f, true);
            p.startNewSubPath (P (0.2f, 0.08f)); p.lineTo (P (0.46f, 0.36f));
            p.startNewSubPath (P (0.8f, 0.08f)); p.lineTo (P (0.54f, 0.36f));
            break;
        }
        case Role::tom:   // deeper drum, tilted
        {
            juce::Path t;
            t.addEllipse (juce::Rectangle<float> (s * 0.66f, s * 0.2f).withCentre (P (0.5f, 0.3f)));
            t.startNewSubPath (P (0.17f, 0.3f)); t.lineTo (P (0.17f, 0.74f));
            t.startNewSubPath (P (0.83f, 0.3f)); t.lineTo (P (0.83f, 0.74f));
            t.addCentredArc (x0 + 0.5f * s, y0 + 0.74f * s, 0.33f * s, 0.1f * s, 0.0f, juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi * 3.0f, true);
            t.applyTransform (juce::AffineTransform::rotation (-0.18f, x0 + 0.5f * s, y0 + 0.5f * s));
            p = t;
            break;
        }
        case Role::cymbals:   // cymbal on a stand
        {
            p.startNewSubPath (P (0.08f, 0.4f));
            p.quadraticTo (P (0.5f, 0.18f), P (0.92f, 0.4f));
            p.quadraticTo (P (0.5f, 0.3f), P (0.08f, 0.4f));
            p.startNewSubPath (P (0.5f, 0.27f)); p.lineTo (P (0.5f, 0.9f));
            p.startNewSubPath (P (0.32f, 0.9f)); p.lineTo (P (0.68f, 0.9f));
            break;
        }
        case Role::room:   // a room corner with a mic in it
        {
            p.startNewSubPath (P (0.1f, 0.2f)); p.lineTo (P (0.35f, 0.32f)); p.lineTo (P (0.35f, 0.88f));
            p.startNewSubPath (P (0.35f, 0.32f)); p.lineTo (P (0.9f, 0.2f));
            p.addEllipse (juce::Rectangle<float> (s * 0.16f, s * 0.22f).withCentre (P (0.64f, 0.52f)));
            p.startNewSubPath (P (0.64f, 0.63f)); p.lineTo (P (0.64f, 0.86f));
            break;
        }
        case Role::verb:   // decaying echoes
        {
            for (int i = 0; i < 3; ++i)
            {
                const float rad = (0.16f + 0.15f * (float) i) * s;
                p.addCentredArc (x0 + 0.24f * s, y0 + 0.5f * s, rad, rad, 0.0f, 0.45f, juce::MathConstants<float>::pi - 0.45f, true);
            }
            g.fillEllipse (juce::Rectangle<float> (s * 0.12f, s * 0.12f).withCentre (P (0.24f, 0.5f)));
            break;
        }
    }
    g.strokePath (p, st);
}

} // namespace stdc::style
