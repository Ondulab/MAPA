#pragma once

#include <JuceHeader.h>

#include "core/AppContext.h"
#include "core/Text.h"

/**
 * Prêt à jouer (plan 0.3, E16) : une ligne par oiseau, une condition par
 * colonne. Bloquant : carte associée, en ligne, firmware 0.3 si l'oiseau a des
 * lecteurs ou une partition, fichiers requis présents, lecteurs et partition à
 * jour, effets confirmés. Signalé sans bloquer : signal Wi-Fi faible, RTT élevé.
 */
namespace Readiness
{
enum class Level { Ok, Warn, Bad };

struct Check
{
    Level level = Level::Ok;
    juce::String text;
};

struct Bird
{
    juce::String mac, name;
    juce::Colour colour;
    Check card, network, firmware, files, docs, effects, sync;
    bool ready() const
    {
        for (const auto* c : { &card, &network, &firmware, &files, &docs, &effects })
            if (c->level == Level::Bad) return false;
        return true;
    }
};

inline std::vector<Bird> compute (AppContext& ctx)
{
    std::vector<Bird> out;
    const double now = juce::Time::getMillisecondCounterHiRes();
    for (const auto& n : ctx.nodes.snapshot())
    {
        Bird b;
        b.mac = n.mac;
        b.name = n.displayName();
        b.colour = n.colour;
        const bool online = n.isOnline (now, ctx.nodes.timeoutMs());
        const auto required = ctx.files.requiredFiles (n);
        const bool usesV2 = std::any_of (n.players.begin(), n.players.end(), [] (const PlayerSlot& p) { return p.defined(); })
                            || (ctx.files.montageFiles && ! ctx.files.montageFiles (n.mac).isEmpty());

        b.card = n.isVirtual() ? Check { Level::Bad, "pas de carte"_u8 } : Check { Level::Ok, n.mac.getLastCharacters (8) };
        if (! online)
            b.network = { Level::Bad, n.isVirtual() ? "—" : "hors ligne"_u8 };
        else
            b.network = { n.rssi < -75 ? Level::Warn : Level::Ok, juce::String (n.rssi) + " dBm" };
        b.firmware = ! online ? Check { Level::Warn, "—" }
                   : usesV2 && ! n.isV2() ? Check { Level::Bad, "0.3 requis"_u8 }
                   : Check { Level::Ok, n.fw.upToFirstOccurrenceOf (" ", false, false) };
        if (required.isEmpty())
            b.files = { Level::Ok, "aucun requis"_u8 };
        else if (! online || ! ctx.files.listing (n.mac).ok)
            b.files = { online ? Level::Warn : Level::Bad, juce::String (required.size()) + " requis, liste inconnue"_u8 };
        else
        {
            const auto missing = ctx.files.missingOn (n);
            b.files = missing.isEmpty() ? Check { Level::Ok, juce::String (required.size()) + "/"_u8 + juce::String (required.size()) + " présents"_u8 }
                                        : Check { Level::Bad, juce::String (missing.size()) + (missing.size() > 1 ? " absents" : " absent") };
        }
        if (! online || ! n.isV2())
            b.docs = { usesV2 ? Level::Bad : Level::Ok, usesV2 ? "—" : "sans objet" };
        else
        {
            const auto st = ctx.docs.status (n.mac);
            b.docs = ctx.docs.upToDate (n.mac) ? Check { Level::Ok, "à jour"_u8 }
                   : Check { st.error.isNotEmpty() ? Level::Bad : Level::Warn, st.error.isNotEmpty() ? "refusés"_u8 : "envoi…"_u8 };
        }
        if (! online || n.fxProtocol != MAPA_FX_PROTOCOL_VERSION)
            b.effects = { Level::Ok, "—" };
        else
            b.effects = n.fxAck == n.fxRevision ? Check { Level::Ok, "confirmés"_u8 } : Check { Level::Bad, "non confirmés"_u8 };
        b.sync = ! online ? Check { Level::Warn, "—" }
               : Check { n.rttUs > 30000 ? Level::Warn : Level::Ok, "RTT " + juce::String (n.rttUs / 1000) + " ms" };
        out.push_back (b);
    }
    return out;
}

inline std::pair<int, int> count (AppContext& ctx)
{
    const auto birds = compute (ctx);
    int ok = 0;
    for (const auto& b : birds) ok += b.ready() ? 1 : 0;
    return { ok, (int) birds.size() };
}
} // namespace Readiness
