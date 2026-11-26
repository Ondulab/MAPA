#include "nodes/NodeManager.h"
#include "core/Text.h"
#include "nodes/FxSettings.h"

#include "core/MasterClock.h"
#include "ui/MapaTheme.h"

extern "C" {
#include "mapa_osc.h"
#include "mapa_protocol.h"
}

namespace
{
constexpr int kMaxPacket = 1500;
constexpr int kLogCap = 400;

double nowMs() { return juce::Time::getMillisecondCounterHiRes(); }

juce::String colourToHex (juce::Colour c) { return "#" + c.toDisplayString (false).toLowerCase(); }
} // namespace

NodeManager::NodeManager() : juce::Thread ("MAPA net") { startTimerHz (20); }

NodeManager::~NodeManager()
{
    stopTimer();
    stop();
}

bool NodeManager::start (int port)
{
    stop();
    socket = std::make_unique<juce::DatagramSocket> (false);
    if (! socket->bindToPort (port))
    {
        log ("Erreur : port UDP "_u8 + juce::String (port) + " déjà utilisé par un autre programme"_u8);
        socket.reset();
        return false;
    }
    boundPort = port;
    listening = true;
    startThread (juce::Thread::Priority::high);
    detail ("Écoute OSC sur le port "_u8 + juce::String (port));
    return true;
}

void NodeManager::stop()
{
    if (socket != nullptr)
        socket->shutdown();
    stopThread (1000);
    socket.reset();
    listening = false;
}

double NodeManager::timeoutMs() const noexcept { return (double) MAPA_NODE_TIMEOUT_MS; }

// ---------------------------------------------------------------------------
// Réception
// ---------------------------------------------------------------------------
void NodeManager::run()
{
    juce::HeapBlock<juce::uint8> buf (kMaxPacket);
    while (! threadShouldExit())
    {
        auto* s = socket.get();
        if (s == nullptr)
            break;
        const int ready = s->waitUntilReady (true, 100);
        if (ready < 0)
            break;
        if (ready == 0)
            continue;

        juce::String ip;
        int port = 0;
        const int n = s->read (buf.get(), kMaxPacket, false, ip, port);
        const auto rxUs = MasterClock::nowUs();
        if (n > 0)
            handlePacket (buf.get(), n, ip, port, rxUs);
    }
}

