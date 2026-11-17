#pragma once

#include <JuceHeader.h>

#include <array>
#include <functional>

#include "mapa_protocol.h"

/**
 * Un lecteur (pad) d'un oiseau : un fichier de la bibliothèque, ses bornes,
 * sa boucle, son gain, sa vitesse, ses fondus et son mode de déclenchement.
 * Persisté dans la session (NodeInfo::players) ; envoyé à l'oiseau en JSON
 * `mapa-players` (docs/SPEC_0.3.md §5.2) par DocSync.
 * Positions en trames à 48 kHz (les fichiers sont convertis à l'import).
 */
struct PlayerSlot
{
    enum Mode { Toggle = 0, Retrigger, Gate, OneShot };

    juce::String file;           // vide = emplacement libre
    juce::int64 in = 0, out = 0; // out 0 = fin du fichier
    bool loop = false;
    juce::int64 loopIn = 0, loopOut = 0;
    int xfadeMs = 40;
    float gainDb = -6.0f;
    float speed = 1.0f;
    int fadeInMs = 0, fadeOutMs = 0;
    int mode = Toggle;
    bool synced = false;         // départ synchronisé entre oiseaux (sinon immédiat)
    int group = 0;               // groupe exclusif, 0 = aucun
    bool autostart = false;      // lancé seul au démarrage de l'oiseau (installation sans régie)
    /** Séquence (plan 0.3, lot 4) : { "seed": n, "steps": [ blocs ] } ; vide = lecteur à fichier. */
    juce::var sequence;

    bool isSequence() const { return sequence.isObject(); }
    bool defined() const { return file.isNotEmpty() || isSequence(); }

    /** Fichiers cités par la séquence (blocs Jouer et Choisir, imbriqués compris). */
    juce::StringArray sequenceFiles() const
    {
        juce::StringArray found;
        std::function<void (const juce::var&)> walk = [&] (const juce::var& steps) {
            if (auto* a = steps.getArray())
                for (const auto& st : *a)
                {
                    if (st.getProperty ("file", "").toString().isNotEmpty()) found.addIfNotAlreadyThere (st.getProperty ("file", "").toString());
                    if (auto* fs = st.getProperty ("files", {}).getArray())
                        for (const auto& f : *fs) found.addIfNotAlreadyThere (f.toString());
                    walk (st.getProperty ("body", {}));
                }
        };
        walk (sequence.getProperty ("steps", {}));
        return found;
    }

    static const char* modeKey (int m)
    {
        static const char* keys[] = { "toggle", "retrigger", "gate", "oneshot" };
        return keys[juce::jlimit (0, 3, m)];
    }

    static juce::String modeLabel (int m)
    {
        switch (m)
        {
            case Retrigger: return juce::String::fromUTF8 ("Relancer");
            case Gate:      return juce::String::fromUTF8 ("Maintenu");
            case OneShot:   return juce::String::fromUTF8 ("Une fois");
            default:        return juce::String::fromUTF8 ("Bascule");
        }
    }

