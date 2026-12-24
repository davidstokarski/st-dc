#pragma once
#include "../PluginProcessor.h"

namespace stdc
{

/** ST DC's card in the Drum Multiview (st::MultiView via StDcProcessor::createStripView): the drum part in a ring that
    shows the gain reduction. With more room the hits of the last seconds beside it, what is taken off each in purple, and
    the threshold line, to drag when the card is open; the drum parts to pick from stand above its knobs. */
class DcStrip : public st::CardView
{
public:
    explicit DcStrip (StDcProcessor&);

    /** Where a drum part's symbol is in the open card (to click it). */
    juce::Point<float> getPartCentre (int role) const { return partArea (role, headingArea()).getCentre(); }

private:
    StDcProcessor& proc;
    st::card::History history;
    mutable std::vector<float> level, change;

    static constexpr float rangeDb = 46.0f;
    static juce::Rectangle<float> hitsArea (juce::Rectangle<float> r) { return r.withTrimmedLeft (92.0f).withTrimmedRight (10.0f); }
    static float yOf (float db, juce::Rectangle<float> r) { return r.getY() + r.getHeight() * (0.16f - 0.62f * db / rangeDb); }
    juce::Rectangle<float> partArea (int role, juce::Rectangle<float> heading) const;
    void paintPicture (juce::Graphics&, juce::Rectangle<float>, Mode) override;
    void paintHeading (juce::Graphics&, juce::Rectangle<float>) override;
    bool headingPressed (juce::Point<float>, juce::Rectangle<float>) override;
    Heading getHeading() const override;
    bool advance (double dt) override { return history.update (dt); }
    std::vector<Handle> getHandles (juce::Rectangle<float>) const override;
    std::vector<KnobSpec> getKnobs() const override;
};

} // namespace stdc