void NodeManager::handlePacket (const juce::uint8* data, int len, const juce::String& ip, int port,
                                juce::int64 rxUs)
{
    mapa_osc_msg_t m;
    if (mapa_osc_parse (data, (size_t) len, &m) != 0)
        return;
    const juce::String address (m.address);

    // --- synchro d'horloge : réponse immédiate, pas de verrou d'état
    if (address == MAPA_OSC_SYNC_PING)
    {
        juce::uint8 out[64];
        const auto t1 = mapa_osc_get_i64 (&m, 0, 0);
        const auto t3 = MasterClock::nowUs();
        const int k = mapa_osc_build (out, sizeof out, MAPA_OSC_SYNC_PONG, "hhh",
                                      (int64_t) t1, (int64_t) rxUs, (int64_t) t3);
        if (k > 0)
            sendTo (ip, port, out, k);
        return;
    }

    if (address == MAPA_OSC_HELLO)
    {
        const juce::String mac (mapa_osc_get_str (&m, 0, ""));
        if (mac.isEmpty())
            return;

        bool cameOnline = false, isNew = false, stopRetry = false, stopRetryDetail = false;
        juce::String shownName;
        {
            const juce::ScopedLock sl (lock);
            auto* n = findLocked (mac);
            if (n == nullptr)
            {
                NodeInfo fresh;
                fresh.mac = mac;
                fresh.colour = MapaTheme::nodePalette ((int) nodes.size());
                // position provisoire : première case libre d'une grille de 2 m (salle 20 × 14), en attendant le placement
                fresh.x = 2.0f;
                fresh.y = 2.0f;
                for (int cell = 0; cell < 54; ++cell)
                {
                    const float cx = 2.0f + 2.0f * (float) (cell % 9), cy = 2.0f + 2.0f * (float) (cell / 9);
                    if (std::none_of (nodes.begin(), nodes.end(), [cx, cy] (const NodeInfo& o) { return std::abs (o.x - cx) < 1.5f && std::abs (o.y - cy) < 1.5f; }))
                    {
                        fresh.x = cx;
                        fresh.y = cy;
                        break;
                    }
                }
                nodes.push_back (fresh);
                n = &nodes.back();
                isNew = true;
                dirty = true;
            }
            cameOnline = ! n->isOnline (nowMs(), timeoutMs());
            n->ip = ip;
            n->port = port;
            n->fw = juce::String::fromUTF8 (mapa_osc_get_str (&m, 1, ""));       // chaînes OSC en UTF-8 (« 0.2.5 · Nov 13 »)
            n->nodeName = juce::String::fromUTF8 (mapa_osc_get_str (&m, 2, ""));
            n->rssi = mapa_osc_get_i32 (&m, 4, 0);
            n->batMv = mapa_osc_get_i32 (&m, 5, 0);
            n->sdFreeMb = mapa_osc_get_i32 (&m, 6, 0);
            n->state = mapa_osc_get_i32 (&m, 7, 0);
            n->offsetUs = mapa_osc_get_i64 (&m, 8, 0);
            n->rttUs = mapa_osc_get_i32 (&m, 9, 0);
            n->defaultFile = juce::String::fromUTF8 (mapa_osc_get_str (&m, 10, ""));
            n->codec = mapa_osc_get_i32 (&m, 11, 0);
            n->psramKb = mapa_osc_get_i32 (&m, 12, 0);
            n->proto = mapa_osc_get_i32 (&m, 13, 0);
            n->fxProtocol = mapa_osc_get_i32 (&m, 14, 0);
            n->fxCapabilities = mapa_osc_get_i32 (&m, 15, 0);
            n->voices = mapa_osc_get_i32 (&m, MAPA_HELLO_ARG_VOICES, 0);
            n->httpPort = mapa_osc_get_i32 (&m, MAPA_HELLO_ARG_HTTP_PORT, 0);
            if (n->httpPort <= 0 || n->httpPort > 65535)
                n->httpPort = MAPA_PORT_HTTP;
            n->lastSeenMs = nowMs();
            n->everSeen = true;

            // STOP non confirmé : ce hello a été émis après la fin du fondu (marge 150 ms)
            if (! n->isV2() && n->stopPending && n->lastSeenMs > n->stopSentMs + n->stopFadeMs + 150.0)
            {
                if (n->state == MAPA_STATE_PLAYING || n->state == MAPA_STATE_ARMED)
                {
                    stopRetry = ! n->stopRetryLogged;
                    n->stopRetryLogged = true;
                    n->stopSentMs = n->lastSeenMs;
                    juce::uint8 stopMsg[64];
                    const int ks = mapa_osc_build (stopMsg, sizeof stopMsg, MAPA_OSC_STOP, "hi", (int64_t) 0, n->stopFadeMs);
                    if (ks > 0)
                        sendTo (ip, port, stopMsg, ks);
                    stopRetryDetail = true;
                }
                else
                {
                    n->stopPending = false;
                }
            }

            if (n->name.isEmpty() && n->nodeName.isNotEmpty())
                n->name = n->nodeName; // on adopte le nom stocké dans le nœud
            shownName = n->displayName();

            if (cameOnline)
            {
                // (re)connexion : on pousse nom/couleur, gain, et on rattrape la lecture en cours
                sendConfigLocked (*n);
                sendAudioOutLocked (*n);
                n->fxAck = 0;
                n->fxChangedMs = nowMs();
                n->fxReapplyPending = n->fxProtocol == MAPA_FX_PROTOCOL_VERSION;
                n->fxNoAckLogged = false;
                sendFxLocked (*n);
                sendGainLocked (*n, 0);
                sendTransportLocked (*n); // v2 : état courant ; 0.2 : PLAY avec la date d'origine (rattrapage)
            }
        }

        juce::uint8 out[32];
        const int k = mapa_osc_build (out, sizeof out, MAPA_OSC_WELCOME, "i", MAPA_PROTOCOL_VERSION);
        if (k > 0)
            sendTo (ip, port, out, k);

        if (isNew || cameOnline)
        {
            log (isNew ? "Nouvel oiseau « "_u8 + shownName + " » découvert"_u8 : "« "_u8 + shownName + " » en ligne"_u8);
            detail (shownName + " : " + mac + " @ " + ip + ":" + juce::String (port) + " fw " + juce::String::fromUTF8 (mapa_osc_get_str (&m, 1, "?")));
        }
        if (stopRetry)
            log ("« "_u8 + shownName + " » jouait encore après STOP : arrêt renvoyé"_u8);
        if (stopRetryDetail)
            detail (shownName + " : STOP renvoyé (état "_u8 + juce::String (mapa_osc_get_i32 (&m, 7, 0)) + ")"_u8);
        return;
    }

    if (address == MAPA_OSC_FX_STATE && m.argc == 3 && juce::String (m.types) == "ifi")
    {
        juce::String line;
        {
            const juce::ScopedLock sl (lock);
            for (auto& n : nodes)
                if (n.ip == ip && n.port == port)
                {
                    n.fxAck = m.argv[0].v.i;
                    if (n.fxAck == n.fxRevision) // seul un accusé de la révision courante compte
                    {
                        n.fxAckMs = nowMs();
                        if (n.fxReapplyPending) { line = "« "_u8 + n.displayName() + " » : effets réappliqués et confirmés"_u8; n.fxReapplyPending = false; }
                        else if (n.fxNoAckLogged) line = "« "_u8 + n.displayName() + " » : accusé reçu, révision "_u8 + juce::String (n.fxRevision);
                        n.fxNoAckLogged = false;
                    }
                    n.limiterGain = std::isfinite (m.argv[1].v.f) ? juce::jlimit (0.0f, 1.0f, m.argv[1].v.f) : 1;
                    n.renderMaxUs = m.argv[2].v.i;
                    break;
                }
        }
        if (line.isNotEmpty()) log (line);
        return;
    }

    if (address == MAPA_OSC_VOICES)
    {
        handleVoices (m, ip, port);
        return;
    }

    if (address == MAPA_OSC_METER)
    {
        juce::String warn;
        {
            const juce::ScopedLock sl (lock);
            for (auto& n : nodes)
                if (n.ip == ip && n.port == port)
                {
                    n.rms = mapa_osc_get_f32 (&m, 0, 0.0f);
                    n.peak = mapa_osc_get_f32 (&m, 1, 0.0f);
                    if (n.peak > 1.0f)
                    {
                        const double now = juce::Time::getMillisecondCounterHiRes();
                        // un message par épisode : une saturation qui dure ne remplit pas le journal
                        if (n.clipMs <= 0 || now - n.clipMs > 10000)
                        {
                            n.clipPeak = 0;
                            warn = "Saturation sur « "_u8 + n.displayName() + " » ("_u8
                                   + juce::String (juce::Decibels::gainToDecibels (n.peak), 1).replaceCharacter ('.', ',')
                                   + " dB au-dessus du maximum) : baisser son gain et monter plutôt le niveau de sortie (clic droit → Sortie audio)"_u8;
                        }
                        n.clipMs = now;
                        n.clipPeak = juce::jmax (n.clipPeak, n.peak);
                    }
                    break;
                }
        }
        if (warn.isNotEmpty())
            log (warn);
        return;
    }

    if (address == MAPA_OSC_KEY)
    {
        juce::String mac;
        const int key = mapa_osc_get_i32 (&m, 0, 0);
        const bool pressed = mapa_osc_get_i32 (&m, 1, 0) != 0;
        {
            const juce::ScopedLock sl (lock);
            for (auto& n : nodes)
                if (n.ip == ip && n.port == port)
                {
                    mac = n.mac;
                    if (pressed)
                        n.keyFlashUntilMs = nowMs() + 1500.0;
                }
        }
        if (mac.isNotEmpty())
        {
            detail ("Touche KEY" + juce::String (key) + (pressed ? " appuyée"_u8 : " relâchée"_u8) + " sur " + mac);
            if (onKey)
                juce::MessageManager::callAsync ([weak = juce::WeakReference<NodeManager> (this), mac, key, pressed] {
                    if (weak != nullptr && weak->onKey) weak->onKey (mac, key, pressed);
                });
        }
        return;
    }

    detail ("OSC inattendu de " + ip + ":" + juce::String (port) + " " + address);
}

