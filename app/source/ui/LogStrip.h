#pragma once

#include <JuceHeader.h>
#include "ui/MapaTheme.h"
#include "core/Text.h"

/** Ligne de journal repliée : le dernier message, et un clic pour ouvrir ou fermer le journal complet. */
class LogStrip : public juce::Component, public juce::SettableTooltipClient
{
public:
    LogStrip() { setMouseCursor (juce::MouseCursor::PointingHandCursor); setTooltip ("Journal des événements · clic pour ouvrir ou fermer"_u8); }
    std::function<void()> onClick;
    void setLast (const juce::String& s) { if (last != s) { last = s; repaint(); } }
    void setExpanded (bool e) { if (expanded != e) { expanded = e; repaint(); } }

    void paint (juce::Graphics& g) override
    {
        using namespace MapaTheme;
        g.fillAll (kPanel);
        g.setColour (kBorder);
        g.drawHorizontalLine (0, 0, (float) getWidth());
        auto r = getLocalBounds().reduced (kHPad, 0);
        g.setColour (kHint);
        g.setFont (juce::FontOptions (kFontSmall));
        const juce::String label = expanded ? "Masquer le journal"_u8 : "Journal";
        g.drawText (label, r.removeFromRight (120), juce::Justification::centredRight);
        r.removeFromRight (kGap);
        g.setColour (kTextMuted);
        g.setFont (monoFont (kFontMono));
        g.drawText (last, r, juce::Justification::centredLeft, true);
    }
    void mouseUp (const juce::MouseEvent& e) override { if (getLocalBounds().contains (e.getPosition()) && onClick) onClick(); }

private:
    juce::String last;
    bool expanded = false;
};
