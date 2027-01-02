#include "Display.h"
#include "PixelLines.h"

namespace stdc
{

using pixels::clamp01;

namespace
{
    /** Warm white a little lighter: lines and names on the dark display. */
    juce::Colour accentInk (float white) { return st::Theme::get().accent.interpolatedWith (juce::Colours::white, white); }

    /** A gesture begins: what was typed or changed until now is a step of its own. */
    void beginStep (StDcProcessor& p)
    {
        st::ValueEntry::closeAny();
        st::WheelTurn::endAny();
        p.undoManager.takeValues();
        p.undoManager.beginNewTransaction();
    }

    // What a handle in a display does as a knob does it: a reset, a menu, a field to type in. Each is one undo step.
    void setValue (StDcProcessor& p, juce::RangedAudioParameter& param, float normalised)
    {
        beginStep (p);
        param.beginChangeGesture();
        param.setValueNotifyingHost (normalised);
        param.endChangeGesture();
        st::gesture::nameStep (param, &p.undoManager);
    }

    void resetValue (StDcProcessor& p, juce::RangedAudioParameter& param) { setValue (p, param, param.getDefaultValue()); }

    void showHandleMenu (juce::Component& over, StDcProcessor& p, juce::RangedAudioParameter& param)
    {
        st::showParameterMenu (over, param, [&p, &param] { resetValue (p, param); });
    }

    void typeValue (juce::Component& over, st::ValueEntry& entry, juce::Rectangle<float> area, StDcProcessor& p, juce::RangedAudioParameter& param)
    {
        entry.open (over, area.toNearestInt(), param.getText (param.getValue(), 32), [&p, &param] (const juce::String& typed)
        {
            if (const auto v = st::params::readValue (param, typed)) setValue (p, param, *v);
        });
    }

    juce::String gesturesHelp() { return juce::String ("double-click it to type a value, ") + st::platform::kCmdKey + "- or " + st::platform::kAltKey + "-click resets."; }