// ---------------------------------------------------------------------------
// Envoi
// ---------------------------------------------------------------------------
void NodeManager::sendTo (const juce::String& ip, int port, const juce::uint8* data, int len)
{
    const juce::ScopedLock sl (sendLock);
    if (socket != nullptr)
        socket->write (ip, port, data, len);
}

void NodeManager::sendToNode (const NodeInfo& n, const juce::uint8* data, int len)
{
    if (n.ip.isNotEmpty() && n.port > 0)
        sendTo (n.ip, n.port, data, len);
}

float NodeManager::effectiveGainLocked (const NodeInfo& n) const
{
    const bool anySolo = std::any_of (nodes.begin(), nodes.end(), [] (const NodeInfo& o) { return o.solo; });
    if (n.mute || (anySolo && ! n.solo))
        return 0.0f;
    return MapaTheme::dbToGain (n.gainDb) * MapaTheme::dbToGain (masterDb);
}

void NodeManager::sendGainLocked (const NodeInfo& n, int rampMs)
{
    juce::uint8 out[64];
    const int k = mapa_osc_build (out, sizeof out, MAPA_OSC_GAIN, "ifi", 0,
                                  (double) effectiveGainLocked (n), rampMs);
    if (k > 0)
        sendToNode (n, out, k);
}

void NodeManager::sendAllGainsLocked (int rampMs)
{
    for (const auto& n : nodes)
        sendGainLocked (n, rampMs);
}

void NodeManager::sendAudioOutLocked (const NodeInfo& n)
{
    juce::uint8 out[64];
    // l'ampli HP suit le choix de l'utilisateur, quelle que soit la sortie
    const int k = mapa_osc_build (out, sizeof out, MAPA_OSC_AUDIO_OUT, "iii", n.paOn ? 1 : 0, n.outRoute, n.outVolDb);
    if (k > 0)
        sendToNode (n, out, k);
}

void NodeManager::sendFxLocked (NodeInfo& n)
{
    if (n.fxProtocol != MAPA_FX_PROTOCOL_VERSION || ! n.isOnline (nowMs(), timeoutMs())) return;
    juce::uint8 out[192];
    const int size = mapa_fx_encode (out, sizeof out, n.fxRevision, &n.fx);
    if (size > 0) sendToNode (n, out, size);
    n.fxSentMs = nowMs();
}

void NodeManager::setFx (const juce::String& mac, const mapa_fx_config_t& requested)
{
    // Le masque `modules` est toujours complet côté app : un module absent devient simplement OFF.
    auto config = requested;
    FxSettings::adoptModules (config);
    if (! mapa_fx_valid (&config)) return;
    const juce::ScopedLock sl (lock);
    if (auto* n = findLocked (mac))
    {
        if (config.hpf_hz >= 20) n->lastHpfHz = config.hpf_hz; // mémoire reprise par HpfOn / LpfOn
        if (config.lpf_hz >= 20) n->lastLpfHz = config.lpf_hz;
        if (mapa_fx_equal (&n->fx, &config)) { dirty = true; return; }
        n->fx = config;
        n->fxRevision = n->fxRevision >= 0x7ffffffe ? 1 : n->fxRevision + 1;
        n->fxChangedMs = nowMs();
        dirty = true;
        // Timer coalesces slider gestures and retries until the audio task acknowledges.
    }
}

void NodeManager::sendConfigLocked (const NodeInfo& n)
{
    if (n.name.isEmpty())
        return;
    juce::uint8 out[160];
    const int k = mapa_osc_build (out, sizeof out, MAPA_OSC_CONFIG, "ss", n.name.toRawUTF8(),
                                  colourToHex (n.colour).toRawUTF8());
    if (k > 0)
        sendToNode (n, out, k);
}

