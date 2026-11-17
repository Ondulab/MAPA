#include "nodes/DocSync.h"

#include "core/Text.h"
#include "files/HttpClient.h"
#include "nodes/NodeManager.h"
#include "players/PlayerSlot.h"
#include "mapa_protocol.h"

namespace
{
double nowMs() { return juce::Time::getMillisecondCounterHiRes(); }
}

DocSync::DocSync (NodeManager& n) : juce::Thread ("MAPA documents"), nodes (n) { startThread(); }

DocSync::~DocSync() { stopThread (4000); }

juce::String DocSync::emptyScore()
{
    return "{\"format\":\"mapa-score\",\"version\":1,\"voices_reserved\":0,\"clips\":[],\"holds\":[]}";
}

juce::String DocSync::sha256 (const juce::String& utf8)
{
    return juce::SHA256 (utf8.toRawUTF8(), utf8.getNumBytesAsUTF8()).toHexString();
}

DocSync::Status DocSync::status (const juce::String& mac) const
{
    const juce::ScopedLock sl (lock);
    auto it = entries.find (mac);
    if (it == entries.end())
        return {};
    return { it->second.playersConfirmed, it->second.scoreConfirmed, it->second.error };
}

bool DocSync::upToDate (const juce::String& mac) const
{
    const juce::ScopedLock sl (lock);
    auto it = entries.find (mac);
    return it != entries.end() && it->second.playersWanted.isNotEmpty()
        && it->second.playersConfirmed == it->second.playersWanted
        && it->second.scoreConfirmed == it->second.scoreWanted;
}

bool DocSync::put (const juce::String& ip, int port, const juce::String& path, const juce::String& body,
                   const juce::String& sha, juce::String& error)
{
    juce::MemoryInputStream in (body.toRawUTF8(), body.getNumBytesAsUTF8(), false);
    const auto r = HttpClient::request (ip, port, "PUT", path, &in, (juce::int64) body.getNumBytesAsUTF8(), {}, 5000, sha);
    if (r.ok())
        return true;
    error = r.error.isNotEmpty() ? r.error : "HTTP " + juce::String (r.status) + " " + r.body.trim();
    return false;
}

void DocSync::run()
{
    while (! threadShouldExit())
    {
        const double now = nowMs();
        for (const auto& n : nodes.snapshot())
        {
            if (threadShouldExit())
                return;
            const bool online = n.isOnline (now, nodes.timeoutMs()) && n.isV2() && n.ip.isNotEmpty();
            const auto playersDoc = PlayerDoc::toBirdJson (n.players);
            juce::String scoreDoc = scoreFor ? scoreFor (n.mac) : juce::String();
            if (scoreDoc.isEmpty())
                scoreDoc = emptyScore();
            const auto playersSha = sha256 (playersDoc), scoreSha = sha256 (scoreDoc);

            Entry e;
            {
                const juce::ScopedLock sl (lock);
                auto& ref = entries[n.mac];
                if (! online)
                {
                    ref.online = false;
                    ref.playersConfirmed.clear(); // à relire après la reconnexion
                    continue;
                }
                ref.playersWanted = playersSha;
                ref.scoreWanted = scoreSha;
                ref.scoreConfirmed = n.scoreSha; // ce que l'oiseau publie, à 10 Hz
                ref.online = true;
                e = ref;
            }
            if (now < e.retryMs)
                continue;

            juce::String error;
            if (e.playersConfirmed.isEmpty())
            {
                const auto r = HttpClient::request (n.ip, n.httpPort, "GET", MAPA_HTTP_PLAYERS, nullptr, 0, {}, 2500);
                if (r.ok())
                    e.playersConfirmed = juce::JSON::parse (r.body).getProperty ("sha256", "").toString();
            }
            if (e.playersConfirmed != playersSha)
            {
                if (put (n.ip, n.httpPort, MAPA_HTTP_PLAYERS, playersDoc, playersSha, error))
                {
                    e.playersConfirmed = playersSha;
                    nodes.detail ("Lecteurs envoyés à « "_u8 + n.displayName() + " »");
                }
            }
            if (error.isEmpty() && n.scoreSha != scoreSha)
            {
                if (put (n.ip, n.httpPort, MAPA_HTTP_SCORE, scoreDoc, scoreSha, error))
                {
                    e.scoreConfirmed = scoreSha;
                    nodes.detail ("Partition envoyée à « "_u8 + n.displayName() + " »");
                }
            }

            bool newError = false;
            {
                const juce::ScopedLock sl (lock);
                auto& ref = entries[n.mac];
                ref.playersConfirmed = e.playersConfirmed;
                if (e.scoreConfirmed == scoreSha)
                    ref.scoreConfirmed = scoreSha;
                newError = error.isNotEmpty() && error != ref.error;
                ref.error = error;
                ref.retryMs = error.isNotEmpty() ? now + 3000.0 : 0.0;
            }
            if (newError)
                nodes.log ("« "_u8 + n.displayName() + " » refuse lecteurs ou partition : "_u8 + error);
        }
        wait (500);
    }
}
