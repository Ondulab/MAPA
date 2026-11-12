#pragma once

#include <JuceHeader.h>

#include "core/AppContext.h"

/**
 * Plan de la salle (mètres) : nœuds déplaçables, halo de niveau, sélection.
 * Mode 1 : le plan est une console de mixage géographique (pas encore de
 * DBAP — phase 3). Glisser : déplacer · double-clic : identifier ·
 * clic droit : menu (renommer, couleur, MIDI learn, oublier).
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

    std::function<void (const juce::String& mac)> onRenameRequest;

private:
    void timerCallback() override;
    juce::Rectangle<float> roomRect() const;
    juce::Point<float> toScreen (float xm, float ym) const;
    juce::Point<float> toRoom (juce::Point<float> p) const;
    juce::String nodeAt (juce::Point<float> p) const;
    void showNodeMenu (const juce::String& mac);

    AppContext& ctx;
    std::vector<NodeInfo> snap;
    juce::String dragMac;
    juce::Point<float> dragOffset;
    static constexpr float kNodeRadius = 17.0f;
};