void NodeManager::sendPlayLocked (const NodeInfo& n)
{
    // firmware 0.2 : le fichier affecté démarre à la position de la pièce
    juce::uint8 out[256];
    const int k = mapa_osc_build (out, sizeof out, MAPA_OSC_PLAY, "ishhi", 0, n.file.toRawUTF8(),
                                  (int64_t) tstate.tMaster, (int64_t) (tstate.posUs * 48000 / 1000000),
                                  n.loop ? 1 : 0);
    if (k > 0)
        sendToNode (n, out, k);
}

void NodeManager::sendTransportLocked (NodeInfo& n)
{
    if (n.ip.isEmpty() || n.port == 0)
        return;
    n.transportSentMs = nowMs();
    if (n.isV2())
    {
        juce::uint8 out[96];
        const int k = mapa_osc_build (out, sizeof out, MAPA_OSC_TRANSPORT, "iihhi", tstate.rev, (int) tstate.state,
                                      (int64_t) tstate.tMaster, (int64_t) tstate.posUs, tstate.fadeMs);
        if (k > 0)
            sendToNode (n, out, k);
        return;
    }
    if (tstate.state == Transport::Play)
        sendPlayLocked (n); // la pause n'existe pas en 0.2 : l'arrêt est envoyé par broadcastTransportLocked
}

void NodeManager::broadcastTransportLocked()
{
    juce::uint8 stopMsg[64];
    const int ks = mapa_osc_build (stopMsg, sizeof stopMsg, MAPA_OSC_STOP, "hi", (int64_t) 0, juce::jmax (1, tstate.fadeMs));
    const auto now = nowMs();
    for (auto& n : nodes)
    {
        if (! n.isV2() && tstate.state != Transport::Play)
        {
            // firmware 0.2 : arrêt (aussi pour une pause), réconcilié au hello s'il est perdu
            n.stopPending = true;
            n.stopSentMs = now;
            n.stopFadeMs = juce::jmax (0, tstate.fadeMs);
            n.stopRetryLogged = false;
            if (ks > 0)
                sendToNode (n, stopMsg, ks);
            continue;
        }
        n.stopPending = false;
        if (n.isOnline (now, timeoutMs()))
            sendTransportLocked (n);
    }
}

int32_t NodeManager::nextRev (int32_t last) const
{
    // croissante même après un redémarrage de l'app (PROTOCOL.md, Révisions)
    return juce::jmax (last + 1, (int32_t) (juce::Time::currentTimeMillis() / 1000));
}

void NodeManager::handleVoices (const mapa_osc_msg_t& m, const juce::String& ip, int port)
{
    if (m.argc < 7 + 2 * MAPA_PLAYERS)
        return;
    juce::String heldName;
    int heldIndex = -1;
    juce::int64 heldPos = 0;
    {
        const juce::ScopedLock sl (lock);
        for (auto& n : nodes)
        {
            if (n.ip != ip || n.port != port)
                continue;
            n.transportAck = mapa_osc_get_i32 (&m, 0, 0);
            n.trigAck = mapa_osc_get_i32 (&m, 1, 0);
            n.scoreSha = juce::String::fromUTF8 (mapa_osc_get_str (&m, 2, ""));
            n.piecePosUs = mapa_osc_get_i64 (&m, 3, 0);
            n.hold = mapa_osc_get_i32 (&m, 4, -1);
            n.freeVoices = mapa_osc_get_i32 (&m, 5, 0);
            n.refused = mapa_osc_get_i32 (&m, 6, 0);
            for (int k = 0; k < MAPA_PLAYERS; ++k)
            {
                n.playerState[(size_t) k] = mapa_osc_get_i32 (&m, 7 + 2 * k, 0);
                n.playerPos[(size_t) k] = mapa_osc_get_i64 (&m, 8 + 2 * k, 0);
                n.playerStep[(size_t) k] = mapa_osc_get_i32 (&m, 7 + 2 * MAPA_PLAYERS + k, -1);
            }
            n.voicesMs = nowMs();
            // point d'arrêt atteint par un oiseau qui a bien la lecture courante : la pièce attend un GO
            if (n.hold >= 0 && tstate.state == Transport::Play && n.transportAck == tstate.rev)
            {
                heldIndex = n.hold;
                heldPos = n.piecePosUs;
                heldName = n.displayName();
            }
            break;
        }
        if (heldIndex >= 0)
        {
            held = heldIndex;
            tstate.state = Transport::Pause;
            tstate.posUs = heldPos;
            tstate.tMaster = 0;
            tstate.fadeMs = 10;
            tstate.rev = nextRev (tstate.rev);
            broadcastTransportLocked(); // les autres oiseaux se figent au même point
        }
    }
    if (heldIndex >= 0)
        log ("Point d'arrêt "_u8 + juce::String (heldIndex + 1) + " atteint : en attente de GO"_u8);
}

// ---------------------------------------------------------------------------
// API (thread message)
// ---------------------------------------------------------------------------
NodeInfo* NodeManager::findLocked (const juce::String& mac)
{
    for (auto& n : nodes)
        if (n.mac == mac)
            return &n;
    return nullptr;
}

const NodeInfo* NodeManager::findLocked (const juce::String& mac) const
{
    for (auto& n : nodes)
        if (n.mac == mac)
            return &n;
    return nullptr;
}

