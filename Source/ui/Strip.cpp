#include "Strip.h"

namespace stdc
{

namespace
{
    constexpr int partWidth = 104;
}

DcStrip::DcStrip (StDcProcessor& p) : proc (p), reader (p.getEngine().history, 1024, 260.0f)
{
    const auto& t = st::Theme::get();
    auto make = [&] (const juce::String& id, const char* label)
    {
        auto k = std::make_unique<st::Knob> (proc.param (id), &proc.undoManager, label);
        k->setSize (st::Knob::Size::small);
        k->setColour (t.accent);
        addAndMakeVisible (*k);
        knobs.push_back (std::move (k));
    };
    make (ids::threshold, "Thresh");
    make (ids::ratio, "Ratio");
    make (ids::attack, "Attack");
    make (ids::release, "Release");
    make (ids::mix, "Mix");
    make (ids::outputGain, "Out");
    startTimerHz (30);
}

DcStrip::~DcStrip() { stopTimer(); }

int DcStrip::knobWidth (int h) { return juce::jlimit (52, 64, juce::roundToInt ((float) h * 0.38f)); }
int DcStrip::historyWidth (int h) { return juce::jlimit (100, 220, juce::roundToInt ((float) h * 1.1f)); }

int DcStrip::widthFor (int height)
{
    return partWidth + historyWidth (height) + 12 + 6 * knobWidth (height) + 14;
}

void DcStrip::resized()
{
    auto r = getLocalBounds();
    partArea = r.removeFromLeft (partWidth);
    powerArea = juce::Rectangle<int> (partArea.getX() + 4, partArea.getY() + 4, 20, 20);
    historyArea = r.removeFromLeft (historyWidth (getHeight())).reduced (0, 6);
    r.removeFromLeft (12);
    const int kw = knobWidth (getHeight());
    const int kh = juce::jmin (r.getHeight() - 8, kw + 18);
    auto row = r.withSizeKeepingCentre (kw * (int) knobs.size(), kh).withX (r.getX());
    for (auto& k : knobs) k->setBounds (row.removeFromLeft (kw));
}

void DcStrip::timerCallback()
{
    // deepest reduction since the last tick, held then released smoothly (readable at 30 fps)
    const auto peak = reader.peakOfNewest (reader.update());
    scroll.update (1.0 / 30.0, reader.end(), reader.getFrameRate());
    gr = peak.grDb < gr ? peak.grDb : gr + 0.25f * (peak.grDb - gr);
    repaint (historyArea.expanded (2));
    repaint (partArea);
}

void DcStrip::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    g.setColour (t.bg1);
    g.fillRect (getLocalBounds());

    // bypass switch
    const bool bypassed = proc.apvts.getRawParameterValue (ids::bypass)->load() > 0.5f;
    st::icons::draw (g, st::icons::Icon::power, powerArea.toFloat().reduced (3.0f), bypassed ? t.warning : t.silkInkQuiet, 1.4f);

    // drum part
    const int role = proc.getRole();
    const auto& info = getRoleInfo (role);
    const auto ink = t.accent.interpolatedWith (juce::Colours::white, 0.25f);
    auto pa = partArea.toFloat().reduced (10.0f, 8.0f);
    const float gs = juce::jlimit (18.0f, 34.0f, (float) getHeight() * 0.22f);
    style::drawRoleGlyph (g, role, juce::Rectangle<float> (gs, gs).withCentre ({ pa.getCentreX(), pa.getY() + 6.0f + gs * 0.5f }), ink, 1.5f);
    auto text = pa.withTrimmedTop (gs + 10.0f);
    {
        const auto row = text.removeFromTop (17.0f);
        const auto font = st::fonts::semibold (13.6f);
        const float w = st::fonts::stringWidth (font, info.name), x = row.getCentreX() - 0.5f * (w + 13.0f);
        g.setFont (font);
        g.setColour (t.text);
        g.drawText (info.name, row.withX (x).withWidth (w + 4.0f), juce::Justification::centredLeft, false);
        st::paint::menuArrow (g, { x + w + 9.5f, row.getCentreY() }, t.silkInkQuiet, 7.0f);
    }
    g.setFont (st::fonts::medium (11.0f));
    g.setColour (t.textFaint);
    g.drawText (getAlgorithmInfo ((int) proc.getAlgorithm()).name, text.removeFromTop (14.0f), juce::Justification::centred, false);
    if (text.getHeight() >= 16.0f)
    {
        g.setFont (st::fonts::semibold (12.0f));
        g.setColour (gr < -0.05f ? style::grColour() : t.textFaint);
        g.drawText (st::params::formatDb (gr, 1, true, false), text.removeFromTop (18.0f).translated (0.0f, 2.0f), juce::Justification::centred, false);
    }

    // history: the window's display in small, 3 seconds and 48 dB, with the threshold
    const auto h = historyArea.toFloat();
    HistoryRaster::Layout l;
    l.area = h;
    l.rangeDb = 48.0f;
    l.zeroY = h.getY() + 4.0f;
    l.pxPerDb = (h.getHeight() - 8.0f) / l.rangeDb;
    l.threadFloor = l.fadeTo = l.bodyBottom = h.getBottom();
    l.fadeFrom = h.getY() + h.getHeight() * 0.66f;
    l.bodyTop = h.getY();
    l.gainDepth = h.getHeight() * 0.3f;
    l.leftFade = h.getWidth() * 0.12f;
    l.rightFade = h.getWidth() * 0.06f;
    l.unit = 0.7f;
    l.columnPx = 2.0f;
    l.outputThreads = 3;
    l.gainThreads = 4;
    l.gridStepDb = 12.0f;
    raster.set (reader, scroll.getPosition(), 3.0 * reader.getFrameRate() / (double) juce::jmax (1.0f, h.getWidth()), l);
    raster.draw (g, *this);

    const float ty = l.zeroY + l.pxPerDb * juce::jlimit (0.0f, l.rangeDb, -proc.apvts.getRawParameterValue (ids::threshold)->load());
    st::paint::fadedLine (g, { h.getX(), ty }, { h.getRight(), ty }, t.accent.withAlpha (0.8f), 1.1f, 0.12f);
}

void DcStrip::mouseMove (const juce::MouseEvent& e)
{
    setMouseCursor (partArea.contains (e.getPosition()) ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
}

void DcStrip::mouseDown (const juce::MouseEvent& e)
{
    if (powerArea.expanded (2).contains (e.getPosition()))
    {
        auto& p = proc.param (ids::bypass);
        p.beginChangeGesture();
        p.setValueNotifyingHost (p.getValue() > 0.5f ? 0.0f : 1.0f);
        p.endChangeGesture();
        repaint();
        return;
    }
    if (! partArea.contains (e.getPosition())) return;

    // native menu at the mouse (works for remote views too)
    juce::PopupMenu m;
    m.addSectionHeader ("Drum Part");
    for (int i = 0; i < kNumRoles; ++i)
    {
        const auto& info = getRoleInfo (i);
        m.addItem (juce::PopupMenu::Item (juce::String (info.name) + juce::String (juce::CharPointer_UTF8 ("  \xe2\x80\x94  ")) + getAlgorithmInfo ((int) info.algorithm).name)
                       .setTicked (i == proc.getRole())
                       .setAction ([safe = juce::Component::SafePointer<DcStrip> (this), i] { if (safe != nullptr) safe->proc.selectRole (i); }));
    }
    st::showMenu (m, this, {}, true);
}

} // namespace stdc
