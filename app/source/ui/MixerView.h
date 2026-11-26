#pragma once

#include <JuceHeader.h>

#include "core/AppContext.h"
#include "ui/MidiControls.h"
#include "ui/EffectsPanel.h"
#include "nodes/FxStatus.h"

/**
 * Une tranche par oiseau, étroite (refonte du 16/11/2026) : fader-barre sans poignée (MIDI learn au clic droit),
 * vumètre, quatre pastilles d'effets (EQ, écho, réverb, limiteur : clic = ON / OFF, clic droit = MIDI), réduction du
 * limiteur, mute / solo. Toucher la tranche (fader compris) la sélectionne : le panneau Effets en dessous la suit.
 * Clic droit sur le fond : menu commun de l'oiseau. Le diagnostic réseau est dans l'onglet Oiseaux.
 */
class MixerStrip : public juce::Component
{
public:
    MixerStrip (AppContext& ctx, const juce::String& mac);
    ~MixerStrip() override;

    void update (const NodeInfo& n, bool online);
    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;

    const juce::String mac;

private:
    void toggleModule (int column);
    AppContext& ctx;
    /** Toucher n'importe quel contrôle de la tranche la sélectionne (écouteur séparé : la tranche ne s'écoute pas elle-même). */
    struct SelectOnTouch : juce::MouseListener
    {
        MixerStrip& strip;
        explicit SelectOnTouch (MixerStrip& s) : strip (s) {}
        void mouseDown (const juce::MouseEvent&) override { strip.ctx.selectedMac = strip.mac; }
    } selectOnTouch { *this };
    MidiSlider fader { juce::Slider::LinearVertical, juce::Slider::NoTextBox };
    MidiButton muteButton { "M" }, soloButton { "S" };
    std::array<MidiButton, FxSummary::kColumns> fxButtons;
    NodeInfo info;
    bool online = false;
    bool clipping = false; // crête saturée récente (NodeInfo::clipping)
    FxStatus::State fxState;
    FxStatus::PeakHold reductionPeak;
    float reductionDb = 0, reductionPeakDb = 0;
    juce::String midiDesc;
    juce::Rectangle<int> meterArea, titleArea, dbArea, statusArea, reductionArea;
};

/** Onglet Mixer : tranches défilantes, panneau Effets de l'oiseau sélectionné en dessous (repliable). */
class MixerView : public juce::Component, private juce::Timer
{
public:
    explicit MixerView (AppContext& ctx);
    void paint (juce::Graphics&) override;
    void resized() override;
    EffectsPanel& effects() { return fx; }

private:
    void timerCallback() override;

    AppContext& ctx;
    juce::Viewport viewport;
    juce::Component content;
    std::vector<std::unique_ptr<MixerStrip>> strips;
    EffectsPanel fx { ctx };
    juce::String lastSelected;
};
