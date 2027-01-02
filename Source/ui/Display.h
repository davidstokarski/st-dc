#pragma once
#include "../PluginProcessor.h"
#include "HistoryRaster.h"
#include "Style.h"

namespace stdc
{

//==============================================================================
/** One line of text kept as outlines, with a dark edge so it reads on anything that moves below it. */
class EdgedText
{
public:
    void set (const juce::Font&, const juce::String&);
    float getWidth() const noexcept { return width; }
    /** Draws it with its left end at x, vertically centred on `centreY` (by the height of its digits). */
    void draw (juce::Graphics&, float x, float centreY, juce::Colour ink, float opacity = 1.0f) const;

private:
    juce::String text;
    float height = 0.0f, width = 0.0f, middle = 0.0f;
    juce::Path glyphs, edge;
};

//==============================================================================
/** The main display (level history), see HistoryRaster: input, output and gain reduction (purple) on one dB scale,
    newest at the right. The threshold is a warm-white line with a pill handle: anywhere along it, drag it vertically, double-click
    to type a value, Cmd-click (Ctrl on Windows) or Alt-click to reset, right-click for its menu. The running engine is named at
    the top left.

    Its background is transparent, it lies behind everything else, and its parts have fixed places in the window, so
    give it getDesignBounds(). */
class HistoryView : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit HistoryView (StDcProcessor&);
    ~HistoryView() override { letGo(); }        // (the window can close during a drag)

    /** Where it goes in the window (design px): from under the header down, the dB numbers included. */
    static juce::Rectangle<int> getDesignBounds() { return { 0, 43, 960, 509 }; }

    void tick (double dt);
    /** dB shown from the top (0 dB) to the bottom (-range). */
    void setRangeDb (float r) { rangeDb = r; repaint(); }
    float getRangeDb() const noexcept { return rangeDb; }
    void setSeconds (float s) { seconds = s; repaint(); }

    /** Counts up whenever the levels look different: what lies over them has something new to blur. */
    int getPictureCount() const noexcept { return pictures; }
    /** No levels below this y. */
    static int getLevelsBottom() noexcept;
    /** True while nothing moves in this part of it (the levels are all above). */
    bool isStillIn (juce::Rectangle<int> area) const { return raster.isStillIn (area.toFloat()); }

    void paint (juce::Graphics&) override;
    /** Drops every kept picture: the next painting draws it all anew. */
    void forgetPictures() { raster.forget(); stillScale.clear(); stillEngine.clear(); stillThreshold.clear(); }
    /** The picture itself (levels, gain reduction, grid) softened, without threshold, engine name and numbers: what
        frosted glass over it shows (st::FrostPane::setBehindPainter). Same coordinates as paint(), and next to free
        after it, since it reuses that picture. */
    void paintScene (juce::Graphics&);

    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hoverHandle = false; }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    /** The threshold's pill handle. */
    juce::Rectangle<float> handleBounds() const;

private:
    StDcProcessor& proc;
    st::HistoryReader reader;
    st::SmoothScroll scroll;
    HistoryRaster raster;
    float rangeDb = 48.0f, seconds = 4.0f;
    bool hoverHandle = false, dragging = false;
    st::Animated lit, valueAbove;       // handle pointed at or dragged; its value stands above it (no room below)
    float dragStartDb = 0.0f;
    st::PointerTrail trail;
    st::WheelTurn wheel;
    bool wheelOnHandle = false;         // where its turn began
    st::ValueEntry valueEntry;
    float shownThreshold = 1.0f;        // only tick() moves it, and has both places painted: the parameter can change at any time, also in between
    int shownEngine = -1, pictures = 0;
    EdgedText value;
    juce::Rectangle<float> chip;        // around the engine's name ...
    int chipEngine = -1;                // ... as measured for this one
    float chipNameWidth = 0.0f, chipAboutWidth = 0.0f;

    // what stands still over the moving levels
    st::StillPicture<std::array<float, 1>> stillScale;
    st::StillPicture<int> stillEngine;
    st::StillPicture<std::array<float, 4>> stillThreshold;

    float threshold() const;
    float dbToY (float db) const;
    juce::Rectangle<float> handleAt (float db) const;
    /** Is the threshold there: its line, all along, or the handle? */
    bool hits (juce::Point<float>) const;
    float gridStep() const noexcept { return rangeDb <= 30.0f ? 3.0f : (rangeDb <= 50.0f ? 6.0f : 12.0f); }
    juce::Rectangle<int> thresholdArea() const;
    void letGo();
    bool updateRaster();
    void layoutChip();
    void paintScale (juce::Graphics&);
    void paintThreshold (juce::Graphics&);
    void paintEngine (juce::Graphics&);
};

