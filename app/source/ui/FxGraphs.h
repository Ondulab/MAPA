#pragma once
#include <JuceHeader.h>
#include "mapa_fx.h"
#include "midi/MidiLearn.h"
#include "nodes/FxStatus.h"

/** Ce que les visuels du panneau Effets demandent au panneau (oiseau affiché, envoi, MIDI, état). */
struct FxGraphHost
{
    virtual ~FxGraphHost() = default;
    virtual const mapa_fx_config_t& graphConfig() const = 0;
    virtual void graphEdit (mapa_fx_config_t) = 0;
    virtual MidiLearn& graphMidi() = 0;
    virtual juce::String graphMac() const = 0;
    virtual juce::String graphBirdName() const = 0;
    virtual bool graphDimmed() const = 0;           // hors ligne, firmware ancien, chaîne contournée
    virtual bool graphAvailable (int column) const = 0;
    virtual FxStatus::State graphStatus() const = 0;
    virtual float graphReductionPeak() const = 0;
    virtual void graphHandlePicked (int column, int handle) = 0;
};

/**
 * Visuel d'un module du panneau Effets : un dessin qui montre ce qu'on entend et des poignées qu'on glisse.
 * Gestes communs : glisser = régler, molette = paramètre secondaire (Maj : pas fin), double-clic = valeur par
 * défaut, clic droit sur une poignée = menu MIDI de ses paramètres, mode Map = un clic arme le premier.
 * Module OFF : dessin estompé (ce qu'on entendrait), poignées grises ; le premier geste l'active.
 */
class FxGraph : public juce::Component, public juce::SettableTooltipClient
{
public:
    FxGraph (FxGraphHost& h, int col) : host (h), column (col) {}
    static std::unique_ptr<FxGraph> create (FxGraphHost&, int column);

    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    struct Handle { juce::Point<float> pos; int shape = 0; juce::String label; }; // 0 rond, 1 triangle, 2 losange
    struct Control { MidiLearn::Target::Kind kind; int id; juce::String label; };

protected:
    virtual int numHandles() const = 0;
    virtual Handle handle (int) const = 0;
    virtual void drag (int handle, juce::Point<float>, mapa_fx_config_t&) = 0;
    virtual bool wheel (int /*handle*/, float /*steps*/, mapa_fx_config_t&) { return false; }
    virtual void reset (int handle, mapa_fx_config_t&) = 0;
    virtual std::vector<Control> controls (int handle) const = 0;
    virtual juce::String describe (int handle) const = 0;
    virtual void paintGraph (juce::Graphics&, juce::Rectangle<float> plot, bool on) = 0;
    virtual juce::Rectangle<float> plot() const;
    /** Toucher un module l'active : on entend toujours ce qu'on règle (la chaîne contournée reste contournée). */
    virtual void beforeEdit (mapa_fx_config_t&);

    const mapa_fx_config_t& config() const { return host.graphConfig(); }
    bool on() const;
    int handleAt (juce::Point<float>) const;
    void apply (const std::function<void (mapa_fx_config_t&)>&);
    void showMidiMenu (int handle);

    FxGraphHost& host;
    const int column;
    int dragging = -1, hover = -1;
};
