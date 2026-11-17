#pragma once

#include <JuceHeader.h>

#include "core/AppContext.h"

/**
 * Plan de la salle (mètres) : nœuds déplaçables, halo de niveau, sélection.
 * Glisser : déplacer · double-clic : identifier · molette : gain · clic droit : menu commun (NodeMenu).
 * Sources spatiales (plan 0.3, lot 5) : carrés colorés selon la voie (lime rendu, cyan matrice, ambre direct),
 * trajectoire en pointillés, position suivie pendant la lecture ; glisser = déplacer (en direct pour la
 * matrice), clic droit = réglages, tracer la trajectoire, rendre ou placer dans le montage.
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

    // sources spatiales
    struct SourceSnap { uint32_t id; juce::String name; int mode; juce::Point<float> at; std::vector<juce::Point<float>> path; };
    std::vector<SourceSnap> sourceSnapshot() const;
    uint32_t sourceAt (juce::Point<float> p) const;
    void showSourceMenu (uint32_t id);
    void editSource (uint32_t id);
    void toggleLive();
    uint32_t dragSource = 0, drawingSource = 0;
    juce::Point<float> sourceDragOffset, sourceDragStartRoom;
    std::vector<juce::Point<float>> drawPoints; // trajectoire en cours de tracé (mètres)

    AppContext& ctx;
    std::vector<NodeInfo> snap;
    juce::String dragMac;
    juce::Point<float> dragOffset;
    static constexpr float kNodeRadius = 17.0f;
};
