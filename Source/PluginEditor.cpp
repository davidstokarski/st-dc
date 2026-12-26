#include "PluginEditor.h"

using namespace stdc;

StDcEditor::StDcEditor (StDcProcessor& p)
    : EditorBase (p, designWidth, designHeight),
      proc (p), history (p),
      spectrumGlass (history, backdropBehind()), kneeGlass (history, backdropBehind()),
      leftGlass (history, backdropBehind()), rightGlass (history, backdropBehind()),
      parts (p), spectrum (p), knee (p), meters (p), controls (p), footer (p)
{
    header.setProductName ("DC");
    header.setLogoColour (st::Theme::get().silkMark);
    header.setMultiViewCallback ([this] { toggleMultiView(); });

    auto& content = getContent();
    for (juce::Component* c : { (juce::Component*) &history, (juce::Component*) &spectrumGlass, (juce::Component*) &kneeGlass,
                                (juce::Component*) &parts, (juce::Component*) &leftGlass, (juce::Component*) &rightGlass,
                                (juce::Component*) &meters, (juce::Component*) &spectrum, (juce::Component*) &knee,
                                (juce::Component*) &controls, (juce::Component*) &footer })
        content.addAndMakeVisible (c);

    for (auto* glass : panes())
    {
        glass->setBehindPainter ([this] (juce::Graphics& g) { history.paintScene (g); });   // without line, tag and numbers
        glass->setBackdropStandsStill (true);
        glass->setBufferedToImage (true);   // blurred anew by refreshGlass only, not whenever something above it moves
    }
    spectrumGlass.setRadius (SpectrumView::glassRadius);
    kneeGlass.setRadius (KneeView::glassRadius);
    for (auto* glass : { &leftGlass, &rightGlass }) glass->setRadius (ControlBar::glassRadius);
    footer.setBufferedToImage (true);
    header.setBufferedToImage (true);
    header.toFront (false);

    history.onTypeThreshold = [this] { if (auto* dial = controls.getKnob (ids::threshold)) dial->showTextEntry(); };
    footer.onMultiView = [this] { toggleMultiView(); };
    footer.onDisplayChanged = [this] (float r, float s) { setDisplay (r, s); };
    setDisplay ((float) (double) proc.uiState.getProperty ("displayRange", 48.0), (float) (double) proc.uiState.getProperty ("displaySeconds", 4.0));

    clock = std::make_unique<st::FrameClock> (history, [this] (double dt) { onFrame (dt); });
    relayout();
}

std::function<void (juce::Graphics&, juce::Rectangle<int>)> StDcEditor::backdropBehind()
{
    return [this] (juce::Graphics& g, juce::Rectangle<int>)
    {
        g.setOrigin (-HistoryView::getDesignBounds().getPosition());   // the panes paint in the display's coordinates
        paintBackground (g, { 0, 0, designWidth, designHeight });
    };
}

StDcEditor::~StDcEditor()
{
    clock.reset();
    multiView.reset();
}

void StDcEditor::onFrame (double dt)
{
    history.tick (dt);
    spectrum.tick (dt);
    knee.tick (dt);
    meters.tick (dt);
    parts.tick (dt);
    controls.tick (dt);
    refreshGlass (dt);
}

void StDcEditor::refreshGlass (double dt)
{
    // What is behind the glass is soft and dark: 20 times a second is plenty (the panes take turns, so no frame does it
    // all), and only when the levels behind a pane look different from what it shows.
    sinceFrost += dt;
    const int picture = history.getPictureCount();
    if (sinceFrost < 1.0 / 62.0 || std::all_of (frosted.begin(), frosted.end(), [picture] (int shown) { return shown == picture; })) return;
    sinceFrost = 0.0;
    frostTurn = (frostTurn + 1) % 3;
    auto refresh = [&] (size_t i)
    {
        if (frosted[i] == picture) return;
        frosted[i] = picture;
        auto& glass = *panes()[i];
        constexpr int reach = 20;       // px around it that the blur takes in
        const bool moves = ! history.isStillIn ((glass.getGlassBounds() - history.getPosition()).expanded (reach));
        // (once more after it has come to rest; and only down to where the blur can reach the levels)
        const auto area = glass.getLocalBounds().reduced (st::FrostPane::margin);
        if (moves || moved[i]) glass.repaint (area.withBottom (juce::jmin (area.getBottom(), history.getY() + history.getLevelsBottom() + reach - glass.getY())));
        moved[i] = moves;
    };
    if (frostTurn == 0) refresh (2);
    else if (frostTurn == 1) refresh (3);
    else { refresh (0); refresh (1); }
}

