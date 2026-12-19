#pragma once
#include "../PluginProcessor.h"
#include "Style.h"

namespace stdc
{

/** A level history drawn as fine threads: the input as a soft grey body with a faint edge, the output as one clear line
    with fainter lines nested below it, and the gain reduction hanging from 0 dB as nested threads with a soft fill and
    glow. Everything fades out at the left, at the live (right) edge and towards the bottom; nothing stops abruptly.

    It writes the pixels itself, column by column, into one image at the display's resolution: the whole picture is a
    function of x, so some twenty soft lines, fills and fades cost a fraction of what stroking paths would. */
class HistoryRaster
{
public:
    /** Where things go, in the coordinates of the component that draws it. */
    struct Layout
    {
        juce::Rectangle<float> area;                  // what the image covers; newest at its right edge
        float zeroY = 0.0f, pxPerDb = 1.0f;           // y of 0 dB; px down per dB
        float threadFloor = 0.0f;                     // the nested output lines lean towards this y
        float fadeFrom = 0.0f, fadeTo = 1.0f;         // the levels fade out between these two y
        float bodyTop = 0.0f, bodyBottom = 1.0f;      // the input body thins out between these two y
        float gainDepth = 1.0f;                       // the fill of the gain reduction thins out over this many px
        float leftFade = 1.0f, rightFade = 1.0f;      // px
        float unit = 1.0f;                            // width of a fine line (px); glow and outlines follow it
        float columnPx = 3.0f;                        // how many px one point of the lines stands for
        int outputThreads = 5, gainThreads = 5;       // nested lines besides the main one
        float gridStepDb = 0.0f, rangeDb = 48.0f;     // faint lines every so many dB, and at 0 dB (0 = none)

        bool operator== (const Layout&) const noexcept;
    };

    /** The history as it stands at display position `position` (absolute frame index, see st::SmoothScroll), with
        `framesPerPixel` frames to a px. Cheap: the pixels are only written when it is drawn, and only once. */
    void set (const st::HistoryReader&, double position, double framesPerPixel, const Layout&);

    /** `owner` = the component being painted (its place on the pixel grid keeps the fine lines sharp). */
    void draw (juce::Graphics&, const juce::Component& owner);
    /** The same picture averaged down to a few px, only where the graphics' clip is: for what is blurred anyway. */
    void drawSoft (juce::Graphics&, const juce::Component& owner);

private:
    const st::HistoryReader* reader = nullptr;
    Layout layout;
    double position = 0.0, framesPerPixel = 1.0;
    bool dirty = true;

    juce::Image image;
    float scale = 0.0f;                 // image px per px
    juce::Point<float> phase;           // where the component starts between two device px
    juce::Point<int> origin;            // device px from the component's corner to the image's

    struct Point { float in, out, gain; };
    std::vector<Point> points, slopes;
    std::vector<float> in, out, gain, presence, edge, gridEdge, softIn, softGain, line;   // one per pixel column
    std::vector<float> glow, glowScratch, glowRow[2], rowFade, bodyStart;
    int glowW = 0, glowH = 0;
    float glowCell = 1.0f;

    void prepare (juce::Graphics&, const juce::Component&);
    bool sample();
    void render();
    void renderGlow();
    float toImageY (float y) const noexcept { return y * scale + phase.y - (float) origin.y; }
    float levelFade (float imageY) const noexcept;
};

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
    newest at the right. The threshold is a warm-white line with a pill handle: drag it vertically,
    double-click types a value, Cmd-click (Ctrl on Windows) or Alt-click resets. The running engine is named at the top left.

    Its background is transparent, it lies behind everything else, and its parts have fixed places in the window, so
    give it getDesignBounds(). */
class HistoryView : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit HistoryView (StDcProcessor&);

    /** Where it goes in the window (design px): from under the header down, the dB numbers included. */
    static juce::Rectangle<int> getDesignBounds() { return { 0, 43, 960, 509 }; }

    /** Double-click on the threshold handle: open the text entry for the threshold (the editor has the dial for it). */
    std::function<void()> onTypeThreshold;