    /** Pill handle: dark, outlined and faintly filled in warm white, with a light dash. `lit` 0..1 = pointed at or dragged. */
    void paintPill (juce::Graphics& g, juce::Rectangle<float> r, float lit)
    {
        const auto& t = st::Theme::get();
        const float rad = r.getHeight() * 0.5f;
        st::paint::softShadow (g, r.translated (0.0f, 2.0f), rad, 5.0f, 0.5f);
        g.setColour (t.bg1.interpolatedWith (t.bg2, 0.6f));
        g.fillRoundedRectangle (r, rad);
        g.setColour (t.accent.withAlpha (0.24f + 0.14f * lit));
        g.fillRoundedRectangle (r, rad);
        g.setColour (accentInk (0.4f * lit));
        g.drawRoundedRectangle (r, rad, 1.45f);
        g.setColour (t.curve);
        g.fillRoundedRectangle (juce::Rectangle<float> (r.getWidth() * 0.36f, 1.6f).withCentre (r.getCentre()), 0.8f);
    }
}

//==============================================================================
void EdgedText::set (const juce::Font& font, const juce::String& s)
{
    if (s == text && juce::exactlyEqual (font.getHeight(), height)) return;
    text = s;
    height = font.getHeight();
    juce::GlyphArrangement line;
    line.addLineOfText (font, text, 0.0f, 0.0f);
    width = line.getBoundingBox (0, -1, true).getWidth();
    middle = height * 0.3f;   // half the height of a digit
    glyphs.clear();
    line.createPath (glyphs);
    edge.clear();
    juce::PathStrokeType (3.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded).createStrokedPath (edge, glyphs);
}

void EdgedText::draw (juce::Graphics& g, float x, float centreY, juce::Colour ink, float opacity) const
{
    const auto place = juce::AffineTransform::translation (x, centreY + middle);
    g.setColour (st::Theme::get().bg1.withMultipliedAlpha (opacity));
    g.fillPath (edge, place);
    g.setColour (ink.withMultipliedAlpha (opacity));
    g.fillPath (glyphs, place);
}

//==============================================================================
namespace
{
    // The drawing, in design px from the component's top left (see getDesignBounds()).
    constexpr float liveX = 920.0f;                              // the live edge
    constexpr float plotTop = 21.0f, plotHeight = 440.0f;        // 0 dB, and the height of the whole dB range
    constexpr float levelFadeFrom = 311.4f;                      // the levels fade from here to the bottom
    constexpr float gainFillDepth = 100.0f;
    constexpr float leftFadePx = 82.8f, rightFadePx = 36.8f;
    constexpr float lineUnit = 0.8f;
    constexpr float scaleRight = 948.8f;                         // the dB numbers end here
    constexpr float pillX = 864.0f, pillWidth = 48.0f, pillHeight = 17.6f, valueFromPill = 20.0f;
    constexpr float pillBesideKnee = 728.0f;                     // where the handle goes when the knee card would cover it
    constexpr float chipX = 19.2f, chipY = 32.2f, chipHeight = 24.0f;
}

HistoryView::HistoryView (StDcProcessor& p) : proc (p), reader (p.getEngine().history, 4096, 260.0f)
{
    setTooltip ("Level history: input (soft body), output (line) and gain reduction (purple). Drag the threshold anywhere along its line; " + gesturesHelp());
    shownThreshold = threshold();
}

void HistoryView::tick (double dt)
{
    reader.update();
    scroll.update (dt, reader.end(), reader.getFrameRate());

    const float th = threshold();
    const bool first = shownEngine < 0;
    const auto lineBefore = thresholdArea();
    lit.setTarget (hoverHandle || dragging ? 1.0f : 0.0f);
    valueAbove.setTarget (dbToY (th) + valueFromPill + 5.0f > plotTop + plotHeight + 8.0f ? 1.0f : 0.0f);
    if (first) valueAbove.snap (valueAbove.target);
    bool line = lit.tick (dt, 18.0f);
    line |= valueAbove.tick (dt, 18.0f);
    line |= first || ! juce::exactlyEqual (th, shownThreshold);
    shownThreshold = th;

    // One area for everything: several small ones cost more to paint than the one around them.
    auto changed = line ? lineBefore.getUnion (thresholdArea()) : juce::Rectangle<int>();
    if (const int engine = (int) proc.getAlgorithm(); engine != shownEngine)
    {
        shownEngine = engine;
        changed = changed.getUnion (getLocalBounds().withHeight ((int) std::ceil (chipY + chipHeight) + 2).withWidth ((int) liveX));
    }
    if (updateRaster())      // (a history without levels scrolls, but nothing is seen of that)
    {
        ++pictures;
        changed = changed.getUnion (raster.getChangedArea());
    }
    if (! changed.isEmpty()) repaint (changed);
}

/** The line, its handle and value at the threshold that is shown. */
juce::Rectangle<int> HistoryView::thresholdArea() const
{
    const int y = juce::roundToInt (dbToY (shownThreshold)), above = valueAbove > 0.01f ? 32 : 20;
    return { 0, y - above, (int) std::ceil (liveX) + 1, above + 32 };
}

float HistoryView::threshold() const { return proc.apvts.getRawParameterValue (ids::threshold)->load(); }

float HistoryView::dbToY (float db) const
{
    return plotTop + plotHeight * juce::jlimit (0.0f, 1.0f, -db / rangeDb);
}

juce::Rectangle<float> HistoryView::handleBounds() const { return handleAt (threshold()); }

bool HistoryView::hits (juce::Point<float> p) const
{
    return (p.x >= 0.0f && p.x < liveX && std::abs (p.y - dbToY (threshold())) < 8.0f) || handleBounds().expanded (6.0f, 5.0f).contains (p);
}

juce::Rectangle<float> HistoryView::handleAt (float db) const
{
    // low down the knee card lies over the usual place: step aside on the way there
    const float y = dbToY (db);
    const float cardTop = (float) (KneeView::getDesignBounds().getY() - getDesignBounds().getY());
    const float part = juce::jlimit (0.0f, 1.0f, (y - (cardTop - 78.0f)) / 48.0f);
    const float x = pillX + (pillBesideKnee - pillX) * part * part * (3.0f - 2.0f * part);
    return juce::Rectangle<float> (pillWidth, pillHeight).withCentre ({ x, y });
}

int HistoryView::getLevelsBottom() noexcept { return (int) (plotTop + plotHeight) + 2; }

bool HistoryView::updateRaster()
{
    HistoryRaster::Layout l;
    l.area = { 0.0f, 0.0f, liveX, (float) getLevelsBottom() };
    l.zeroY = plotTop;
    l.pxPerDb = plotHeight / rangeDb;
    l.threadFloor = l.fadeTo = l.bodyBottom = plotTop + plotHeight;
    l.fadeFrom = levelFadeFrom;
    l.bodyTop = plotTop;
    l.gainDepth = gainFillDepth;
    l.leftFade = leftFadePx;
    l.rightFade = rightFadePx;
    l.unit = lineUnit;
    l.gridStepDb = gridStep();
    l.rangeDb = rangeDb;
    l.gain = style::grColour();
    return raster.set (reader, scroll.getPosition(), juce::jmax (0.05, (double) seconds * reader.getFrameRate() / (double) liveX), l);
}

void HistoryView::paintScene (juce::Graphics& g)
{
    updateRaster();
    raster.drawSoft (g, *this);
}

void HistoryView::paint (juce::Graphics& g)
{
    updateRaster();
    raster.draw (g, *this);

    const auto clip = g.getClipBounds();
    const juce::Rectangle<int> scaleArea ((int) liveX, 0, (int) std::ceil (scaleRight - liveX) + 1, getHeight());
    if (clip.intersects (scaleArea)) stillScale.draw (g, *this, scaleArea, { rangeDb }, [this] (juce::Graphics& p) { paintScale (p); });

    layoutChip();
    if (const auto area = chip.expanded (1.0f).getSmallestIntegerContainer(); clip.intersects (area))
        stillEngine.draw (g, *this, area, chipEngine, [this] (juce::Graphics& p) { paintEngine (p); });

    if (const auto area = thresholdArea(); clip.intersects (area))
        stillThreshold.draw (g, *this, area, { shownThreshold, rangeDb, lit.current, valueAbove.current }, [this] (juce::Graphics& p) { paintThreshold (p); });
}

/** The dB scale beside the live edge. */
void HistoryView::paintScale (juce::Graphics& g)
{
    g.setFont (st::fonts::medium (11.6f));
    g.setColour (st::Theme::get().textFaint);
    for (float db = -gridStep(); db > -rangeDb + 0.1f; db -= gridStep())
        g.drawText (juce::String ((int) db), juce::Rectangle<float> (liveX, dbToY (db) - 8.0f, scaleRight - liveX, 16.0f), juce::Justification::centredRight, false);
}

void HistoryView::paintThreshold (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const float th = shownThreshold, y = dbToY (th);

    const auto ink = accentInk (0.25f).withAlpha (0.75f + 0.25f * lit);
    juce::ColourGradient fade (ink.withAlpha (0.0f), 0.0f, 0.0f, ink.withAlpha (0.0f), liveX, 0.0f, false);
    fade.addColour (leftFadePx / liveX, ink);
    fade.addColour (1.0 - rightFadePx / liveX, ink);
    g.setGradientFill (fade);
    g.fillRect (juce::Rectangle<float> (0.0f, y - 0.6f - 0.15f * lit, liveX, 1.2f + 0.3f * lit));

    const auto pill = handleAt (th);
    paintPill (g, pill, lit);

    value.set (st::fonts::semibold (12.1f), st::params::formatDb (th));
    const auto valueInk = t.silkInk.interpolatedWith (juce::Colours::white, 0.6f * lit);
    const float x = pill.getCentreX() - 0.5f * value.getWidth();
    if (valueAbove < 0.99f) value.draw (g, x, y + valueFromPill, valueInk, 1.0f - valueAbove);
    if (valueAbove > 0.01f) value.draw (g, x, y - valueFromPill, valueInk, valueAbove);
}

namespace
{
    constexpr float chipPad = 11.2f, chipGap = 8.4f;
    juce::Font chipNameFont()  { return st::fonts::semibold (13.6f); }
    juce::Font chipAboutFont() { return st::fonts::medium (12.6f); }
}

/** The chip is as wide as the engine's name and character. */
void HistoryView::layoutChip()
{
    const int engine = (int) proc.getAlgorithm();
    if (engine == chipEngine) return;
    chipEngine = engine;
    const auto& info = getAlgorithmInfo (engine);
    chipNameWidth = st::fonts::stringWidth (chipNameFont(), info.name);
    chipAboutWidth = st::fonts::stringWidth (chipAboutFont(), info.character);
    chip = { chipX, chipY, 2.0f * chipPad + chipNameWidth + chipGap + chipAboutWidth, chipHeight };
}

void HistoryView::paintEngine (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto& info = getAlgorithmInfo (chipEngine);
    const juce::String name (info.name), about (info.character);
    constexpr float pad = chipPad, gap = chipGap;
    const float nameW = chipNameWidth, aboutW = chipAboutWidth;

    g.setColour (t.bg1.withAlpha (0.82f));
    g.fillRoundedRectangle (chip, 8.0f);
    g.setColour (juce::Colours::white.withAlpha (0.09f));
    g.drawRoundedRectangle (chip.reduced (0.4f), 7.6f, 0.8f);
    g.setFont (chipNameFont());
    g.setColour (accentInk (0.2f));
    g.drawText (name, chip.withX (chipX + pad).withWidth (nameW + 4.0f), juce::Justification::centredLeft, false);
    g.setFont (chipAboutFont());
    g.setColour (t.silkInkQuiet);
    g.drawText (about, chip.withX (chipX + pad + nameW + gap).withWidth (aboutW + 4.0f), juce::Justification::centredLeft, false);
}

void HistoryView::mouseMove (const juce::MouseEvent& e)
{
    hoverHandle = hits (e.position);   // tick() eases to it
    setMouseCursor (hoverHandle ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
}

void HistoryView::mouseDown (const juce::MouseEvent& e)
{
    if (! hits (e.position)) return;
    if (e.mods.isPopupMenu()) { showHandleMenu (*this, proc, proc.param (ids::threshold)); return; }
    if (e.mods.isCommandDown() || e.mods.isAltDown()) { resetValue (proc, proc.param (ids::threshold)); return; }
    beginStep (proc);
    dragging = true;
    dragStartDb = threshold();
    trail.begin (e);
    proc.param (ids::threshold).beginChangeGesture();
}

void HistoryView::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging) return;
    const float db = juce::jlimit (-60.0f, 0.0f, dragStartDb - trail.move (e).y * rangeDb / plotHeight);
    auto& p = proc.param (ids::threshold);
    p.setValueNotifyingHost (p.convertTo0to1 (db));     // tick() follows it
}