std::vector<NodeInfo> NodeManager::snapshot() const
{
    const juce::ScopedLock sl (lock);
    return nodes;
}

int NodeManager::indexOf (const juce::String& mac) const
{
    const juce::ScopedLock sl (lock);
    for (size_t i = 0; i < nodes.size(); ++i)
        if (nodes[i].mac == mac)
            return (int) i;
    return -1;
}

void NodeManager::addKnownNode (const NodeInfo& n)
{
    const juce::ScopedLock sl (lock);
    if (findLocked (n.mac) == nullptr)
        nodes.push_back (n);
}

void NodeManager::forgetNode (const juce::String& mac)
{
    const juce::ScopedLock sl (lock);
    nodes.erase (std::remove_if (nodes.begin(), nodes.end(), [&] (const NodeInfo& n) { return n.mac == mac; }),
                 nodes.end());
    dirty = true;
}
juce::String NodeManager::addVirtualRole (const juce::String& name)
{
    const juce::ScopedLock sl (lock);
    NodeInfo n;
    n.mac = "role-" + juce::Uuid().toString().substring (0, 8);
    n.name = name.substring (0, 31);
    n.colour = MapaTheme::nodePalette ((int) nodes.size());
    n.x = 2.0f + 2.0f * (float) (nodes.size() % 9);
    n.y = 2.0f + 2.0f * (float) (nodes.size() / 9 % 6);
    nodes.push_back (n);
    dirty = true;
    return n.mac;
}

bool NodeManager::assignCard (const juce::String& role, const juce::String& cardMac)
{
    juce::String roleName;
    {
        const juce::ScopedLock sl (lock);
        if (role == cardMac || cardMac.startsWith ("role-")) return false;
        auto r = std::find_if (nodes.begin(), nodes.end(), [&] (const NodeInfo& n) { return n.mac == role; });
        auto c = std::find_if (nodes.begin(), nodes.end(), [&] (const NodeInfo& n) { return n.mac == cardMac; });
        if (r == nodes.end() || c == nodes.end()) return false;
        // identité réseau et état remonté : ceux de la carte
        r->mac = c->mac;
        r->ip = c->ip; r->port = c->port; r->fw = c->fw; r->nodeName = c->nodeName; r->defaultFile = c->defaultFile;
        r->rssi = c->rssi; r->batMv = c->batMv; r->sdFreeMb = c->sdFreeMb; r->state = c->state; r->codec = c->codec;
        r->psramKb = c->psramKb; r->proto = c->proto; r->offsetUs = c->offsetUs; r->rttUs = c->rttUs;
        r->lastSeenMs = c->lastSeenMs; r->everSeen = c->everSeen; r->voices = c->voices; r->httpPort = c->httpPort;
        r->fxProtocol = c->fxProtocol; r->fxCapabilities = c->fxCapabilities;
        r->transportAck = r->trigAck = 0; r->scoreSha.clear(); r->transportSentMs = 0;
        r->fxAck = 0; r->fxChangedMs = nowMs(); r->fxReapplyPending = true;
        roleName = r->displayName();
        const auto keep = r->mac;
        nodes.erase (std::remove_if (nodes.begin(), nodes.end(), [&] (const NodeInfo& n) { return n.mac == keep && &n != &*r; }),
                     nodes.end());
        if (auto* n = findLocked (keep))
        {
            sendConfigLocked (*n);    // le nom et la couleur du rôle
            sendAudioOutLocked (*n);
            sendFxLocked (*n);
            sendGainLocked (*n, 0);
            sendTransportLocked (*n);
        }
        dirty = true;
    }
    log ("« "_u8 + roleName + " » joue désormais sur la carte "_u8 + cardMac);
    return true;
}

void NodeManager::replaceSessionNodes (std::vector<NodeInfo> replacement)
{
    stopAll (100, true);
    const juce::ScopedLock sl (lock);
    nodes = std::move (replacement);
    dirty = true;
}

void NodeManager::setGainDb (const juce::String& mac, float db, int rampMs)
{
    const juce::ScopedLock sl (lock);
    if (auto* n = findLocked (mac))
    {
        n->fading = false; // un geste manuel reprend la main sur un fondu de cue
        n->gainDb = juce::jlimit (-60.0f, 6.0f, db);
        sendGainLocked (*n, rampMs);
        dirty = true;
    }
}

void NodeManager::fadeTo (const juce::String& mac, float db, double durationMs)
{
    const juce::ScopedLock sl (lock);
    if (auto* n = findLocked (mac))
    {
        db = juce::jlimit (-60.0f, 6.0f, db);
        if (durationMs < 30.0)
        {
            n->fading = false;
            n->gainDb = db;
            sendGainLocked (*n, 30);
        }
        else
        {
            n->fading = true;
            n->fadeFromDb = n->gainDb;
            n->fadeToDb = db;
            n->fadeStartMs = juce::Time::getMillisecondCounterHiRes();
            n->fadeDurMs = durationMs;
        }
        dirty = true;
    }
}

bool NodeManager::anyFadeRunning() const
{
    const juce::ScopedLock sl (lock);
    return std::any_of (nodes.begin(), nodes.end(), [] (const NodeInfo& n) { return n.fading; });
}

