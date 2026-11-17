#include "stream/StreamSender.h"

#include "core/MasterClock.h"
#include "core/Text.h"

namespace
{
juce::int64 indexOf (juce::int64 tUs) // = stream_rx_index du firmware
{
    const juce::int64 q = tUs * 6;
    return q >= 0 ? q / 125 : -((-q + 124) / 125);
}
juce::int64 timeOf (juce::int64 index) // plus petite date dont l'indice est index
{
    const juce::int64 q = index * 125;
    return q >= 0 ? (q + 5) / 6 : -((-q) / 6);
}
} // namespace

StreamSender::StreamSender() : juce::Thread ("MAPA stream")
{
    for (auto& c : channel) c.store (-1);
    clock = [] { return (juce::int64) MasterClock::nowUs(); };
}

StreamSender::~StreamSender() { stop(); }

juce::String StreamSender::start (int latencyMs)
{
    stop();
    latency.store (juce::jlimit (40, 1000, latencyMs));
    int needed = 2;
    for (auto& c : channel) needed = juce::jmax (needed, c.load() + 1);
    const auto err = deviceManager.initialise (needed, 2, nullptr, true); // sorties 1-2 : écoute en régie
    if (err.isNotEmpty()) return err;
    auto* dev = deviceManager.getCurrentAudioDevice();
    if (dev == nullptr || dev->getActiveInputChannels().countNumberOfSetBits() == 0)
        return "aucune entrée audio disponible"_u8;
    running.store (true);
    deviceManager.addAudioCallback (this);
    startThread (juce::Thread::Priority::high);
    return {};
}

void StreamSender::stop()
{
    deviceManager.removeAudioCallback (this);
    deviceManager.closeAudioDevice();
    running.store (false);
    stopThread (500);
}

juce::String StreamSender::inputName() const
{
    auto* dev = deviceManager.getCurrentAudioDevice();
    return dev != nullptr ? dev->getName() : juce::String();
}

int StreamSender::inputChannels() const
{
    auto* dev = deviceManager.getCurrentAudioDevice();
    return dev != nullptr ? dev->getActiveInputChannels().countNumberOfSetBits() : 0;
}

void StreamSender::setSourceChannels (const std::array<int, kSources>& channels)
{
    for (int s = 0; s < kSources; ++s) channel[(size_t) s].store (channels[(size_t) s]);
}

void StreamSender::setRoutes (const std::vector<Route>& r)
{
    const juce::ScopedLock sl (routesLock);
    routes = r;
}

StreamSender::Stats StreamSender::stats()
{
    Stats s;
    s.packets = packets.load();
    s.blocks = blocks.load();
    s.droppedBlocks = droppedBlocks.load();
    s.jumps = jumps.load();
    s.sendErrors = sendErrors.load();
    s.driftPpm = driftPpm.load();
    s.backlogMs = fifo.getNumReady() / 48.0;
    s.peak = peak.exchange (0.0f);
    return s;
}

// ---------------------------------------------------------------------------
// carte son -> FIFO 48 kHz
// ---------------------------------------------------------------------------
void StreamSender::audioDeviceAboutToStart (juce::AudioIODevice* dev) { reset (dev->getCurrentSampleRate()); }

void StreamSender::beginForTest (double deviceRate, int latencyMs)
{
    latency.store (latencyMs);
    reset (deviceRate);
}

void StreamSender::setMonitor (bool on, int extraMs)
{
    monitorExtra.store (juce::jlimit (0, 500, extraMs));
    monitorOn.store (on);
}

int StreamSender::monitorDelayFrames() const
{
    return (int) std::lround ((latency.load() + monitorExtra.load()) * rate / 1000.0);
}

void StreamSender::reset (double deviceRate)
{
    rate = deviceRate > 0 ? deviceRate : 48000.0;
    monitorLine.assign ((size_t) (rate * 1.6) + 1, 0.0f); // latence (≤ 1 s) + décalage (≤ 0,5 s)
    monitorWrite = 0;
    phase = 0.0;
    prev.fill (0.0f);
    started = false;
    produced = skip = 0;
    errSmooth = corr = 0.0;
    fifo.reset();
}

