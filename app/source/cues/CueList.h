#pragma once

#include <JuceHeader.h>

#include <map>

class NodeManager;

/**
 * Liste de cues (scènes) : chaque cue mémorise les niveaux des nœuds, une
 * durée de fondu et une action de transport facultative. GO déclenche la
 * suivante. Les fondus sont linéaires en dB, pilotés par le maître
 * (NodeManager::fadeTo).
 */
struct Cue
{
    // Pause et PlayFrom (lecture depuis le marqueur `marker` du montage) : plan 0.3 (C7), ajoutés en fin.
    enum class Transport { None = 0, Play, Stop, Pause, PlayFrom };

    juce::String name;
    juce::String notes;
    double fadeSec = 3.0;
    Transport transport = Transport::None;
    juce::String marker; // PlayFrom : nom du marqueur
    std::map<juce::String, float> levels; // mac -> dB (-60 = silence) ; nœuds absents : inchangés
};

class CueList
{
public:
    explicit CueList (NodeManager& nodes);

    const std::vector<Cue>& cues() const { return list; }
    int currentIndex() const { return current; } // dernière cue déclenchée, -1 = avant la première
    int nextIndex() const { return current + 1 < (int) list.size() ? current + 1 : -1; }

    void go();                 // déclenche la suivante
    void fire (int index);     // déclenche une cue précise
    void previous();           // redéclenche la précédente
    void reset() { current = -1; }

    /** Nouvelle cue à partir des niveaux actuels, insérée après `afterIndex`. Retourne son index. */
    int addFromCurrentState (int afterIndex);
    void updateFromCurrentState (int index);
    void remove (int index);
    void move (int index, int delta);
    void setName (int index, const juce::String& s);
    void setNotes (int index, const juce::String& s);
    void setFade (int index, double seconds);
    void setTransport (int index, Cue::Transport t, const juce::String& marker = {});
    /** Marqueurs du montage (nom, position en us), fournis par l'app. */
    std::function<std::vector<std::pair<juce::String, juce::int64>>()> markers;

    juce::String levelsSummary (int index) const;
    /** Un oiseau change de clé (rôle associé à une carte) : ses niveaux suivent. */
    void rekey (const juce::String& from, const juce::String& to);

    juce::var toVar() const;
    void fromVar (const juce::var& v);

private:
    void changed();

    NodeManager& nodes;
    std::vector<Cue> list;
    int current = -1;
};