void NodeManager::timerCallback()
{
    // fondus de cue : interpolation en dB, envoi à 20 Hz avec une rampe de 50 ms côté nœud
    const double now = juce::Time::getMillisecondCounterHiRes();
    juce::StringArray lines, details;
    const juce::ScopedLock sl (lock);
    for (auto& r : repeats) // déclenchements : deux répétitions, 50 ms d'écart
        if (r.remaining-- > 0)
            sendTo (r.ip, r.port, r.data.data(), (int) r.data.size());
    repeats.erase (std::remove_if (repeats.begin(), repeats.end(), [] (const PendingSend& r) { return r.remaining <= 0; }),
                   repeats.end());
    for (auto& n : nodes)
    {
        const bool online = n.isOnline (now, timeoutMs());
        // état de transport : répété toutes les 200 ms jusqu'à l'accusé, puis toutes les 2 s
        if (online && n.isV2() && ((n.transportAck != tstate.rev && now - n.transportSentMs >= 200)
                                   || now - n.transportSentMs >= 2000))
            sendTransportLocked (n);
        if (n.wasOnline && ! online) lines.add ("« "_u8 + n.displayName() + " » hors ligne"_u8);
        n.wasOnline = online;
        if (online && n.fxProtocol == MAPA_FX_PROTOCOL_VERSION && ! n.fxNoAckLogged && n.fxAck != n.fxRevision
            && now - juce::jmax (n.fxChangedMs, n.fxAckMs) > 2000)
        {
            lines.add ("« "_u8 + n.displayName() + " » : effets non confirmés depuis 2 s"_u8);
            details.add (n.displayName() + " : révision FX "_u8 + juce::String (n.fxRevision) + " sans accusé"_u8);
            n.fxNoAckLogged = true;
        }
        if ((n.fxAck != n.fxRevision || now - n.fxAckMs > 1500) && now - n.fxSentMs >= 100)
            sendFxLocked (n);
        if (! n.fading)
            continue;
        const double t = juce::jlimit (0.0, 1.0, (now - n.fadeStartMs) / n.fadeDurMs);
        n.gainDb = (float) (n.fadeFromDb + (n.fadeToDb - n.fadeFromDb) * t);
        if (t >= 1.0)
        {
            n.gainDb = n.fadeToDb;
            n.fading = false;
        }
        sendGainLocked (n, 50);
    }
    for (const auto& l : lines) log (l);
    for (const auto& l : details) detail (l);
}

void NodeManager::setMute (const juce::String& mac, bool m)
{
    const juce::ScopedLock sl (lock);
    if (auto* n = findLocked (mac))
    {
        n->mute = m;
        sendGainLocked (*n, 20);
        dirty = true;
    }
}

void NodeManager::setSolo (const juce::String& mac, bool s)
{
    const juce::ScopedLock sl (lock);
    if (auto* n = findLocked (mac))
    {
        n->solo = s;
        sendAllGainsLocked (20);
        dirty = true;
    }
}

void NodeManager::setMasterDb (float db)
{
    const juce::ScopedLock sl (lock);
    masterDb = juce::jlimit (-60.0f, MapaTheme::kMasterMaxDb, db); // le master ne pousse pas le numérique au-delà de 0 dB
    sendAllGainsLocked (40);
    dirty = true;
}

float NodeManager::getMasterDb() const
{
    const juce::ScopedLock sl (lock);
    return masterDb;
}

void NodeManager::setPosition (const juce::String& mac, float x, float y)
{
    const juce::ScopedLock sl (lock);
    if (auto* n = findLocked (mac))
    {
        n->x = x;
        n->y = y;
        n->placed = true;
        dirty = true;
    }
}

void NodeManager::setName (const juce::String& mac, const juce::String& name)
{
    const juce::ScopedLock sl (lock);
    if (auto* n = findLocked (mac))
    {
        n->name = name.substring (0, 31);
        sendConfigLocked (*n);
        dirty = true;
    }
}

void NodeManager::setColour (const juce::String& mac, juce::Colour c)
{
    const juce::ScopedLock sl (lock);
    if (auto* n = findLocked (mac))
    {
        n->colour = c;
        sendConfigLocked (*n);
        dirty = true;
    }
}

void NodeManager::setFile (const juce::String& mac, const juce::String& file)
{
    const juce::ScopedLock sl (lock);
    if (auto* n = findLocked (mac))
    {
        n->file = file;
        dirty = true;
    }
}

void NodeManager::setAudioOut (const juce::String& mac, bool paOn, int route, int outVolDb)
{
    juce::String desc;
    {
        const juce::ScopedLock sl (lock);
        auto* n = findLocked (mac);
        if (n == nullptr)
            return;
        n->paOn = paOn;
        n->outRoute = juce::jlimit (0, 2, route);
        n->outVolDb = juce::jlimit (-45, 4, outVolDb);
        sendAudioOutLocked (*n);
        dirty = true;
        desc = n->displayName();
    }
    log ("Sortie audio de « "_u8 + desc + " » : ampli HP "_u8 + (paOn ? "activé"_u8 : "coupé"_u8) + " · "_u8
         + (route == 1 ? "jack seulement" : route == 2 ? "borniers HP seulement" : "jack et borniers HP")
         + " · "_u8 + juce::String (outVolDb) + " dB");
}

void NodeManager::setLoop (const juce::String& mac, bool loop)
{
    const juce::ScopedLock sl (lock);
    if (auto* n = findLocked (mac))
    {
        n->loop = loop;
        dirty = true;
    }
}

