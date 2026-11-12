#pragma once

#include <JuceHeader.h>

#include <functional>
#include <map>
#include <optional>

/**
 * MIDI learn minimal pour MAPA v1 : CC ou note → cible (fader d'un nœud,
 * fader maître, PLAY, STOP). Ouvre toutes les entrées MIDI et suit le
 * branchement à chaud. Les messages sont traités sur le thread message.
 *
 * TODO phase 2 : brancher le MidiMappingEngine de Sp3ctra_VST (courbes,
 * enveloppes, HID) une fois la question de licence tranchée.
 */
class MidiLearn : private juce::MidiInputCallback, private juce::Timer
{
public:
    struct Target
    {
        enum Kind { NodeGain = 0, MasterGain, Play, Stop, Go };
        Kind kind = NodeGain;
        juce::String mac; // pour NodeGain
        bool operator== (const Target& o) const { return kind == o.kind && mac == o.mac; }
    };

    MidiLearn();
    ~MidiLearn() override;

    void startLearn (const Target& t);
    void cancelLearn();
    std::optional<Target> learningTarget() const { return learning; }
    void clear (const Target& t);
    juce::String describe (const Target& t) const; // "CC7 ch1", "" si non mappé

    juce::StringArray openDeviceNames() const;
    /** Millisecondes depuis le dernier message MIDI reçu (pour la LED d'activité). */
    double msSinceLastActivity() const;

    juce::var toVar() const;
    void fromVar (const juce::var& v);

    /** norm : 0..1 (CC/127), ou 1 pour une note-on. Thread message. */
    std::function<void (const Target&, float norm)> onControl;
    std::function<void()> onMappingChanged;

private:
    void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage&) override;
    void timerCallback() override;
    void rescanDevices();
    void process (const juce::MidiMessage& m);
    static int keyFor (const juce::MidiMessage& m);
    static juce::String keyToString (int key);

    std::vector<std::unique_ptr<juce::MidiInput>> inputs;
    std::map<int, Target> mapping;
    std::optional<Target> learning;
    std::atomic<double> lastActivityMs { 0.0 };

    JUCE_DECLARE_WEAK_REFERENCEABLE (MidiLearn)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MidiLearn)
};