void StreamSender::audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut,
                                                     int numSamples, const juce::AudioIODeviceCallbackContext&)
{
    processInput (in, numIn, numSamples);
    processMonitor (in, numIn, out, numOut, numSamples);
}

void StreamSender::processMonitor (const float* const* in, int numIn, float* const* out, int numOut, int frames)
{
    for (int c = 0; c < numOut; ++c)
        if (out[c] != nullptr) juce::FloatVectorOperations::clear (out[c], frames);
    if (monitorLine.empty()) return;
    const int size = (int) monitorLine.size();
    const int delay = juce::jlimit (0, size - 1, monitorDelayFrames());
    const bool on = monitorOn.load();
    for (int i = 0; i < frames; ++i)
    {
        float sum = 0.0f;
        for (int s = 0; s < kSources; ++s)
        {
            const int c = channel[(size_t) s].load();
            if (c >= 0 && c < numIn && in[c] != nullptr) sum += in[c][i];
        }
        monitorLine[(size_t) monitorWrite] = sum;
        int r = monitorWrite - delay;
        if (r < 0) r += size;
        const float v = on ? monitorLine[(size_t) r] : 0.0f;
        for (int c = 0; c < juce::jmin (numOut, 2); ++c)
            if (out[c] != nullptr) out[c][i] = v;
        if (++monitorWrite == size) monitorWrite = 0;
    }
}

void StreamSender::writeFrames (const float* frame8, int count)
{
    while (count > 0)
    {
        int s1, n1, s2, n2;
        const int n = juce::jmin (count, fifo.getFreeSpace());
        if (n <= 0) return; // FIFO pleine : le fil d'envoi est bloqué, ces trames sont perdues
        fifo.prepareToWrite (n, s1, n1, s2, n2);
        for (int ch = 0; ch < kSources; ++ch)
        {
            const float v = frame8 != nullptr ? frame8[ch] : 0.0f;
            if (n1 > 0) juce::FloatVectorOperations::fill (fifoBuf.getWritePointer (ch, s1), v, n1);
            if (n2 > 0) juce::FloatVectorOperations::fill (fifoBuf.getWritePointer (ch, s2), v, n2);
        }
        fifo.finishedWrite (n1 + n2);
        count -= n1 + n2;
    }
}

void StreamSender::processInput (const float* const* in, int numIn, int frames)
{
    const juce::int64 now = clock();
    if (! started)
    {
        started = true;
        t0Us = now;
        absBase.store (indexOf (now + (juce::int64) latency.load() * 1000));
        sent = 0;
    }
    // retard de la production sur l'horloge maître, en trames de sortie
    const double expected = (double) (now - t0Us) * 0.048;
    const double err = expected - (double) produced;
    if (std::abs (err) > 2400.0) // > 50 ms : rattrapage d'un coup
    {
        const auto jump = (juce::int64) std::llround (err);
        if (jump > 0) { writeFrames (nullptr, (int) juce::jmin<juce::int64> (jump, 48000)); produced += jump; }
        else skip += -jump;
        errSmooth = 0.0;
        jumps.fetch_add (1);
    }
    else
    {
        errSmooth += 0.02 * (err - errSmooth);
        corr = juce::jlimit (-0.002, 0.002, errSmooth * 2.0e-5);
    }
    driftPpm.store (corr * 1e6);
    const double step = rate / 48000.0 / (1.0 + corr); // trames d'entrée par trame de sortie

    std::array<const float*, kSources> src {};
    for (int s = 0; s < kSources; ++s)
    {
        const int c = channel[(size_t) s].load();
        src[(size_t) s] = c >= 0 && c < numIn ? in[c] : nullptr;
    }
    float pk = 0.0f;
    for (int s = 0; s < kSources; ++s)
        if (src[(size_t) s] != nullptr)
            pk = juce::jmax (pk, juce::FloatVectorOperations::findMaximum (src[(size_t) s], frames),
                             -juce::FloatVectorOperations::findMinimum (src[(size_t) s], frames));
    if (pk > peak.load()) peak.store (pk);

    // interpolation linéaire : x[-1] = prev, x[0..frames-1] = entrée
    std::array<float, kSources> frame {};
    while (phase <= (double) (frames - 1))
    {
        const int i = (int) std::floor (phase);
        const float f = (float) (phase - i);
        for (int s = 0; s < kSources; ++s)
        {
            const float* x = src[(size_t) s];
            if (x == nullptr) { frame[(size_t) s] = 0.0f; continue; }
            const float a = i < 0 ? prev[(size_t) s] : x[i];
            const float b = x[i + 1];
            frame[(size_t) s] = a + (b - a) * f;
        }
        if (skip > 0) --skip;
        else { writeFrames (frame.data(), 1); ++produced; }
        phase += step;
    }
    phase -= frames;
    for (int s = 0; s < kSources; ++s)
        prev[(size_t) s] = src[(size_t) s] != nullptr && frames > 0 ? src[(size_t) s][frames - 1] : 0.0f;
}