void NodeManager::transportPlay (int startDelayMs)
{
    int count = 0;
    juce::int64 pos;
    {
        const juce::ScopedLock sl (lock);
        if (tstate.state == Transport::Play)
            return;
        tstate.posUs = tstate.state == Transport::Stop ? 0 : tstate.posUs;
        tstate.state = Transport::Play;
        tstate.tMaster = MasterClock::nowUs() + (juce::int64) juce::jmax (0, startDelayMs) * 1000;
        tstate.fadeMs = 0;
        tstate.rev = nextRev (tstate.rev);
        held = -1;
        pos = tstate.posUs;
        broadcastTransportLocked();
        for (const auto& n : nodes)
            count += n.isOnline (nowMs(), timeoutMs()) ? 1 : 0;
    }
    log ("Lecture : "_u8 + juce::String (count) + (count > 1 ? " oiseaux" : " oiseau")
         + (pos > 0 ? " depuis "_u8 + juce::String ((double) pos * 1e-6, 1) + " s" : juce::String()));
    detail ("PLAY : départ à T+"_u8 + juce::String (startDelayMs) + " ms, révision "_u8 + juce::String (tstate.rev));
}

void NodeManager::transportPause (int fadeMs)
{
    {
        const juce::ScopedLock sl (lock);
        if (tstate.state != Transport::Play)
            return;
        // même date pour tous (petite avance réseau) ; l'horloge se fige à la fin du fondu
        const auto t = MasterClock::nowUs() + 60000;
        const auto at = t >= tstate.tMaster ? tstate.posUs + (t - tstate.tMaster) : tstate.posUs;
        tstate.state = Transport::Pause;
        tstate.posUs = at + (juce::int64) juce::jmax (10, fadeMs) * 1000;
        tstate.tMaster = t;
        tstate.fadeMs = juce::jmax (10, fadeMs);
        tstate.rev = nextRev (tstate.rev);
        broadcastTransportLocked();
    }
    log (fadeMs >= 200 ? "Pause d'urgence"_u8 : "Pause"_u8);
}

void NodeManager::transportStop (int fadeMs)
{
    {
        const juce::ScopedLock sl (lock);
        tstate.state = Transport::Stop;
        tstate.posUs = 0;
        tstate.tMaster = 0;
        tstate.fadeMs = juce::jmax (1, fadeMs);
        tstate.rev = nextRev (tstate.rev);
        held = -1;
        broadcastTransportLocked();
    }
    detail ("STOP (fondu " + juce::String (fadeMs) + " ms)");
}

void NodeManager::transportSeek (juce::int64 posUs, int startDelayMs)
{
    posUs = juce::jmax<juce::int64> (0, posUs);
    const juce::ScopedLock sl (lock);
    if (tstate.state == Transport::Play)
    {
        tstate.tMaster = MasterClock::nowUs() + (juce::int64) juce::jmax (0, startDelayMs) * 1000;
        tstate.fadeMs = 0;
    }
    else
    {
        tstate.state = Transport::Pause; // les oiseaux préparent leurs voix à cette position
        tstate.tMaster = 0;
        tstate.fadeMs = 10;
    }
    tstate.posUs = posUs;
    tstate.rev = nextRev (tstate.rev);
    held = -1;
    broadcastTransportLocked();
}

bool NodeManager::transportLoop (juce::int64 fromUs, juce::int64 toUs, int minLeadMs)
{
    const juce::ScopedLock sl (lock);
    if (tstate.state != Transport::Play)
        return false;
    const auto now = MasterClock::nowUs();
    if (tstate.rev == loopRev && now < tstate.tMaster)
        return true; // déjà programmé
    const auto at = tstate.tMaster + (fromUs - tstate.posUs); // date où la lecture atteint fromUs
    if (at < now + (juce::int64) juce::jmax (0, minLeadMs) * 1000)
        return false;
    loopFromPos = tstate.posUs;
    loopFromT = tstate.tMaster;
    tstate.posUs = juce::jmax<juce::int64> (0, toUs);
    tstate.tMaster = at;
    tstate.fadeMs = 0;
    tstate.rev = nextRev (tstate.rev);
    loopRev = tstate.rev;
    held = -1;
    broadcastTransportLocked();
    return true;
}

NodeManager::TransportState NodeManager::transport() const
{
    const juce::ScopedLock sl (lock);
    return tstate;
}

juce::int64 NodeManager::piecePositionUs() const
{
    const juce::ScopedLock sl (lock);
    if (tstate.state != Transport::Play)
        return tstate.posUs;
    const auto now = MasterClock::nowUs();
    if (tstate.rev == loopRev && now < tstate.tMaster)
        return loopFromPos + juce::jmax<juce::int64> (0, now - loopFromT); // raccord de boucle à venir : ancienne lecture
    return now > tstate.tMaster ? tstate.posUs + (now - tstate.tMaster) : tstate.posUs;
}

int NodeManager::heldAt() const
{
    const juce::ScopedLock sl (lock);
    return held;
}

int NodeManager::suggestedStartDelayMs() const
{
    const juce::ScopedLock sl (lock);
    int worst = 0;
    const auto now = nowMs();
    for (const auto& n : nodes)
        if (n.isOnline (now, timeoutMs()))
            worst = juce::jmax (worst, n.rttUs / 1000);
    return juce::jlimit (80, 300, 2 * worst + 40);
}

void NodeManager::stopAll (int fadeMs, bool quiet)
{
    transportStop (fadeMs);
    if (! quiet)
        log ("STOP");
}