void HistoryView::mouseUp (const juce::MouseEvent&) { letGo(); }

void HistoryView::letGo()
{
    if (! dragging) return;
    dragging = false;
    proc.param (ids::threshold).endChangeGesture();
    st::gesture::nameStep (proc.param (ids::threshold), &proc.undoManager);
}

void HistoryView::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (e.mods.isAnyModifierKeyDown() || e.mods.isPopupMenu() || ! hits (e.position)) return;
    const auto pill = handleBounds();
    const float y = pill.getCentreY() + (valueAbove.target > 0.5f ? -valueFromPill : valueFromPill);
    typeValue (*this, valueEntry, juce::Rectangle<float> (62.0f, 20.0f).withCentre ({ pill.getCentreX(), y }), proc, proc.param (ids::threshold));
}

void HistoryView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (! wheel.goesOn (e) || ! wheelOnHandle) wheelOnHandle = hits (e.position);
    if (! dragging && wheelOnHandle) wheel.turn (proc.param (ids::threshold), &proc.undoManager, e, w);
}

//==============================================================================
namespace
{
    st::SpectrumAnalyzer::Options spectrumOptions()
    {
        st::SpectrumAnalyzer::Options o;
        o.fftOrder = 12;
        o.hopSize = 0;   // a fresh FFT every display frame (in step with the monitor)
        o.numDisplayPoints = 320;
        o.minHz = 20.0f;
        o.maxHz = 20000.0f;
        o.slopeDbPerOct = 4.5f;
        o.releaseDbPerSec = 36.0f;
        o.nonConsuming = true;
        o.lowestShownDb = -91.5f;   // the card ends at -90 dB, but a line just below that still reaches into its last row
        return o;
    }