//==============================================================================
/** Input spectrum (FFT) with the amount of compression on top of it: the band between the input spectrum and the
    input minus the current gain reduction is lit purple. The side-chain high-pass is drawn as a dotted curve with a
    pill handle (drag sideways; double-click, Cmd- or Alt-click and right-click as for the threshold). While it is off only its name shows; point at it and the
    handle comes out. It paints only its contents: the glass below is a st::FrostPane of the same size. */
class SpectrumView : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit SpectrumView (StDcProcessor&);
    ~SpectrumView() override { letGo(); }

    /** Where it goes in the window (design px), and the corner radius of its glass. */
    static juce::Rectangle<int> getDesignBounds() { return { 16, 363, 282, 134 }; }
    static constexpr float glassRadius = 12.8f;

    void tick (double dt);
    void forgetPictures() { scaleImage = {}; imageScale = 0.0f; stillFilter.clear(); stillGain.clear(); }

    void resized() override { forgetPictures(); }
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hover = false; }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    StDcProcessor& proc;
    st::SpectrumAnalyzer input;
    st::LiveLevels live;
    bool hover = false, dragging = false;
    float dragStartX = 0.0f;
    st::PointerTrail trail;
    st::WheelTurn wheel;
    bool wheelOnHandle = false;
    st::ValueEntry valueEntry;
    float shownHz = 0.0f;
    st::Animated lit, out;              // handle pointed at or dragged; handle visible
    EdgedText name, value;
    juce::Image scaleImage, image;      // grid and frequency marks; the moving spectrum
    float scaleOfImages = 0.0f;
    float imageScale = 0.0f;            // the spectrum was drawn for; 0 = there is a new one to draw
    bool imageShrunk = false;           // it is drawn smaller than it is
    int imageTop = 0;                   // the image's first row
    std::vector<float> top, reduced, line, across, strength;    // one per pixel column (strength: per row)
    st::StillPicture<std::array<float, 3>> stillFilter;
    st::StillPicture<std::pair<juce::String, bool>> stillGain;
    static constexpr float minHz = 20.0f, maxHz = 20000.0f, minDb = -90.0f, maxDb = 0.0f;

    float frequency() const;
    bool isOn() const { return frequency() > 20.5f; }
    juce::Rectangle<float> plot() const;
    float hzToX (float hz) const;
    float xToHz (float x) const;
    juce::Rectangle<float> handleBounds() const;
    bool overHandle (juce::Point<float>) const;
    void letGo();
    void renderScale (float scale);
    void renderSpectrum (float scale, bool shrunk);
    void paintFilter (juce::Graphics&);
};

//==============================================================================
/** Transfer curve (input dB -> output dB) of the running engine, with the live detector level as a dot riding it. It
    paints only its contents: the glass below is a st::FrostPane of the same size. */
class KneeView : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit KneeView (StDcProcessor&);

    /** Where it goes in the window (design px), and the corner radius of its glass. */
    static juce::Rectangle<int> getDesignBounds() { return { 771, 366, 131, 131 }; }
    static constexpr float glassRadius = 12.8f;

    void tick (double dt);
    void forgetPictures() { still.clear(); }
    void paint (juce::Graphics&) override;

private:
    StDcProcessor& proc;
    st::LiveLevels live;
    float liveDb = -120.0f;
    CompSettings lastSettings;
    juce::Path curve;
    juce::Point<float> shownDot;
    st::StillPicture<CompSettings> still;       // all but the dot
    static constexpr float lo = -60.0f;
    juce::Rectangle<float> plotArea() const;
    juce::Point<float> dot() const;
    void paintStill (juce::Graphics&);
    void rebuild (juce::Rectangle<float>);
};

//==============================================================================
/** Input, gain reduction and output meters: slim peak bars with hold marks and the held values above. Click to reset. */
class MeterView : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit MeterView (StDcProcessor&);

    /** Where it goes in the window (design px). */
    static juce::Rectangle<int> getDesignBounds() { return { 944, 51, 88, 453 }; }

    void tick (double dt);
    void forgetPictures() { still.clear(); }
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    StDcProcessor& proc;
    st::LiveLevels live;
    std::array<float, 2> in { -120.0f, -120.0f }, out { -120.0f, -120.0f };
    float gr = 0.0f, inHold = -120.0f, outHold = -120.0f, grHold = 0.0f;
    double inHoldT = 0.0, outHoldT = 0.0, grHoldT = 0.0;

    struct Shown { std::array<float, 6> level {}; float gr = 0.0f, grHold = 0.0f; std::array<int, 3> text {}; } shown;
    struct Look { std::array<int, 3> text; std::array<bool, 3> coloured; bool operator== (const Look&) const = default; };
    st::StillPicture<Look> still;       // slots, names and numbers
    juce::Rectangle<float> barArea() const;
    Shown visible() const;
    void paintStill (juce::Graphics&, const Look&);
};

} // namespace stdc
