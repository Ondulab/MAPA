#include "nodes/NodeManager.h"
#include "core/Text.h"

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
        log ("ERREUR : port UDP " + juce::String (port)
             + " déjà utilisé (un autre maître tourne ? tools/mapa_cli.py master ?)"_u8);
        socket.reset();
        return false;
    }
    boundPort = port;
    listening = true;
    startThread (juce::Thread::Priority::high);
    log ("Écoute OSC sur le port "_u8 + juce::String (port) + " (nœuds → maître)"_u8);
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

        bool cameOnline = false, isNew = false;
        {
            const juce::ScopedLock sl (lock);
            auto* n = findLocked (mac);
            if (n == nullptr)
            {
                NodeInfo fresh;
                fresh.mac = mac;
                fresh.colour = MapaTheme::nodePalette ((int) nodes.size());
                const int k = (int) nodes.size();
                // position provisoire en couronne, en attendant que l'utilisateur le place
                fresh.x = 10.0f + 6.0f * std::cos ((float) k * 0.52f);
                fresh.y = 7.0f + 4.5f * std::sin ((float) k * 0.52f);
                nodes.push_back (fresh);
                n = &nodes.back();
                isNew = true;
                dirty = true;
            }
            cameOnline = ! n->isOnline (nowMs(), timeoutMs());
            n->ip = ip;
            n->port = port;
            n->fw = mapa_osc_get_str (&m, 1, "");
            n->nodeName = mapa_osc_get_str (&m, 2, "");
            n->rssi = mapa_osc_get_i32 (&m, 4, 0);
            n->batMv = mapa_osc_get_i32 (&m, 5, 0);
            n->sdFreeMb = mapa_osc_get_i32 (&m, 6, 0);
            n->state = mapa_osc_get_i32 (&m, 7, 0);
            n->offsetUs = mapa_osc_get_i64 (&m, 8, 0);
            n->rttUs = mapa_osc_get_i32 (&m, 9, 0);
            n->defaultFile = mapa_osc_get_str (&m, 10, "");
            n->codec = mapa_osc_get_i32 (&m, 11, 0);
            n->psramKb = mapa_osc_get_i32 (&m, 12, 0);
            n->proto = mapa_osc_get_i32 (&m, 13, 0);
            n->lastSeenMs = nowMs();
            n->everSeen = true;

            if (n->name.isEmpty() && n->nodeName.isNotEmpty())
                n->name = n->nodeName; // on adopte le nom stocké dans le nœud

            if (cameOnline)
            {
                // (re)connexion : on pousse nom/couleur, gain, et on rattrape la lecture en cours
                sendConfigLocked (*n);
                sendAudioOutLocked (*n);
                sendGainLocked (*n, 0);
                if (playing)
                    sendPlayLocked (*n);
            }
        }

        juce::uint8 out[32];
        const int k = mapa_osc_build (out, sizeof out, MAPA_OSC_WELCOME, "i", MAPA_PROTOCOL_VERSION);
        if (k > 0)
            sendTo (ip, port, out, k);

        if (isNew)
            log ("Nouveau nœud "_u8 + mac + " @ " + ip + ":" + juce::String (port) + " fw "
                 + juce::String (mapa_osc_get_str (&m, 1, "?")));
        else if (cameOnline)
            log ("Nœud "_u8 + mac + " en ligne @ " + ip);
        return;
    }

    if (address == MAPA_OSC_METER)
    {
        const juce::ScopedLock sl (lock);
        for (auto& n : nodes)
            if (n.ip == ip && n.port == port)
            {
                n.rms = mapa_osc_get_f32 (&m, 0, 0.0f);
                n.peak = mapa_osc_get_f32 (&m, 1, 0.0f);
                break;
            }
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
            log ("Touche KEY" + juce::String (key) + (pressed ? " appuyée"_u8 : " relâchée"_u8) + " sur " + mac);
            if (onKey)
                juce::MessageManager::callAsync ([weak = juce::WeakReference<NodeManager> (this), mac, key, pressed] {
                    if (weak != nullptr && weak->onKey) weak->onKey (mac, key, pressed);
                });
        }
        return;
    }

    log ("OSC inattendu de " + ip + ":" + juce::String (port) + " " + address);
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
    const int k = mapa_osc_build (out, sizeof out, MAPA_OSC_AUDIO_OUT, "iii", n.paOn ? 1 : 0, n.outRoute, n.outVolDb);
    if (k > 0)
        sendToNode (n, out, k);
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
    juce::uint8 out[256];
    const int k = mapa_osc_build (out, sizeof out, MAPA_OSC_PLAY, "ishhi", 0, n.file.toRawUTF8(),
                                  (int64_t) playStartUs, (int64_t) 0, n.loop ? 1 : 0);
    if (k > 0)
        sendToNode (n, out, k);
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
    const juce::ScopedLock sl (lock);
    for (auto& n : nodes)
    {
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
    masterDb = juce::jlimit (-60.0f, 6.0f, db);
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
    log ("Sortie de « "_u8 + desc + " » : ampli HP "_u8 + (paOn ? "ON" : "OFF") + ", "
         + (route == 1 ? "casque/ligne seul" : route == 2 ? "HP seuls" : "casque/ligne + HP")
         + ", volume codec " + juce::String (outVolDb) + " dB");
}