    // the side-chain handle in the card, design px
    constexpr float scHandleY = 20.8f, scHandleWidth = 22.4f, scHandleHeight = 12.8f, scNameFromHandle = 16.0f;
}

SpectrumView::SpectrumView (StDcProcessor& p)
    : proc (p), input (p.preAnalyzer, spectrumOptions()), live (p.getEngine().history)
{
    setTooltip ("Input spectrum. Purple: what the compressor takes away right now. Drag the SC HPF handle to high-pass the side-chain; " + gesturesHelp());
    name.set (st::fonts::medium (11.1f), "SC HPF");
}

float SpectrumView::frequency() const { return proc.apvts.getRawParameterValue (ids::scHighPass)->load(); }

juce::Rectangle<float> SpectrumView::plot() const
{
    return getLocalBounds().toFloat().withTrimmedTop (9.6f).withTrimmedBottom (22.4f).reduced (12.8f, 0.0f);
}

float SpectrumView::hzToX (float hz) const
{
    const auto r = plot();
    return r.getX() + r.getWidth() * std::log (hz / minHz) / std::log (maxHz / minHz);
}

float SpectrumView::xToHz (float x) const
{
    const auto r = plot();
    return minHz * std::pow (maxHz / minHz, (x - r.getX()) / r.getWidth());
}

juce::Rectangle<float> SpectrumView::handleBounds() const
{
    return juce::Rectangle<float> (scHandleWidth, scHandleHeight)
        .withCentre ({ juce::jmax (plot().getX() + 12.8f, hzToX (juce::jmax (minHz, frequency()))), scHandleY });
}

bool SpectrumView::overHandle (juce::Point<float> p) const
{
    const auto h = handleBounds();
    if (h.expanded (6.0f).contains (p)) return true;
    // off, the name stands where the handle comes out: it counts as the handle
    return ! isOn() && h.withRight (h.getCentreX() + scNameFromHandle + name.getWidth() + value.getWidth() + 4.0f).expanded (4.0f).contains (p);
}

void SpectrumView::tick (double dt)
{
    bool changed = input.update (dt);
    changed |= live.update (dt, 0.2f);
    if (changed) imageScale = 0.0f;
    const bool first = shownHz <= 0.0f;
    lit.setTarget (hover || dragging ? 1.0f : 0.0f);
    out.setTarget (hover || dragging || isOn() ? 1.0f : 0.0f);
    if (first) out.snap (out.target);
    changed |= lit.tick (dt, 18.0f);
    changed |= out.tick (dt, 18.0f);
    changed |= ! juce::exactlyEqual (shownHz, frequency());
    shownHz = frequency();
    if (changed) repaint();
}

/** What stands still: the frequency grid and its marks. */
void SpectrumView::renderScale (float scale)
{
    scaleOfImages = scale;
    scaleImage = juce::Image (juce::Image::ARGB, juce::jmax (1, juce::roundToInt ((float) getWidth() * scale)),
                              juce::jmax (1, juce::roundToInt ((float) getHeight() * scale)), true);
    juce::Graphics g (scaleImage);
    g.addTransform (juce::AffineTransform::scale (scale));
    const auto& t = st::Theme::get();
    const auto r = plot();
    for (float hz : { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f })
    {
        const float x = hzToX (hz);
        st::paint::fadedLine (g, { x, r.getY() }, { x, r.getBottom() }, juce::Colours::white.withAlpha (0.04f), 0.8f, 0.15f);
    }
    g.setFont (st::fonts::medium (11.1f));
    g.setColour (t.textFaint);
    for (auto [hz, label] : { std::pair<float, const char*> { 100.0f, "100" }, { 1000.0f, "1k" }, { 10000.0f, "10k" } })
        g.drawText (label, juce::Rectangle<float> (40.0f, 14.0f).withCentre ({ hzToX (hz), r.getBottom() + 8.4f }), juce::Justification::centred, false);
}

/** The moving part, written into an image: the input's outline with the purple band of what is taken away hanging below
    it, and a soft body with two threads under that. The image starts at the first row that shows anything (imageTop). */