// ---------------------------------------------------------------------------
// FIFO -> paquets par oiseau
// ---------------------------------------------------------------------------
void StreamSender::run()
{
    while (! threadShouldExit())
    {
        pump();
        wait (2);
    }
}

void StreamSender::pump()
{
    std::vector<Route> rs;
    {
        const juce::ScopedLock sl (routesLock);
        rs = routes;
    }
    // trop de retard accumulé (fil d'envoi bloqué) : les blocs qui arriveraient après leur date sont écartés
    const int maxBacklog = juce::jmax (kBlock * 2, latency.load() * 48 - kBlock * 2);
    float mono[kBlock];
    juce::int16 pcm[kBlock];
    juce::uint8 packet[MAPA_STREAM_MAX_PACKET];
    while (fifo.getNumReady() >= kBlock)
    {
        int s1, n1, s2, n2;
        fifo.prepareToRead (kBlock, s1, n1, s2, n2);
        const juce::int64 index = absBase.load() + sent;
        sent += kBlock;
        blocks.fetch_add (1);
        const bool drop = fifo.getNumReady() > maxBacklog;
        if (drop) droppedBlocks.fetch_add (1);
        for (const auto& r : rs)
        {
            if (drop || r.ip.isEmpty()) continue;
            auto& st = states[r.mac];
            if (! st.primed) { st.gains = r.gains; st.primed = true; }
            std::fill (std::begin (mono), std::end (mono), 0.0f);
            for (int s = 0; s < kSources; ++s)
            {
                const float g0 = st.gains[(size_t) s], g1 = r.gains[(size_t) s];
                if (g0 == 0.0f && g1 == 0.0f) continue;
                const float dg = (g1 - g0) / (float) kBlock;
                for (int k = 0; k < kBlock; ++k)
                {
                    const float v = k < n1 ? fifoBuf.getSample (s, s1 + k) : fifoBuf.getSample (s, s2 + k - n1);
                    mono[k] += v * (g0 + dg * (float) k);
                }
            }
            st.gains = r.gains;
            for (int k = 0; k < kBlock; ++k)
                pcm[k] = (juce::int16) juce::jlimit (-32768, 32767, (int) std::lrint (mono[k] * 32767.0f));
            const auto len = mapa_stream_build (packet, sizeof packet, st.seq++, timeOf (index), MAPA_FMT_IMAADPCM, pcm, kBlock, &st.adpcm);
            if (len == 0) continue;
            if (sendHook) sendHook (r.ip, packet, (int) len);
            else if (socket.write (r.ip, MAPA_PORT_STREAM, packet, (int) len) < 0) sendErrors.fetch_add (1);
            packets.fetch_add (1);
        }
        fifo.finishedRead (kBlock);
    }
}
