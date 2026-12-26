#pragma once
#include "PluginProcessor.h"
#include "ui/Display.h"
#include "ui/Panels.h"

class StDcEditor : public st::EditorBase
{
public:
    explicit StDcEditor (StDcProcessor&);
    ~StDcEditor() override;

    static constexpr int designWidth = 1040, designHeight = 690;
    static constexpr int controlsY = 452, footerHeight = 40;

    /** Opens the Drum Multiview (every track with ST DC, plus the other ST plug-ins on those tracks). */
    void openMultiView() { if (multiView == nullptr) toggleMultiView(); }
    st::MultiView* getMultiView() noexcept { return multiView.get(); }
    stdc::ControlBar& getControlBar() noexcept { return controls; }
    stdc::PartWheel& getPartWheel() noexcept { return parts; }
    stdc::HistoryView& getHistory() noexcept { return history; }
    stdc::SpectrumView& getSpectrum() noexcept { return spectrum; }
    /** Tests: drops every kept picture, so the next painting draws the whole window anew. */
    void forgetPictures();
    void setDisplay (float rangeDb, float seconds);
    /** Recording / tests: stops the display clock; frames are then advanced with stepFrame (deterministic). */
    void driveFramesManually() { clock.reset(); }
    void stepFrame (double dt) { onFrame (dt); }

private:
    StDcProcessor& proc;
    stdc::HistoryView history;
    st::FrostPane spectrumGlass, kneeGlass, leftGlass, rightGlass;   // the level display shows through them, blurred
    stdc::PartWheel parts;
    stdc::SpectrumView spectrum;
    stdc::KneeView knee;
    stdc::MeterView meters;
    stdc::ControlBar controls;
    stdc::FooterBar footer;
    std::unique_ptr<st::MultiView> multiView;
    std::unique_ptr<st::FrameClock> clock;
    juce::Image backdrop;
    float backdropScale = 0.0f;
    int frostTurn = 0;               // whose turn it is to be blurred anew
    double sinceFrost = 0.0;
    std::array<int, 4> frosted { -1, -1, -1, -1 };          // per pane: the picture of the history it shows (HistoryView::getPictureCount) ...
    std::array<bool, 4> moved { true, true, true, true };   // ... and whether something was seen in it then

    void layout (juce::Rectangle<int> body) override;
    void paintBackground (juce::Graphics&, juce::Rectangle<int> area) override;
    std::function<void (juce::Graphics&, juce::Rectangle<int>)> backdropBehind();
    std::array<st::FrostPane*, 4> panes() { return { &spectrumGlass, &kneeGlass, &leftGlass, &rightGlass }; }
    void refreshGlass (double dt);
    void onFrame (double dt);
    void toggleMultiView();
};