void SpectrumView::renderSpectrum (float scale, bool shrunk)
{
    imageScale = scale;
    imageShrunk = shrunk;
    const auto& t = st::Theme::get();
    const auto r = plot();
    const int w = juce::jmax (1, juce::roundToInt (r.getWidth() * scale)), h = juce::jmax (1, juce::roundToInt (r.getHeight() * scale)), padded = pixels::paddedWidth (w);
    const auto columns = (size_t) w;
    top.assign ((size_t) padded, (float) h + 2.0f);
    across.assign ((size_t) padded, 0.0f);
    reduced.resize ((size_t) padded);
    line.resize (columns);
    strength.resize ((size_t) h);

    // the analyser's soft line, read off at every pixel column
    const juce::Rectangle<float> box (0.0f, 4.8f * scale, (float) w, (float) h - 4.8f * scale);
    const auto path = input.createPath (box, minDb, maxDb, minHz, maxHz, false);
    for (juce::PathFlatteningIterator i (path, {}, 0.3f); i.next();)
        for (int x = juce::jmax (0, (int) std::ceil (i.x1 - 0.5f)); x < w && (float) x + 0.5f <= i.x2; ++x)
            top[(size_t) x] = juce::jmap ((float) x + 0.5f, i.x1, i.x2, i.y1, i.y2);

    const float taken = juce::jmax (0.0f, -live.grDb), amount = clamp01 (taken / 0.5f);
    const float shift = taken * box.getHeight() / (maxDb - minDb), floorY = (float) h;
    for (size_t x = 0; x < columns; ++x)
    {
        reduced[x] = juce::jmax (top[x], juce::jmin (floorY - 0.5f * scale, top[x] + shift));
        const float part = ((float) x + 0.5f) / (float) w;
        across[x] = clamp01 (juce::jmin (part, 1.0f - part) / 0.03f);
    }
    std::fill (top.begin() + w, top.end(), top[columns - 1]);
    std::fill (reduced.begin() + w, reduced.end(), reduced[columns - 1]);
    for (int y = 0; y < h; ++y) strength[(size_t) y] = juce::jmap (clamp01 (((float) y + 0.5f) / (float) h), 0.34f, 0.05f);

    // as many rows as needed, in steps (all of them if the system has to shrink the image: a part would come out differently)
    constexpr int step = 32;
    imageTop = shrunk ? 0 : juce::jlimit (0, h - 1, ((int) *std::min_element (top.begin(), top.end()) - 4) / step * step);
    if (image.getWidth() != padded || image.getHeight() != h - imageTop) image = juce::Image (juce::Image::ARGB, padded, h - imageTop, false);

    const auto purple = style::grColour();
    const juce::Image::BitmapData bd (image, juce::Image::BitmapData::writeOnly);
    pixels::Target target (bd, imageTop);
    pixels::fillBody (target, top, reduced, across, strength, t.textFaint, purple, 0.3f);
    target.columns = w;
    pixels::Line topLine, reducedLine, between;
    topLine.follow (top, w);
    reducedLine.follow (reduced, w);
    const float fine = 0.8f * scale;
    for (float part : { 0.62f, 0.33f })
        pixels::stroke (target, reducedLine, floorY, part, fine, t.spectrum, part > 0.5f ? 0.08f : 0.13f, across);
    if (shift > 3.0f * scale)
        for (float part : { 0.25f, 0.5f, 0.75f })
        {
            for (size_t x = 0; x < columns; ++x) line[x] = top[x] + (reduced[x] - top[x]) * part;
            between.follow (line, w);
            pixels::stroke (target, between, 0.0f, 0.0f, fine, purple, 0.28f * clamp01 (shift / (3.0f * scale) - 1.0f), across);
        }
    pixels::stroke (target, topLine, 0.0f, 0.0f, fine, t.spectrum, 0.4f, across);
    if (amount > 0.0f) pixels::stroke (target, reducedLine, 0.0f, 0.0f, 1.7f * fine, purple, amount, across);
}

void SpectrumView::paintFilter (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto r = plot();
    const auto handle = handleBounds();
    const float hz = frequency();

    // the response as a dotted curve, up to the handle
    if (isOn())
    {
        auto yAt = [&] (float x)
        {
            const float down = 20.0f * std::log10 (1.0f + std::pow (hz / xToHz (x), 4.0f));   // dB, as in Engine::updateSidechainFilter
            return scHandleY + (r.getBottom() - scHandleY) * clamp01 (down / 30.0f);
        };
        juce::Path dots;
        float since = 4.4f;
        for (float x = r.getX() + 1.0f, before = yAt (x); x <= hzToX (hz); x += 0.25f)
        {
            const float y = yAt (x);
            since += std::sqrt (0.0625f + juce::square (y - before));
            before = y;
            if (since < 4.4f || y > r.getBottom() - 1.0f || y < handle.getBottom() + 3.0f) continue;
            since = 0.0f;
            dots.addEllipse (juce::Rectangle<float> (1.3f, 1.3f).withCentre ({ x, y }));
        }
        g.setColour (accentInk (0.15f).withAlpha (0.8f));
        g.fillPath (dots);
    }

    if (out > 0.01f)
    {
        const bool fading = out < 0.99f;
        juce::Graphics::ScopedSaveState state (g);
        if (fading)
        {
            g.reduceClipRegion (handle.expanded (10.0f).getSmallestIntegerContainer());
            g.beginTransparencyLayer (out);
        }
        paintPill (g, handle, lit);
        if (fading) g.endTransparencyLayer();
    }

    value.set (st::fonts::semibold (11.1f), isOn() ? juce::String (juce::roundToInt (hz)) + " Hz" : juce::String ("Off"));
    const float x = r.getX() + scNameFromHandle + (handle.getCentreX() - r.getX()) * out;
    name.draw (g, x, scHandleY, t.textFaint.interpolatedWith (t.text, 0.5f * lit));
    value.draw (g, x + name.getWidth() + 3.2f, scHandleY, t.silkInk.interpolatedWith (juce::Colours::white, 0.6f * lit));
}

