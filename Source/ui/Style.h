#pragma once
#include "../Roles.h"

namespace stdc::style
{

/** ST DC's identity: the family's near-black graphite in the silk style, warm white (Theme::accent) for everything you set
    (knobs, threshold, the selected drum part, lit buttons), purple (grColour) for gain reduction, grey levels.
    Called once from the processor constructor. */
void applyTheme();

/** The window backdrop: graphite at the top fading to near-black, soft light, vignette.
    No texture. */
void paintBackdrop (juce::Graphics&, juce::Rectangle<float> area);

/** Footer tray: dark, rounded top corners, faint fade and a faded top edge light. */
void paintTray (juce::Graphics&, juce::Rectangle<float> area);

/** Gain-reduction colour (purple). */
juce::Colour grColour();

/** Small line glyph for a drum part (kick, snare, tom...), stroke style, in `area`. */
void drawRoleGlyph (juce::Graphics&, int role, juce::Rectangle<float> area, juce::Colour, float stroke = 1.4f);

} // namespace stdc::style