bool NodeManager::isPlaying() const
{
    const juce::ScopedLock sl (lock);
    return tstate.state == Transport::Play;
}

void NodeManager::triggerPlayer (const juce::String& mac, int slot, int action, float velocity, bool synced)
{
    if (slot < 0 || slot >= MAPA_PLAYERS)
        return;
    const juce::ScopedLock sl (lock);
    auto* n = findLocked (mac);
    if (n == nullptr || ! n->isV2() || n->ip.isEmpty())
        return;
    trigRev = nextRev (trigRev);
    const auto t = synced ? MasterClock::nowUs() + (juce::int64) suggestedStartDelayMs() * 1000 : 0;
    juce::uint8 out[96];
    const int k = mapa_osc_build (out, sizeof out, MAPA_OSC_VOICE_TRIG, "iiihf", trigRev, slot, action, (int64_t) t,
                                  (double) juce::jlimit (0.0f, 4.0f, velocity));
    if (k <= 0)
        return;
    sendToNode (*n, out, k);
    repeats.push_back ({ n->ip, n->port, std::vector<juce::uint8> (out, out + k), 2 });
}

void NodeManager::setPlayers (const juce::String& mac, const PlayerBank& bank)
{
    const juce::ScopedLock sl (lock);
    if (auto* n = findLocked (mac))
    {
        n->players = bank;
        dirty = true;
    }
}

void NodeManager::setPlayerSlot (const juce::String& mac, int slot, const PlayerSlot& s)
{
    if (slot < 0 || slot >= MAPA_PLAYERS)
        return;
    const juce::ScopedLock sl (lock);
    if (auto* n = findLocked (mac))
    {
        n->players[(size_t) slot] = s;
        dirty = true;
    }
}

void NodeManager::sendMatrix (const juce::String& mac, const std::array<float, MAPA_MATRIX>& gains)
{
    const juce::ScopedLock sl (lock);
    auto* n = findLocked (mac);
    if (n == nullptr || ! n->isV2() || n->ip.isEmpty()) return;
    juce::uint8 out[96];
    const int k = mapa_osc_build (out, sizeof out, MAPA_OSC_MATRIX, "iffff", ++matrixSeq, (double) gains[0], (double) gains[1],
                                  (double) gains[2], (double) gains[3]);
    if (k > 0) sendToNode (*n, out, k);
}

void NodeManager::setPlayerLive (const juce::String& mac, int slot, float gainDb, float speed)
{
    if (slot < 0 || slot >= MAPA_PLAYERS)
        return;
    const juce::ScopedLock sl (lock);
    auto* n = findLocked (mac);
    if (n == nullptr)
        return;
    auto& p = n->players[(size_t) slot];
    p.gainDb = juce::jlimit (-80.0f, 12.0f, gainDb);
    p.speed = juce::jlimit (0.25f, 2.0f, speed);
    dirty = true;
    if (! n->isV2())
        return;
    juce::uint8 out[64];
    const int k = mapa_osc_build (out, sizeof out, MAPA_OSC_VOICE_SET, "iffi", slot,
                                  (double) MapaTheme::dbToGain (p.gainDb), (double) p.speed, 20);
    if (k > 0)
        sendToNode (*n, out, k);
}

void NodeManager::identify (const juce::String& mac, int durationMs)
{
    juce::uint8 out[32];
    const int k = mapa_osc_build (out, sizeof out, MAPA_OSC_IDENTIFY, "i", durationMs);
    juce::String name;
    {
        const juce::ScopedLock sl (lock);
        if (auto* n = findLocked (mac); n != nullptr && k > 0)
        {
            sendToNode (*n, out, k);
            n->identifyUntilMs = juce::Time::getMillisecondCounterHiRes() + durationMs;
            name = n->displayName();
        }
    }
    if (name.isNotEmpty())
        log ("Identification de « "_u8 + name + " »"_u8);
}

// ---------------------------------------------------------------------------
void NodeManager::log (const juce::String& line) { write (line, true); }
void NodeManager::detail (const juce::String& line) { write (line, false); }

void NodeManager::write (const juce::String& line, bool toScreen)
{
    const juce::ScopedLock sl (logLock);
    const auto stamped = juce::Time::getCurrentTime().toString (false, true, true, true) + "  " + line;
    // journal persistant : ~/Library/Logs/MAPA/MAPA Master.log
    static const juce::File logFile = juce::File::getSpecialLocation (juce::File::userHomeDirectory)
                                          .getChildFile ("Library/Logs/MAPA/MAPA Master.log");
    if (! logFile.getParentDirectory().exists())
        logFile.getParentDirectory().createDirectory();
    logFile.appendText (juce::Time::getCurrentTime().formatted ("%Y-%m-%d ") + stamped + "\n", false, false, "\n");
    if (! toScreen) return;
    pendingLog.add (stamped);
    if (pendingLog.size() > kLogCap)
        pendingLog.removeRange (0, pendingLog.size() - kLogCap);
}

juce::StringArray NodeManager::drainLog()
{
    const juce::ScopedLock sl (logLock);
    juce::StringArray out;
    out.swapWith (pendingLog);
    return out;
}

void NodeManager::markDirty()
{
    const juce::ScopedLock sl (lock);
    dirty = true;
}

bool NodeManager::consumeDirty()
{
    const juce::ScopedLock sl (lock);
    const bool d = dirty;
    dirty = false;
    return d;
}