void SpectrumView::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto r = plot();

    const float scale = juce::jlimit (1.0f, 2.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    if (scaleImage.isNull() || std::abs (scale - scaleOfImages) > 0.001f) renderScale (scale);
    g.setOpacity (1.0f);
    g.drawImage (scaleImage, getLocalBounds().toFloat(), juce::RectanglePlacement::stretchToFit);

    if (input.getNumPoints() > 1)
    {
        const bool shrunk = g.getInternalContext().getPhysicalPixelScaleFactor() < 0.999f;
        if (! juce::exactlyEqual (scale, imageScale) || shrunk != imageShrunk) renderSpectrum (scale, shrunk);
        juce::Graphics::ScopedSaveState state (g);
        g.addTransform (juce::AffineTransform::scale (1.0f / scale));   // pixel for pixel
        g.setOpacity (1.0f);
        g.drawImageAt (shrunk ? image.getClippedImage ({ juce::roundToInt (r.getWidth() * scale), image.getHeight() }) : image, juce::roundToInt (r.getX() * scale), juce::roundToInt (r.getY() * scale) + imageTop);
    }

    stillFilter.draw (g, *this, getLocalBounds(), { frequency(), lit.current, out.current }, [this] (juce::Graphics& p) { paintFilter (p); });

    const juce::Rectangle<float> number (r.getRight() - 70.0f, scHandleY - 8.0f, 70.0f, 16.0f);
    const std::pair<juce::String, bool> gain ("GR " + juce::String (juce::jmax (0.0f, -live.grDb), 1), live.grDb < -0.05f);
    stillGain.draw (g, *this, number.getSmallestIntegerContainer(), gain, [&] (juce::Graphics& p)
    {
        p.setFont (st::fonts::semibold (11.6f));
        p.setColour (gain.second ? style::grColour() : t.textFaint);
        p.drawText (gain.first, number, juce::Justification::centredRight, false);
    });
}

void SpectrumView::mouseMove (const juce::MouseEvent& e)
{
    hover = overHandle (e.position);   // tick() eases to it
    setMouseCursor (hover ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
}

void SpectrumView::mouseDown (const juce::MouseEvent& e)
{
    if (! overHandle (e.position)) return;
    if (e.mods.isPopupMenu()) { showHandleMenu (*this, proc, proc.param (ids::scHighPass)); return; }
    if (e.mods.isCommandDown() || e.mods.isAltDown()) { resetValue (proc, proc.param (ids::scHighPass)); return; }
    beginStep (proc);
    dragging = true;
    dragStartX = hzToX (juce::jmax (minHz, frequency()));
    trail.begin (e);
    proc.param (ids::scHighPass).beginChangeGesture();
}

void SpectrumView::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging) return;
    auto& p = proc.param (ids::scHighPass);
    p.setValueNotifyingHost (p.convertTo0to1 (juce::jlimit (20.0f, 500.0f, xToHz (dragStartX + trail.move (e).x))));
    repaint();
}

void SpectrumView::mouseUp (const juce::MouseEvent&)
{
    letGo();
    repaint();
}

void SpectrumView::letGo()
{
    if (! dragging) return;
    dragging = false;
    proc.param (ids::scHighPass).endChangeGesture();
    st::gesture::nameStep (proc.param (ids::scHighPass), &proc.undoManager);
}

void SpectrumView::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (e.mods.isAnyModifierKeyDown() || e.mods.isPopupMenu() || ! overHandle (e.position)) return;
    // where its value is written, with the handle out
    const float x = handleBounds().getCentreX() + scNameFromHandle + name.getWidth();
    typeValue (*this, valueEntry, { x, scHandleY - 9.0f, 50.0f, 18.0f }, proc, proc.param (ids::scHighPass));
}

void SpectrumView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (! wheel.goesOn (e) || ! wheelOnHandle) wheelOnHandle = overHandle (e.position);
    if (! dragging && wheelOnHandle) wheel.turn (proc.param (ids::scHighPass), &proc.undoManager, e, w);
}

//==============================================================================
KneeView::KneeView (StDcProcessor& p) : proc (p), live (p.getEngine().history)
{
    setTooltip ("Transfer curve of the running engine. The dot is the level the detector hears right now.");
}

void KneeView::tick (double dt)
{
    const auto s = proc.getCompSettings();
    auto differs = [] (float a, float b) { return std::abs (a - b) > 1.0e-4f; };
    const bool changed = s.algorithm != lastSettings.algorithm || differs (s.thresholdDb, lastSettings.thresholdDb)
                         || differs (s.ratio, lastSettings.ratio) || differs (s.kneeDb, lastSettings.kneeDb)
                         || differs (s.rangeDb, lastSettings.rangeDb);
    if (changed) { lastSettings = s; curve.clear(); }
    live.update (dt, 0.25f);
    liveDb = live.detDb;
    if (changed || dot().getDistanceFrom (shownDot) > 0.04f) repaint();
}

juce::Rectangle<float> KneeView::plotArea() const
{
    return getLocalBounds().toFloat().withTrimmedTop (28.8f).withTrimmedBottom (11.2f).reduced (11.2f, 0.0f);
}

