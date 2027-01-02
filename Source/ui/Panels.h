#pragma once
#include "Display.h"

namespace stdc
{

/** The part wheel: the seven drum parts in kit order on an arc of dark glass over the Threshold dial. The selected part
    sits in a warm white lit circle that glides to the next one; its name stands above the arc, and so does the name of a
    part under the pointer. Picking a part switches the engine and moves the controls to that part's starting point (one
    undo step); a right-click offers to keep the settings.

    Only the drawn band takes the mouse. Everything is cached: a glide repaints the light and the glyphs it passes. */
class PartWheel : public juce::Component
{
public:
    explicit PartWheel (StDcProcessor&);

    static constexpr int width = 340, height = 135;
    /** Where the centre of the arc (and of the dial) is, in local coordinates. */
    static constexpr float centreX = 170.0f, centreY = 176.8f;

    void tick (double dt);
    void paint (juce::Graphics&) override;
    void resized() override;
    bool hitTest (int x, int y) override { return partAt ({ (float) x, (float) y }) >= 0; }
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

    /** The part whose stretch of the band is here (local coordinates), -1 = not on the band. */
    int partAt (juce::Point<float>) const;
    /** The middle of a part's glyph (local coordinates). */
    juce::Point<float> getPartCentre (float index) const;
    /** The name written above the arc now: the part under the pointer, or the selected one. */
    juce::String getShownName() const { return getRoleInfo (shown).name; }

    /** The right-click menu of a part: select it with its starting point, or keep the current settings. */
    juce::PopupMenu buildMenu (int part) const;

private:
    /** One part of the band: takes the mouse, keyboard focus and screen readers for it; the wheel draws it. */
    struct Part : public juce::Component, public juce::SettableTooltipClient
    {
        Part (PartWheel&, int index);
        bool hitTest (int x, int y) override { return wheel.partAt ({ (float) x, (float) y }) == index; }
        void mouseEnter (const juce::MouseEvent&) override { wheel.hover = index; }
        void mouseExit (const juce::MouseEvent&) override  { if (wheel.hover == index) wheel.hover = -1; }
        void mouseDown (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;
        std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

        PartWheel& wheel;
        const int index;
    };

    StDcProcessor& proc;
    std::array<std::unique_ptr<Part>, (size_t) kNumRoles> parts;
    juce::Path band;
    int hover = -1, role = 0, shown = 0, before = 0;   // `before` = the name that is fading out
    st::Animated lit, nameFade;
    std::array<st::Animated, (size_t) kNumRoles> bright;
    juce::Image base;                // the band and its shadow for one pixel scale
    float baseScale = 0.0f;

    float closeness (int part) const { return juce::jmax (0.0f, 1.0f - std::abs (lit.current - (float) part)); }
    juce::Rectangle<int> around (float index, float radius) const;
    juce::Rectangle<int> nameArea() const;
    void renderBase (float scale);
    void select (int part) { proc.selectRole (part); }
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PartWheel)
};

//==============================================================================
/** The knob of the glass panels: st::Knob with every gesture, drawn as a dark face in a thin open outline with a warm
    white value arc (a dot at the minimum). The caption turns into the value while the knob is hovered or dragged. */
class PanelKnob : public st::Knob
{
public:
    PanelKnob (juce::RangedAudioParameter&, juce::UndoManager*, const juce::String& label);
    /** The arc starts at the centre (gains), where a short mark stands for zero. */
    void setFromCentre (bool b) { fromCentre = b; repaint(); }
    /** Puts the middle of the face here (parent coordinates); the caption follows below. */
    void place (float centreX, float centreY, int width);
    void paint (juce::Graphics&) override;

private:
    const juce::String caption;
    juce::Point<float> centre;
    bool fromCentre = false;
    static constexpr float radius = 20.8f;
    static constexpr int captionHeight = 20;   // where st::Knob opens its text field
    static constexpr float captionDrop = 41.2f;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PanelKnob)
};

//==============================================================================
/** The large Threshold dial between the panels: an st::Knob in every gesture, with the value written in the middle.
    The 73 ticks around it are a meter (0..18 dB), lit in purple by the live gain reduction, which is also written in the
    open bottom. Only the ticks and the text that change are drawn again. */
class ThresholdDial : public st::Knob
{
public:
    explicit ThresholdDial (StDcProcessor&);
    static constexpr int size = 200;
    static constexpr float centreY = 104.8f, outerRadius = 76.8f;

