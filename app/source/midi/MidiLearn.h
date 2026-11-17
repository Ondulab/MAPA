#pragma once

#include <JuceHeader.h>

#include <functional>
#include <map>
#include <optional>

/**
 * MIDI learn MAPA : CC ou note → gain, transport, paramètre FX, activation.
 * Gestes inspirés de Sp3ctra, implémentation locale. Ouvre les entrées MIDI et suit le
 * branchement à chaud. Les messages sont traités sur le thread message.
 *
 * Plusieurs cibles peuvent partager un CC. Les actions utilisent le front
 * montant ; les activations sont absolues en CC et basculent à la note-on.
 */
class MidiLearn : private juce::MidiInputCallback, private juce::Timer
{
public:
    struct Target
    {
        // SelectNode / SelectPrev / SelectNext : sélectionner un oiseau par note (ajoutés en fin, format de session inchangé).
        // Pause, Rewind (⏮), PlayerPad (lecteur `parameter` de l'oiseau `mac` : appui avec vélocité, relâchement) : plan 0.3.
        enum Kind { NodeGain = 0, MasterGain, Play, Stop, Go, FxParameter, FxToggle, NodeMute, NodeSolo, SelectNode, SelectPrev, SelectNext,
                    Pause, Rewind, PlayerPad };
        Kind kind = NodeGain;
        juce::String mac; // oiseau visé ; vide = oiseau sélectionné (NodeGain, NodeMute, NodeSolo, FxParameter, FxToggle)
        int parameter = 0; // identifiant stable, FxParameters.h
        bool operator== (const Target& o) const { return kind == o.kind && mac == o.mac && parameter == o.parameter; }
    };

    explicit MidiLearn (bool openDevices = true);
    ~MidiLearn() override;

    /** ignoreLastLearned : l'affectation guidée enchaîne les learns ; le contrôle qui vient d'être affecté envoie encore
     *  des messages (un potard tourné), ils ne doivent pas être pris pour le suivant. */
    void startLearn (const Target& t, bool ignoreLastLearned = false);
    void cancelLearn();
    std::optional<Target> learningTarget() const { return learning; }
    void clear (const Target& t);
    juce::String describe (const Target& t) const; // "CC7 ch1", "" si non mappé
    void assignCC (const Target&, int channel, int controller);
    /** Menu d'un contrôle : learn, portée (oiseau sélectionné / cet oiseau seulement), affectation en clair, CC direct, suppression. */
    void showMenu (const Target&, juce::Component* anchor, const juce::String& scopeName = {});
    /** Cible effective d'un contrôle selon la portée préférée (oiseau sélectionné par défaut). */
    Target effectiveTarget (const Target&) const;
    bool prefersSelectedScope() const { return preferSelected; }
    void setPreferSelectedScope (bool b) { preferSelected = b; }
    /** Mode Map : tous les contrôles affectables s'affichent en ambre avec leur CC ; un clic arme le learn. */
    void setMapMode (bool on) { mapModeOn = on; }
    bool mapMode() const { return mapModeOn; }
    void processMessage (const juce::MidiMessage&); // thread message, également utilisé par les tests

    juce::StringArray openDeviceNames() const;
    /** Millisecondes depuis le dernier message MIDI reçu (pour la LED d'activité). */
    double msSinceLastActivity() const;

    juce::var toVar() const;
    void fromVar (const juce::var& v);
    /** Un oiseau change de clé (rôle associé à une carte) : ses affectations suivent. */
    void rekey (const juce::String& from, const juce::String& to);

    /** norm : 0..1 ; -1 = basculer une activation à la note-on. Thread message. */
    std::function<void (const Target&, float norm)> onControl;
    std::function<void()> onMappingChanged;
    /** Vrai si le dernier onMappingChanged venait d'une suppression (journal). */
    bool lastChangeWasRemoval() const { return removal; }

private:
    void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage&) override;
    void timerCallback() override;
    void rescanDevices();
    void process (const juce::MidiMessage& m);
    static int keyFor (const juce::MidiMessage& m);
    static juce::String keyToString (int key);

    std::vector<std::unique_ptr<juce::MidiInput>> inputs;
    std::multimap<int, Target> mapping;
    std::map<int, bool> pressed;
    int menuChannel = 1;
    std::optional<Target> learning;
    bool removal = false;
    bool preferSelected = true, mapModeOn = false;
    int lastLearnedKey = -1;
    bool ignoreLastLearned = false;
    std::atomic<double> lastActivityMs { 0.0 };

    JUCE_DECLARE_WEAK_REFERENCEABLE (MidiLearn)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MidiLearn)
};