/** Where the detector is on the curve; far outside while it hears nothing the plot reaches down to. */
juce::Point<float> KneeView::dot() const
{
    if (liveDb <= lo) return { -1000.0f, -1000.0f };
    const auto a = plotArea();
    const float out = liveDb + Compressor::staticGainDb (liveDb, lastSettings);
    return { juce::jmap (juce::jmin (liveDb, 0.0f), lo, 0.0f, a.getX(), a.getRight()),
             juce::jmap (juce::jlimit (lo, 0.0f, out), lo, 0.0f, a.getBottom(), a.getY()) };
}

void KneeView::rebuild (juce::Rectangle<float> a)
{
    curve.clear();
    for (int i = 0; i <= 160; ++i)
    {
        const float in = lo + (0.0f - lo) * (float) i / 160.0f;
        const float out = in + Compressor::staticGainDb (in, lastSettings);
        const float x = juce::jmap (in, lo, 0.0f, a.getX(), a.getRight());
        const float y = juce::jmap (juce::jlimit (lo - 6.0f, 6.0f, out), lo, 0.0f, a.getBottom(), a.getY());
        if (i == 0) curve.startNewSubPath (x, y); else curve.lineTo (x, y);
    }
}

void KneeView::paint (juce::Graphics& g)
{
    still.draw (g, *this, getLocalBounds(), lastSettings, [this] (juce::Graphics& p) { paintStill (p); });

    shownDot = dot();
    if (liveDb <= lo) return;
    const auto& t = st::Theme::get();
    g.setColour (t.accent.withAlpha (0.22f));
    g.fillEllipse (juce::Rectangle<float> (11.2f, 11.2f).withCentre (shownDot));
    g.setColour (t.accent);
    g.fillEllipse (juce::Rectangle<float> (5.4f, 5.4f).withCentre (shownDot));
}

/** All but the dot, which touches neither the frame nor the text. */
void KneeView::paintStill (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto r = getLocalBounds().toFloat();
    const auto a = plotArea();

    g.setColour (juce::Colours::white.withAlpha (0.05f));
    for (int i = 1; i < 4; ++i)
    {
        g.fillRect (juce::Rectangle<float> (a.getX() + a.getWidth() * (float) i * 0.25f - 0.4f, a.getY(), 0.8f, a.getHeight()));
        g.fillRect (juce::Rectangle<float> (a.getX(), a.getY() + a.getHeight() * (float) i * 0.25f - 0.4f, a.getWidth(), 0.8f));
    }
    g.setColour (juce::Colours::white.withAlpha (0.16f));
    g.drawLine (a.getX(), a.getBottom(), a.getRight(), a.getY(), 0.8f);

    if (curve.isEmpty()) rebuild (a);
    const float tx = juce::jmap (juce::jlimit (lo, 0.0f, lastSettings.thresholdDb), lo, 0.0f, a.getX(), a.getRight());
    st::paint::fadedLine (g, { tx, a.getY() }, { tx, a.getBottom() }, t.accent.withAlpha (0.5f), 1.0f, 0.08f);

    g.saveState();
    g.reduceClipRegion (a.expanded (2.0f).toNearestInt());
    g.setColour (t.curve);
    g.strokePath (curve, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.restoreState();

    const auto head = r.withHeight (29.6f).reduced (11.2f, 0.0f);
    g.setFont (st::fonts::semibold (12.1f));
    g.setColour (t.silkInk);
    g.drawText ("Knee", head, juce::Justification::centredLeft, false);
    g.setColour (t.text);
    g.drawText (st::params::formatRatio (lastSettings.ratio).replace (".0:", ":"), head, juce::Justification::centredRight, false);
}

//==============================================================================
namespace
{
    constexpr float inX = 19.2f, grX = 45.6f, outX = 72.0f;     // the middle of each meter
}

MeterView::MeterView (StDcProcessor& p) : proc (p), live (p.getEngine().history)
{
    setTooltip ("Input, gain reduction and output (peak). Click to reset the hold values.");
}

void MeterView::mouseDown (const juce::MouseEvent&)
{
    inHold = outHold = -120.0f;
    grHold = 0.0f;
    repaint();
}

void MeterView::tick (double dt)
{
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    const float fall = (float) dt * 26.0f;
    auto rin = proc.inputMeter.read(), rout = proc.outputMeter.read();
    for (int c = 0; c < 2; ++c)
    {
        const int ci = juce::jmin (c, rin.numChannels - 1), co = juce::jmin (c, rout.numChannels - 1);
        in[(size_t) c] = juce::jmax (st::dsp::gainToDb (rin.peak[(size_t) ci]), in[(size_t) c] - fall);
        out[(size_t) c] = juce::jmax (st::dsp::gainToDb (rout.peak[(size_t) co]), out[(size_t) c] - fall);
    }
    live.update (dt, 0.12f);
    gr = live.grDb;
    const float i = juce::jmax (in[0], in[1]), o = juce::jmax (out[0], out[1]);
    if (i >= inHold || now - inHoldT > 2.0) { inHold = i; inHoldT = now; }
    if (o >= outHold || now - outHoldT > 2.0) { outHold = o; outHoldT = now; }
    if (gr <= grHold || now - grHoldT > 2.0) { grHold = gr; grHoldT = now; }

    // meters that stand still cost nothing
    const auto v = visible();
    if (v.level != shown.level || v.text != shown.text || ! juce::exactlyEqual (v.gr, shown.gr) || ! juce::exactlyEqual (v.grHold, shown.grHold))
        repaint();
}

juce::Rectangle<float> MeterView::barArea() const { return getLocalBounds().toFloat().withTrimmedTop (22.6f).withTrimmedBottom (24.0f); }

/** What the picture depends on: bar ends and hold marks in quarter px, numbers as they are written. */
MeterView::Shown MeterView::visible() const
{
    const auto b = barArea();
    auto snap = [] (float px) { return std::round (px * 4.0f) * 0.25f; };
    auto level = [&] (float db) { return snap (juce::jmap (juce::jlimit (-60.0f, 6.0f, db), -60.0f, 6.0f, 0.0f, b.getHeight())) * (db > 0.0f ? -1.0f : 1.0f); };   // negative = over
    auto depth = [&] (float db) { return snap (b.getHeight() * juce::jlimit (0.0f, 1.0f, -db / 24.0f)); };
    auto number = [] (float v) { return v > -99.0f ? juce::roundToInt (v * 10.0f) : -10000; };
    Shown s;
    s.level = { level (in[0]), level (in[1]), level (out[0]), level (out[1]), level (inHold), level (outHold) };
    s.gr = depth (gr);
    s.grHold = depth (grHold);
    s.text = { number (inHold), number (grHold), number (outHold) };
    return s;
}

void MeterView::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto b = barArea();
    shown = visible();
    const Look look { shown.text, { inHold > 0.0f, grHold < -0.05f, outHold > 0.0f } };
    still.draw (g, *this, getLocalBounds(), look, [&] (juce::Graphics& p) { paintStill (p, look); });

    // input and output: two slim grey bars each with a hold mark, coral when over 0 dB
    const juce::ColourGradient grey (t.spectrum.withAlpha (0.92f), 0.0f, b.getY(), t.textFaint.withAlpha (0.4f), 0.0f, b.getBottom(), false);
    auto pair = [&] (size_t first, float held, float x)
    {
        for (size_t c = 0; c < 2; ++c)
        {
            const auto slot = juce::Rectangle<float> (x - 6.4f + 8.0f * (float) c, b.getY(), 4.8f, b.getHeight());
            const float height = std::abs (shown.level[first + c]);
            if (height >= 0.5f)
            {
                g.setGradientFill (grey);
                if (shown.level[first + c] < 0.0f) g.setColour (t.danger);
                g.fillRoundedRectangle (slot.withTop (slot.getBottom() - height), juce::jmin (2.4f, height * 0.5f));
            }
            if (std::abs (held) >= 1.0f)
            {
                g.setColour (held < 0.0f ? t.danger : t.curve);
                g.fillRoundedRectangle (juce::Rectangle<float> (6.4f, 1.6f).withCentre ({ slot.getCentreX(), juce::jmax (slot.getY() + 0.8f, slot.getBottom() - std::abs (held)) }), 0.8f);
            }
        }
    };
    pair (0, shown.level[4], inX);
    pair (2, shown.level[5], outX);

    // gain reduction: one purple bar from the top, 0..24 dB, with a hold mark
    const auto slot = juce::Rectangle<float> (grX - 4.8f, b.getY(), 9.6f, b.getHeight());
    g.setColour (style::grColour());
    if (shown.gr >= 0.5f) g.fillRoundedRectangle (slot.withHeight (shown.gr), juce::jmin (4.8f, shown.gr * 0.5f));
    if (shown.grHold >= 1.0f)
        g.fillRoundedRectangle (juce::Rectangle<float> (11.2f, 1.6f).withCentre ({ grX, juce::jmin (slot.getBottom() - 0.8f, slot.getY() + shown.grHold) }), 0.8f);
}