    juce::var toVar() const
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("file", file);
        o->setProperty ("in", in);
        o->setProperty ("out", out);
        o->setProperty ("loop", loop);
        o->setProperty ("loopIn", loopIn);
        o->setProperty ("loopOut", loopOut);
        o->setProperty ("xfadeMs", xfadeMs);
        o->setProperty ("gainDb", gainDb);
        o->setProperty ("speed", speed);
        o->setProperty ("fadeInMs", fadeInMs);
        o->setProperty ("fadeOutMs", fadeOutMs);
        o->setProperty ("mode", modeKey (mode));
        o->setProperty ("synced", synced);
        o->setProperty ("group", group);
        o->setProperty ("autostart", autostart);
        if (isSequence())
            o->setProperty ("sequence", juce::JSON::parse (juce::JSON::toString (sequence))); // copie profonde
        return juce::var (o);
    }

    /** Lecture tolérante : valeurs hors bornes ramenées dans les bornes du firmware. */
    static PlayerSlot fromVar (const juce::var& v)
    {
        PlayerSlot s;
        if (! v.isObject())
            return s;
        s.file = v.getProperty ("file", "").toString();
        s.in = juce::jmax<juce::int64> (0, (juce::int64) v.getProperty ("in", 0));
        s.out = juce::jmax<juce::int64> (0, (juce::int64) v.getProperty ("out", 0));
        if (s.out > 0 && s.out <= s.in) s.out = 0;
        s.loop = (bool) v.getProperty ("loop", false);
        s.loopIn = juce::jmax<juce::int64> (0, (juce::int64) v.getProperty ("loopIn", 0));
        s.loopOut = juce::jmax<juce::int64> (0, (juce::int64) v.getProperty ("loopOut", 0));
        s.xfadeMs = juce::jlimit (0, 2000, (int) v.getProperty ("xfadeMs", 40));
        s.gainDb = juce::jlimit (-80.0f, 12.0f, (float) v.getProperty ("gainDb", -6.0f));
        s.speed = juce::jlimit (0.25f, 2.0f, (float) v.getProperty ("speed", 1.0f));
        s.fadeInMs = juce::jlimit (0, 600000, (int) v.getProperty ("fadeInMs", 0));
        s.fadeOutMs = juce::jlimit (0, 600000, (int) v.getProperty ("fadeOutMs", 0));
        const auto mode = v.getProperty ("mode", "toggle").toString();
        for (int m = 0; m < 4; ++m)
            if (mode == modeKey (m))
                s.mode = m;
        s.synced = (bool) v.getProperty ("synced", false);
        s.group = juce::jlimit (0, MAPA_PLAYERS, (int) v.getProperty ("group", 0));
        s.autostart = (bool) v.getProperty ("autostart", false);
        if (v.getProperty ("sequence", {}).isObject())
            s.sequence = juce::JSON::parse (juce::JSON::toString (v.getProperty ("sequence", {})));
        if (! std::isfinite (s.gainDb)) s.gainDb = -6.0f;
        if (! std::isfinite (s.speed)) s.speed = 1.0f;
        return s;
    }
};

using PlayerBank = std::array<PlayerSlot, MAPA_PLAYERS>;

namespace PlayerDoc
{
/** Document `mapa-players` pour l'oiseau (clés et bornes de score_json.c). */
inline juce::String toBirdJson (const PlayerBank& bank)
{
    juce::Array<juce::var> arr;
    for (int k = 0; k < MAPA_PLAYERS; ++k)
    {
        const auto& s = bank[(size_t) k];
        if (! s.defined())
            continue;
        auto* o = new juce::DynamicObject();
        o->setProperty ("slot", k);
        if (s.isSequence())
            o->setProperty ("sequence", s.sequence);
        else
            o->setProperty ("file", s.file);
        o->setProperty ("autostart", s.autostart);
        o->setProperty ("in", s.in);
        o->setProperty ("out", s.out);
        o->setProperty ("loop", s.loop);
        o->setProperty ("loop_in", s.loopIn);
        o->setProperty ("loop_out", s.loopOut);
        o->setProperty ("xfade_ms", s.xfadeMs);
        o->setProperty ("gain_db", s.gainDb);
        o->setProperty ("speed", s.speed);
        o->setProperty ("fade_in_ms", s.fadeInMs);
        o->setProperty ("fade_out_ms", s.fadeOutMs);
        o->setProperty ("mode", PlayerSlot::modeKey (s.mode));
        o->setProperty ("start", s.synced ? "synced" : "immediate");
        o->setProperty ("group", s.group);
        arr.add (juce::var (o));
    }
    auto* root = new juce::DynamicObject();
    root->setProperty ("format", "mapa-players");
    root->setProperty ("version", 1);
    root->setProperty ("players", arr);
    return juce::JSON::toString (juce::var (root), true);
}

inline juce::var bankToVar (const PlayerBank& bank)
{
    juce::Array<juce::var> arr;
    for (const auto& s : bank)
        arr.add (s.toVar());
    return arr;
}

inline PlayerBank bankFromVar (const juce::var& v)
{
    PlayerBank bank;
    if (auto* arr = v.getArray())
        for (int k = 0; k < juce::jmin (MAPA_PLAYERS, arr->size()); ++k)
            bank[(size_t) k] = PlayerSlot::fromVar ((*arr)[k]);
    return bank;
}
} // namespace PlayerDoc
