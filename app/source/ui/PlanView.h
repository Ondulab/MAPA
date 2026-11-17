#pragma once

#include <JuceHeader.h>

#include "core/AppContext.h"

/**
 * Plan de la salle (mètres) : nœuds déplaçables, halo de niveau, sélection.
 * Glisser : déplacer · double-clic : identifier · molette : gain · clic droit : menu commun (NodeMenu).
 */
class PlanView : public juce::Component, private juce::Timer
{
public:
    explicit PlanView (AppContext& ctx);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    void timerCallback() override;
    juce::Rectangle<float> roomRect() const;
    juce::Point<float> toScreen (float xm, float ym) const;
    juce::Point<float> toRoom (juce::Point<float> p) const;
    juce::String nodeAt (juce::Point<float> p) const;
    void showNodeMenu (const juce::String& mac);
    void showRoomMenu();

    AppContext& ctx;
    std::vector<NodeInfo> snap;
    juce::String dragMac;
    juce::Point<float> dragOffset;
    static constexpr float kNodeRadius = 17.0f;
};