/** The slots, the names below and the held values above. */
void MeterView::paintStill (juce::Graphics& g, const Look& look)
{
    const auto& t = st::Theme::get();
    const auto b = barArea();
    auto track = [&] (juce::Rectangle<float> r)
    {
        g.setColour (juce::Colours::black.withAlpha (0.42f));
        g.fillRoundedRectangle (r, r.getWidth() * 0.5f);
    };
    auto write = [&] (const juce::String& s, float x, float y, float size, juce::Colour c)
    {
        g.setFont (st::fonts::semibold (size));
        g.setColour (c);
        g.drawText (s, juce::Rectangle<float> (40.0f, 16.0f).withCentre ({ x, y }), juce::Justification::centred, false);
    };
    const float numberY = b.getY() - 13.4f, nameY = b.getBottom() + 12.4f;

    for (float x : { inX, outX })
        for (int c = 0; c < 2; ++c) track (juce::Rectangle<float> (x - 6.4f + 8.0f * (float) c, b.getY(), 4.8f, b.getHeight()));
    track (juce::Rectangle<float> (grX - 4.8f, b.getY(), 9.6f, b.getHeight()));

    auto level = [&] (int text, float hold, float x, bool over)
    {
        write (text > -10000 ? juce::String (hold, 1) : juce::String ("-inf"), x, numberY, 11.1f, over ? t.danger : t.silkInk);
    };
    level (look.text[0], inHold, inX, look.coloured[0]);
    level (look.text[2], outHold, outX, look.coloured[2]);
    write (look.coloured[1] ? juce::String (grHold, 1) : juce::String ("0.0"), grX, numberY, 11.1f, look.coloured[1] ? style::grColour() : t.silkInk);
    write ("In", inX, nameY, 11.6f, t.textFaint);
    write ("GR", grX, nameY, 11.6f, t.textFaint);
    write ("Out", outX, nameY, 11.6f, t.textFaint);
}

} // namespace stdc