    void tick (double dt);
    void forgetPictures() { still.clear(); stillText.clear(); }
    void paint (juce::Graphics&) override;
    bool hitTest (int x, int y) override;
    void childBoundsChanged (juce::Component*) override;

private:
    st::LiveLevels live;
    static constexpr int numTicks = 73;
    static constexpr float fullScaleDb = 18.0f;
    float lit = 0.0f;                // ticks lit, with a fraction for the one that is fading in
    juce::String liveText;
    double sinceText = 1.0;
    juce::Image base;                // shadow, disc, unlit ticks and face for one pixel scale
    float baseScale = 0.0f;
    st::StillPicture<std::tuple<juce::String, float, bool, bool>> still;   // all but the ring and the live number
    st::StillPicture<juce::String> stillText;

    juce::Point<float> middle() const { return { (float) size * 0.5f, centreY }; }
    juce::Rectangle<int> textArea() const { return juce::Rectangle<int> (80, 20).withCentre ({ size / 2, juce::roundToInt (centreY + 53.2f) }); }
    void paintStill (juce::Graphics&, const juce::String& value);
    void renderBase (float scale);
    void addTick (juce::Path&, int index) const;
    juce::Rectangle<int> tickArea (int first, int last) const;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ThresholdDial)
};

//==============================================================================
/** The compressor controls at the bottom of the window: what sits on the two glass panels (level, curve and timing left,
    colour, output and side chain right) and the Threshold dial over the gap between them. The frosted glass itself
    belongs to the editor (getGlassBounds), which also calls tick() every frame. */
class ControlBar : public juce::Component
{
public:
    explicit ControlBar (StDcProcessor&);
    static constexpr int height = 198;
    static constexpr float glassRadius = 16.0f;

    void tick (double dt) { dial->tick (dt); autoGain.showGain(); }
    void forgetPictures();
    void resized() override;

    /** The two sheets of glass, 0 = left, 1 = right (local coordinates of this panel). */
    static juce::Rectangle<int> getGlassBounds (int side) { return { side == 0 ? 16 : 526, 63, 498, 125 }; }
    st::Knob* getKnob (const juce::String& paramId) const;

private:
    /** The controls of one sheet of glass, cached as an image: the live dial next to them never redraws them. */
    struct Side : public juce::Component
    {
        Side() { setBufferedToImage (true); }
        std::vector<float> dividers;
        void paint (juce::Graphics&) override;
    };

    /** A click goes through StDcProcessor::setAutoGain. */
    struct AutoGainChip : public st::ToggleChip
    {
        explicit AutoGainChip (StDcProcessor&);
        void mouseUp (const juce::MouseEvent&) override;
        void showGain();
        StDcProcessor& proc;
        int shown = -10000;
    };

    StDcProcessor& proc;
    Side left, right;
    std::vector<std::unique_ptr<st::Knob>> knobs;
    ThresholdDial* dial = nullptr;   // one of the knobs
    std::unique_ptr<st::Dropdown> engine, character;
    std::unique_ptr<st::ToggleChip> autoRelease, external;
    AutoGainChip autoGain { proc };

    PanelKnob& knob (Side&, const juce::String& id, const char* label, const char* tip);
};

//==============================================================================
/** Bottom strip: oversampling, display range / time, the drum multiview, Delta, bypass. */
class FooterBar : public juce::Component
{
public:
    explicit FooterBar (StDcProcessor&);
    std::function<void()> onMultiView;
    std::function<void (float rangeDb, float seconds)> onDisplayChanged;
    void setDisplay (float rangeDb, float seconds);

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    st::Dropdown quality;
    st::FlatButton range { "", "Level display range" }, speed { "", "How much time the level display shows" };
    /** Plain text that opens something. */
    struct TextLink : public juce::Button
    {
        TextLink (const juce::String& text, const juce::String& tooltip);
        void paintButton (juce::Graphics&, bool highlighted, bool down) override;
    } multi { "Drum Multiview", "Every drum track with ST DC, and the other ST plug-ins on those tracks" };
    /** Plain text; a small light comes on in front of it. */
    struct LightChip : public st::ToggleChip
    {
        LightChip (juce::RangedAudioParameter&, juce::UndoManager*, const juce::String& text);
        void paint (juce::Graphics&) override;
        const juce::String name;
    } delta, bypass;
    float rangeDb = 48.0f, seconds = 4.0f;
    void refreshText();
};

} // namespace stdc