    void tick (double dt);
    /** dB shown from the top (0 dB) to the bottom (-range). */
    void setRangeDb (float r) { rangeDb = r; repaint(); }
    float getRangeDb() const noexcept { return rangeDb; }
    void setSeconds (float s) { seconds = s; repaint(); }
    /** No longer used: the plot always runs from the left edge of the window to the meters. */
    void setPlotRight (float) {}
    void setPlotLeft (float) {}

    void paint (juce::Graphics&) override;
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

private:
    StDcProcessor& proc;
    st::HistoryReader reader;
    st::SmoothScroll scroll;
    HistoryRaster raster;
    float rangeDb = 48.0f, seconds = 4.0f;
    bool hoverHandle = false, dragging = false;
    st::Animated lit, valueAbove;       // handle pointed at or dragged; its value stands above it (no room below)
    float dragStartDb = 0.0f, dragStartY = 0.0f;
    float shownThreshold = 1.0f;
    int shownEngine = -1;
    EdgedText value;

    float threshold() const;
    float dbToY (float db) const;
    float gridStep() const noexcept { return rangeDb <= 30.0f ? 3.0f : (rangeDb <= 50.0f ? 6.0f : 12.0f); }
    juce::Rectangle<float> handleBounds() const;
    void resetThreshold();
    void updateRaster();
    void repaintPlot();
    void paintThreshold (juce::Graphics&);
    void paintEngine (juce::Graphics&);
};

//==============================================================================
/** Input spectrum (FFT) with the amount of compression on top of it: the band between the input spectrum and the
    input minus the current gain reduction is lit purple. The side-chain high-pass is drawn as a dotted curve with a
    pill handle (drag sideways; double-click turns it off). While it is off only its name shows; point at it and the
    handle comes out. It paints only its contents: the glass below is a st::FrostPane of the same size. */
class SpectrumView : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit SpectrumView (StDcProcessor&);

    /** Where it goes in the window (design px), and the corner radius of its glass. */
    static juce::Rectangle<int> getDesignBounds() { return { 16, 363, 282, 134 }; }
    static constexpr float glassRadius = 12.8f;

    void tick (double dt);

    void resized() override { scaleImage = {}; }
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hover = false; }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    StDcProcessor& proc;
    st::SpectrumAnalyzer input;
    st::LiveLevels live;
    bool hover = false, dragging = false;
    float grabX = 0.0f;                 // from the filter's frequency to where the pointer took the handle
    float shownHz = 0.0f;
    st::Animated lit, out;              // handle pointed at or dragged; handle visible
    EdgedText name, value;
    juce::Image scaleImage, image;      // grid and frequency marks; the moving spectrum
    float scaleOfImages = 0.0f;
    std::vector<float> top, reduced, line, across, softTop, softReduced;   // one per pixel column
    static constexpr float minHz = 20.0f, maxHz = 20000.0f, minDb = -90.0f, maxDb = 0.0f;

    float frequency() const;
    bool isOn() const { return frequency() > 20.5f; }
    juce::Rectangle<float> plot() const;
    float hzToX (float hz) const;
    float xToHz (float x) const;
    juce::Rectangle<float> handleBounds() const;
    bool overHandle (juce::Point<float>) const;
    void renderScale (float scale);
    void renderSpectrum (float scale);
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
    void paint (juce::Graphics&) override;

private:
    StDcProcessor& proc;
    st::LiveLevels live;
    float liveDb = -120.0f;
    CompSettings lastSettings;
    juce::Path curve;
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
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    StDcProcessor& proc;
    st::LiveLevels live;
    std::array<float, 2> in { -120.0f, -120.0f }, out { -120.0f, -120.0f };
    float gr = 0.0f, inHold = -120.0f, outHold = -120.0f, grHold = 0.0f;
    double inHoldT = 0.0, outHoldT = 0.0, grHoldT = 0.0;

    struct Shown { std::array<float, 6> level {}; float gr = 0.0f, grHold = 0.0f; std::array<int, 3> text {}; } shown;
    juce::Rectangle<float> barArea() const;
    Shown visible() const;
};

} // namespace stdc
