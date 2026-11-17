#pragma once

#include <JuceHeader.h>
#include "ui/MapaTheme.h"

/** État vide d'un onglet : un titre et une phrase, mêmes tailles et même ton partout. */
namespace EmptyState
{
inline void draw (juce::Graphics& g, juce::Rectangle<int> area, const juce::String& title, const juce::String& text)
{
    auto r = area.withSizeKeepingCentre (juce::jmin (juce::jmax (120, area.getWidth() - 40), 560), 64);
    g.setColour (MapaTheme::kText);
    g.setFont (juce::FontOptions (MapaTheme::kFontSection, juce::Font::bold));
    g.drawText (title, r.removeFromTop (26), juce::Justification::centred);
    g.setColour (MapaTheme::kTextMuted);
    g.setFont (juce::FontOptions (MapaTheme::kFontLabel));
    g.drawFittedText (text, r, juce::Justification::centredTop, 2);
}
} // namespace EmptyState