void NodeManager::sendDiag (const juce::String& mac, const juce::String& cmd, int arg)
{
    juce::uint8 out[64];
    const int k = mapa_osc_build (out, sizeof out, MAPA_OSC_DIAG, "si", cmd.toRawUTF8(), arg);
    {
        const juce::ScopedLock sl (lock);
        if (auto* n = findLocked (mac); n != nullptr && k > 0)
            sendToNode (*n, out, k);
    }
    log ("Diagnostic → "_u8 + mac + " : " + cmd + " " + juce::String (arg));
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

void NodeManager::playAll (int startDelayMs)
{
    int count = 0;
    {
        const juce::ScopedLock sl (lock);
        playStartUs = MasterClock::nowUs() + (juce::int64) startDelayMs * 1000;
        playing = true;
        const auto now = nowMs();
        for (const auto& n : nodes)
            if (n.isOnline (now, timeoutMs()))
            {
                sendPlayLocked (n);
                ++count;
            }
    }
    log ("PLAY → "_u8 + juce::String (count) + " nœud(s), départ à T+"_u8 + juce::String (startDelayMs) + " ms");
}

void NodeManager::stopAll (int fadeMs)
{
    juce::uint8 out[64];
    const int k = mapa_osc_build (out, sizeof out, MAPA_OSC_STOP, "hi", (int64_t) 0, fadeMs);
    {
        const juce::ScopedLock sl (lock);
        playing = false;
        if (k > 0)
            for (const auto& n : nodes)
                sendToNode (n, out, k);
    }
    log ("STOP (fondu " + juce::String (fadeMs) + " ms)");
}

bool NodeManager::isPlaying() const
{
    const juce::ScopedLock sl (lock);
    return playing;
}

double NodeManager::playheadSeconds() const
{
    const juce::ScopedLock sl (lock);
    if (! playing)
        return 0.0;
    return (double) juce::jmax<juce::int64> (0, MasterClock::nowUs() - playStartUs) * 1.0e-6;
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
        log ("Identification de « "_u8 + name + " » : LED + arpège pendant "_u8 + juce::String (durationMs / 1000.0, 1) + " s");
}

// ---------------------------------------------------------------------------
void NodeManager::log (const juce::String& line)
{
    const juce::ScopedLock sl (logLock);
    const auto stamped = juce::Time::getCurrentTime().toString (false, true, true, true) + "  " + line;
    // journal persistant : ~/Library/Logs/MAPA/MAPA Master.log
    static const juce::File logFile = juce::File::getSpecialLocation (juce::File::userHomeDirectory)
                                          .getChildFile ("Library/Logs/MAPA/MAPA Master.log");
    if (! logFile.getParentDirectory().exists())
        logFile.getParentDirectory().createDirectory();
    logFile.appendText (juce::Time::getCurrentTime().formatted ("%Y-%m-%d ") + stamped + "\n", false, false, "\n");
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
