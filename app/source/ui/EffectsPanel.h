#pragma once
#include "core/AppContext.h"
#include "ui/MidiControls.h"
#include "ui/MapaTheme.h"
#include "ui/FxGraphs.h"
#include "nodes/FxParameters.h"
#include "nodes/FxStatus.h"
#include "nodes/FxSettings.h"
#include "nodes/FxSummary.h"

/**
 * Panneau Effets, ancré sous le mixer (la « tranche sélectionnée » des consoles, refonte du 16/11/2026) : il montre
 * toujours l'oiseau sélectionné (tranche, plan, onglet Oiseaux, KEY1, MIDI) ; plus de fenêtre séparée, plus de
 * « suivre la sélection ». Quatre modules côte à côte, toujours visibles, dans l'ordre fixe de la chaîne :
 * Égaliseur (coupe-bas, coupe-haut et trois bandes sur une seule courbe, un seul ON), Écho, Réverbération,
 * Limiteur. Chaque module : en-tête (nom, ON / OFF), visuel manipulable (FxGraph) et barres (grammaire Sp3ctra,
 * valeur dans une boîte fixe à droite). Toucher l'égaliseur l'active. En-tête du panneau : oiseau, chaîne ON / OFF,
 * état (FxStatus), copier / coller / appliquer à / préréglages du module courant (dernier module cliqué).
 * Le panneau se replie sur son en-tête (▾).
 */
class EffectsPanel : public juce::Component, private juce::Timer, private FxGraphHost
{
public:
    explicit EffectsPanel (AppContext&);
    ~EffectsPanel() override;
    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    void mouseDown (const juce::MouseEvent&) override;

    void selectColumn (int);
    int selectedColumn() const { return selected; }
    void setExpanded (bool);
    bool isExpanded() const { return expanded; }
    int preferredHeight() const { return expanded ? kExpandedH : kHeaderRowH + 2 * MapaTheme::kPad; }
    std::function<void()> onExpandedChange;
    bool mapModeActive() const { return ctx.midi.mapMode(); }
    const juce::String& currentMac() const { return mac; }
    juce::String currentName() const { return known ? info.displayName() : mac; }

    static constexpr int kHeaderRowH = 30, kExpandedH = 352;

    /** Barres horizontales, grammaire de la charte Sp3ctra : piste kSurface, remplissage lime et liseré en trois états
     *  (repos, survol, glisser), bord de valeur lime puis blanc ; la valeur vit dans une boîte fixe à droite, jamais
     *  traversée par le remplissage, pour une lecture stable. Clic droit sur la boîte : menu MIDI de la barre. */
    struct BarLookAndFeel : MapaTheme::LookAndFeel {
        void drawLinearSlider (juce::Graphics&, int x, int y, int w, int h, float pos, float, float, juce::Slider::SliderStyle, juce::Slider&) override;
        juce::Slider::SliderLayout getSliderLayout (juce::Slider&) override;
        juce::Label* createSliderTextBox (juce::Slider&) override;
        juce::Font getLabelFont (juce::Label&) override;
    };

private:
    /** Barre avec clavier (← → ↑ ↓, Maj = pas fin, Entrée = saisie) et molette (Maj = pas fin) ; se redessine au survol. */
    struct FxSlider : MidiSlider {
        bool keyPressed (const juce::KeyPress&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
        void mouseEnter (const juce::MouseEvent& e) override { MidiSlider::mouseEnter (e); repaint(); }
        void mouseExit (const juce::MouseEvent& e) override { MidiSlider::mouseExit (e); repaint(); }
        void nudge (double proportion);
    };
    struct Parameter : juce::Component {
        Parameter (AppContext&, const FxParameters::Spec&);
        void resized() override;
        FxParameters::Spec spec;
        juce::String shortName; // « Fréquence » pour « Bande 2 · fréquence » : la bande est choisie au-dessus
        juce::Label label;
        FxSlider bar;
        juce::String catchup; // « rattraper : 61 % » (reprise douce MIDI)
    };
    /** Un module : en-tête (numéro, nom, ON / OFF), visuel, barres. Clic : devient le module courant. */
    struct Column : juce::Component {
        Column (EffectsPanel&, int index);
        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        EffectsPanel& owner;
        const int index;
        MidiButton onOff { "OFF" };
        std::unique_ptr<FxGraph> graph;
        std::vector<Parameter*> params;
        juce::TextButton bands[3]; // égaliseur : bande éditée dans les barres
        juce::Label bandLabel;
        bool selected = false, on = false, available = true;
    };

    // FxGraphHost
    const mapa_fx_config_t& graphConfig() const override { return shown; }
    void graphEdit (mapa_fx_config_t c) override { send (c); }
    MidiLearn& graphMidi() override { return ctx.midi; }
    juce::String graphMac() const override { return mac; }
    juce::String graphBirdName() const override { return currentName(); }
    bool graphDimmed() const override { return dimmed(); }
    bool graphAvailable (int column) const override { return columnAvailable (column); }
    FxStatus::State graphStatus() const override { return state; }
    float graphReductionPeak() const override { return reductionPeakDb; }
    void graphHandlePicked (int column, int handle) override;

    void timerCallback() override;
    void setNode (const juce::String& mac);
    void edit (int id, double value);
    void send (mapa_fx_config_t);
    void rebind();
    mapa_fx_config_t config() const;
    bool columnAvailable (int column) const;
    bool dimmed() const { return ! known || ! online || info.fxProtocol != MAPA_FX_PROTOCOL_VERSION || ! shown.enabled; }
    void setBand (int);
    void refresh();
    void updateState();
    void layoutColumn (Column&);
    // copier / coller / appliquer / préréglages
    int selectedModule() const { return FxSummary::columnModule[selected]; }
    void copyToClipboard (int module);
    void pasteFromClipboard();
    void showApplyDialog();
    void showPresetsMenu();
    void askPresetName (int module);
    void applyPreset (const FxSettings::Preset&);
    void resetModule (int module);
    void exportPresets();
    void importPresets();

    AppContext& ctx;
    juce::String mac;
    int selected = 0, band = 0;
    bool expanded = true;
    mapa_fx_config_t shown = mapa_fx_defaults();
    NodeInfo info;
    bool known = false, online = false;
    FxStatus::State state;
    FxStatus::PeakHold reductionPeak;
    float reductionPeakDb = 0;
    juce::String banner;
    BarLookAndFeel barLnf;
    juce::TextButton collapse;
    MidiButton chain { "Chaîne ON" };
    juce::TextButton copyButton, pasteButton, applyButton, presetsButton;
    juce::Label title, status;
    std::vector<std::unique_ptr<Parameter>> parameters;
    std::array<std::unique_ptr<Column>, FxSummary::kColumns> columns;
    juce::String boundMac, boundName; // oiseau du dernier rebind()
    std::unique_ptr<juce::FileChooser> chooser;
    juce::Component::SafePointer<juce::Component> applyDialog;
    juce::Rectangle<int> headerArea, swatchArea, bodyArea;
};