void StDcEditor::forgetPictures()
{
    history.forgetPictures();
    spectrum.forgetPictures();
    knee.forgetPictures();
    meters.forgetPictures();
    controls.forgetPictures();
    for (auto* glass : panes()) glass->repaint();
    for (juce::Component* c : { (juce::Component*) &parts, (juce::Component*) &header, (juce::Component*) &footer }) c->repaint();
    repaint();
}

void StDcEditor::setDisplay (float rangeDb, float seconds)
{
    proc.uiState.setProperty ("displayRange", rangeDb, nullptr);
    proc.uiState.setProperty ("displaySeconds", seconds, nullptr);
    history.setRangeDb (rangeDb);
    history.setSeconds (seconds);
    footer.setDisplay (rangeDb, seconds);
    for (auto* glass : panes()) glass->repaint();
}

void StDcEditor::toggleMultiView()
{
    if (multiView != nullptr) { multiView.reset(); return; }
    st::MultiView::Options o;
    o.title = "Drum Multiview";
    o.requiredKind = "ST DC";    // only drum tracks: tracks with an ST DC ...
    o.leftmostKind = "ST DC";    // ... with every other ST plug-in on them; the compressors line up in one column
    o.orderFor = [] (st::ProcessorBase& p)
    {
        // rows in kit order: bus, kick, snare, toms, cymbals, room, verb
        if (auto* dc = dynamic_cast<StDcProcessor*> (&p)) return dc->getRole();
        return kNumRoles;
    };
    multiView = std::make_unique<st::MultiView> (proc, o);
    multiView->onClose = [this]
    {
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<StDcEditor> (this)]
        {
            if (safe != nullptr && safe->multiView != nullptr) safe->toggleMultiView();
        });
    };
    getContent().addAndMakeVisible (*multiView);
    multiView->setBounds (getContent().getLocalBounds());
    multiView->toFront (true);
}

void StDcEditor::layout (juce::Rectangle<int>)
{
    const auto all = getContent().getLocalBounds();
    history.setBounds (HistoryView::getDesignBounds());
    meters.setBounds (MeterView::getDesignBounds());
    spectrumGlass.setGlassBounds (SpectrumView::getDesignBounds());
    spectrum.setBounds (spectrumGlass.getGlassBounds());
    kneeGlass.setGlassBounds (KneeView::getDesignBounds());
    knee.setBounds (kneeGlass.getGlassBounds());
    controls.setBounds (0, controlsY, designWidth, ControlBar::height);
    leftGlass.setGlassBounds (ControlBar::getGlassBounds (0) + controls.getPosition());
    rightGlass.setGlassBounds (ControlBar::getGlassBounds (1) + controls.getPosition());
    // the arc shares its centre with the dial; its ends go under the glass
    parts.setBounds (designWidth / 2 - (int) PartWheel::centreX, leftGlass.getGlassBounds().getY() - PartWheel::height,
                     PartWheel::width, PartWheel::height);
    footer.setBounds (all.withTop (designHeight - footerHeight));
    if (multiView != nullptr) multiView->setBounds (all);
}

void StDcEditor::paintBackground (juce::Graphics& g, juce::Rectangle<int> area)
{
    // static: render once per physical scale, blit afterwards (it sits behind everything that animates)
    const float pixelScale = juce::jmax (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const auto full = getContent().getLocalBounds();
    if (backdrop.isNull() || std::abs (pixelScale - backdropScale) > 0.01f)
    {
        backdropScale = pixelScale;
        backdrop = juce::Image (juce::Image::RGB, juce::roundToInt ((float) full.getWidth() * pixelScale),
                                juce::roundToInt ((float) full.getHeight() * pixelScale), true);   // (its last row may be half covered)
        {
            juce::Graphics bg (backdrop);
            bg.addTransform (juce::AffineTransform::scale (pixelScale));
            style::paintBackdrop (bg, full.toFloat(), (float) headerHeight - 0.8f, (float) footerHeight);
        }
        // a trace of noise, so the long dark gradient shows no bands
        juce::Random rng (0x5717);
        juce::Image::BitmapData bd (backdrop, juce::Image::BitmapData::readWrite);
        for (int y = 0; y < bd.height; ++y)
            for (int x = 0; x < bd.width; ++x)
            {
                auto* p = bd.getPixelPointer (x, y);
                const float n = rng.nextFloat() + rng.nextFloat() - 0.5f;
                for (int c = 0; c < 3; ++c) p[c] = (juce::uint8) juce::jlimit (0, 255, (int) std::floor ((float) p[c] + n));
            }
    }
    g.setOpacity (1.0f);
    g.drawImage (backdrop, area.toFloat(), juce::RectanglePlacement::stretchToFit);
}
