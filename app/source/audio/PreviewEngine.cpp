#include "audio/PreviewEngine.h"

#include "core/Text.h"
#include "files/FileSyncService.h"
#include "mapa_protocol.h"
#include "score_json.h"

namespace
{
constexpr uint32_t kRingFrames = 48000; // 1 s par voix, comme sur l'oiseau
constexpr int kClips = 256;

void spinLock (void* c) { static_cast<juce::SpinLock*> (c)->enter(); }
void spinUnlock (void* c) { static_cast<juce::SpinLock*> (c)->exit(); }

/** Fichier de la bibliothèque ouvert pour une voix (lu par le fil de remplissage). */
struct OpenFile
{
    std::unique_ptr<juce::AudioFormatReader> reader;
    juce::AudioBuffer<float> buf;
};
} // namespace

struct PreviewEngine::Bird
{
    juce::SpinLock lock;
    std::vector<int16_t> ringMem[PB_VOICES];
    std::vector<pb_clip_t> clips[2];
    pb_score_t scores[2] {};
    std::vector<uint8_t> done;
    pb_t pb;

    Bird()
    {
        int16_t* rings[PB_VOICES];
        for (int i = 0; i < PB_VOICES; ++i)
        {
            ringMem[i].assign (2 * kRingFrames, 0);
            rings[i] = ringMem[i].data();
        }
        for (int k = 0; k < 2; ++k)
        {
            clips[k].resize (kClips);
            scores[k].clips = clips[k].data();
            scores[k].cap = kClips;
        }
        done.assign (kClips, 0);
        const pb_lock_t l { &lock, spinLock, spinUnlock };
        pb_init (&pb, rings, kRingFrames, &scores[0], &scores[1], done.data(), &l);
    }
};

PreviewEngine::PreviewEngine (FileSyncService& f) : juce::Thread ("MAPA pré-écoute"_u8), files (f)
{
    startThread (juce::Thread::Priority::high);
}

PreviewEngine::~PreviewEngine()
{
    close();
    stopThread (2000);
    // fichiers encore ouverts par les voix (le fil de lecture est arrêté)
    for (auto& b : snapshot())
        for (auto& v : b->pb.voices)
            if (v.handle != nullptr)
            {
                delete static_cast<OpenFile*> (v.handle);
                v.handle = nullptr;
            }
}

juce::String PreviewEngine::open()
{
    if (deviceOpen) return {};
    juce::AudioDeviceManager::AudioDeviceSetup setup;
    auto err = deviceManager.initialise (0, 2, nullptr, true);
    if (err.isNotEmpty()) return err;
    deviceManager.getAudioDeviceSetup (setup);
    setup.sampleRate = 48000.0; // préférée ; sinon la carte garde la sienne et on rééchantillonne
    deviceManager.setAudioDeviceSetup (setup, true);
    deviceManager.addAudioCallback (this);
    deviceOpen = true;
    return {};
}

void PreviewEngine::close()
{
    if (! deviceOpen) return;
    deviceManager.removeAudioCallback (this);
    deviceManager.closeAudioDevice();
    deviceOpen = false;
}

pb_player_def_t PreviewEngine::toDef (const PlayerSlot& s)
{
    pb_player_def_t d {};
    d.defined = s.defined();
    const auto utf = s.file.toUTF8();
    std::snprintf (d.file, PB_NAME, "%s", utf.getAddress());
    d.in = (uint32_t) s.in;
    d.out = (uint32_t) s.out;
    d.loop = s.loop;
    d.loop_in = (uint32_t) s.loopIn;
    d.loop_out = (uint32_t) s.loopOut;
    d.xfade_ms = (uint32_t) s.xfadeMs;
    d.gain = juce::Decibels::decibelsToGain (s.gainDb, -80.0f);
    d.speed = s.speed;
    d.fade_in_ms = (uint32_t) s.fadeInMs;
    d.fade_out_ms = (uint32_t) s.fadeOutMs;
    d.mode = (pb_mode_t) s.mode;
    d.synced = s.synced;
    d.group = s.group;
    return d;
}

PreviewEngine::Bird* PreviewEngine::bird (const juce::String& mac, bool create)
{
    const juce::ScopedLock sl (birdsLock);
    auto it = birds.find (mac);
    if (it != birds.end()) return it->second.get();
    if (! create) return nullptr;
    auto& b = birds[mac];
    b = std::make_shared<Bird>();
    return b.get();
}

std::vector<std::shared_ptr<PreviewEngine::Bird>> PreviewEngine::snapshot() const
{
    std::vector<std::shared_ptr<Bird>> v;
    const juce::ScopedLock sl (birdsLock);
    for (auto& [mac, b] : birds)
        v.push_back (b);
    return v;
}

void PreviewEngine::setPlayers (const juce::String& mac, const PlayerBank& bank)
{
    // même lecture que l'oiseau : le document mapa-players passe par score_json.c (séquences comprises)
    const auto json = PlayerDoc::toBirdJson (bank);
    std::vector<pb_player_def_t> defs (PB_PLAYERS);
    std::vector<pb_sequence_t> seqs (PB_PLAYERS);
    char err[160] = "";
    if (pb_players_parse (json.toRawUTF8(), json.getNumBytesAsUTF8(), defs.data(), seqs.data(), err, sizeof err) != 0)
    {
        juce::Logger::writeToLog ("Pré-écoute : lecteurs refusés : "_u8 + juce::String::fromUTF8 (err));
        return;
    }
    auto* b = bird (mac, true);
    for (int tries = 0; tries < 50 && ! pb_players_submit (&b->pb, defs.data(), seqs.data()); ++tries)
        juce::Thread::sleep (2); // les précédents s'appliquent au bloc suivant
}

void PreviewEngine::setScore (const juce::String& mac, const std::vector<pb_clip_t>& clips,
                              const std::vector<juce::int64>& holdsUs, int voicesReserved)
{
    auto* b = bird (mac, true);
    pb_score_t* s = nullptr;
    for (int tries = 0; tries < 50 && (s = pb_score_acquire (&b->pb)) == nullptr; ++tries)
        juce::Thread::sleep (2); // la partition précédente se met en place au bloc suivant
    if (s == nullptr) return;
    s->voices_reserved = juce::jlimit (0, PB_VOICES, voicesReserved);
    s->n_clips = juce::jmin ((int) clips.size(), s->cap);
    std::copy (clips.begin(), clips.begin() + s->n_clips, s->clips);
    s->n_holds = juce::jmin ((int) holdsUs.size(), PB_HOLDS_MAX);
    for (int k = 0; k < s->n_holds; ++k)
        s->holds_us[k] = holdsUs[(size_t) k];
    std::snprintf (s->sha, sizeof s->sha, "preview");
    pb_score_submit (&b->pb, s);
}

void PreviewEngine::setMatrix (const juce::String& mac, const float gains[PB_MATRIX])
{
    pb_cmd_t c {};
    c.kind = PB_CMD_MATRIX;
    for (int k = 0; k < PB_MATRIX; ++k) c.matrix[k] = gains[k];
    if (auto* b = bird (mac, false)) pb_post (&b->pb, &c);
}

void PreviewEngine::forget (const juce::String& mac)
{
    const juce::ScopedLock sl (birdsLock);
    birds.erase (mac);
}

juce::int64 PreviewEngine::nowUs() const { return frames.load() * 1000000 / PB_RATE; }

void PreviewEngine::trigger (const juce::String& mac, int slot, int action, float velocity)
{
    pb_cmd_t c {};
    c.kind = PB_CMD_TRIG;
    c.rev = ++trigRev;
    c.player = slot;
    c.action = action;
    c.gain = velocity;
    pb_post (&bird (mac, true)->pb, &c);
}

void PreviewEngine::transport (int st, juce::int64 posUs, int fadeMs)
{
    pb_cmd_t c {};
    c.kind = PB_CMD_TRANSPORT;
    c.rev = ++rev;
    c.state = st;
    c.t_master = 0; // horloge locale : maintenant
    c.pos_us = posUs;
    c.fade_ms = fadeMs;
    const juce::ScopedLock sl (birdsLock);
    for (auto& [mac, b] : birds)
        pb_post (&b->pb, &c);
    state = st;
}

juce::int64 PreviewEngine::positionUs() const
{
    const juce::ScopedLock sl (birdsLock);
    if (birds.empty()) return 0;
    pb_status_t st;
    pb_status (&birds.begin()->second->pb, &st);
    return st.piece_pos_us; // tous les oiseaux partagent l'horloge de la pré-écoute
}

int PreviewEngine::transportState() const { return state.load(); }

void PreviewEngine::setSolo (const juce::String& mac)
{
    const juce::ScopedLock sl (birdsLock);
    soloMac = mac;
}

juce::String PreviewEngine::solo() const
{
    const juce::ScopedLock sl (birdsLock);
    return soloMac;
}

// ---------------------------------------------------------------------------
// E/S : fichiers de la bibliothèque (déjà convertis à 48 kHz)
// ---------------------------------------------------------------------------
namespace
{
struct IoCtx
{
    FileSyncService* files;
    juce::AudioFormatManager* formats;
};

void* ioOpen (void* ctx, const char* name, uint32_t* framesOut, uint32_t* rate)
{
    auto* c = static_cast<IoCtx*> (ctx);
    for (const auto& item : c->files->library())
        if (item.name == juce::String::fromUTF8 (name))
        {
            auto f = std::make_unique<OpenFile>();
            f->reader.reset (c->formats->createReaderFor (item.file));
            if (f->reader == nullptr || f->reader->lengthInSamples <= 0)
                return nullptr;
            *framesOut = (uint32_t) juce::jmin<juce::int64> (f->reader->lengthInSamples, 0xffffffffLL);
            *rate = (uint32_t) f->reader->sampleRate;
            return f.release();
        }
    return nullptr;
}

int ioRead (void* h, uint32_t frame, int n, int16_t* dst)
{
    auto* f = static_cast<OpenFile*> (h);
    const auto len = f->reader->lengthInSamples;
    const int count = (int) juce::jlimit<juce::int64> (0, n, len - (juce::int64) frame);
    if (count <= 0) return 0;
    f->buf.setSize (2, count, false, false, true);
    f->reader->read (&f->buf, 0, count, frame, true, true); // mono : les deux canaux reçoivent le même signal
    const float* l = f->buf.getReadPointer (0);
    const float* r = f->buf.getReadPointer (f->reader->numChannels > 1 ? 1 : 0);
    for (int i = 0; i < count; ++i)
    {
        dst[2 * i] = (int16_t) juce::jlimit (-32768, 32767, (int) std::lrint (l[i] * 32767.0f));
        dst[2 * i + 1] = (int16_t) juce::jlimit (-32768, 32767, (int) std::lrint (r[i] * 32767.0f));
    }
    return count;
}

void ioClose (void* h) { delete static_cast<OpenFile*> (h); }
} // namespace

void PreviewEngine::run()
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    IoCtx ctx { &files, &formats };
    const pb_io_t io { &ctx, ioOpen, ioRead, ioClose };
    while (! threadShouldExit())
    {
        bool busy = false;
        for (auto& b : snapshot()) // lectures disque hors verrou
            busy |= pb_fill (&b->pb, &io);
        if (! busy)
            wait (2);
    }
}

void PreviewEngine::fillForTest()
{
    // un seul producteur par anneau : en test, le fil de remplissage s'arrête et le test remplit lui-même
    if (isThreadRunning())
        stopThread (2000);
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    IoCtx ctx { &files, &formats };
    const pb_io_t io { &ctx, ioOpen, ioRead, ioClose };
    for (auto& b : snapshot())
        while (pb_fill (&b->pb, &io)) {}
}

// ---------------------------------------------------------------------------
// Rendu
// ---------------------------------------------------------------------------
void PreviewEngine::render48k (float* interleaved, int n)
{
    std::fill (interleaved, interleaved + 2 * n, 0.0f);
    const auto t = nowUs();
    juce::String solo;
    {
        const juce::ScopedTryLock sl (birdsLock); // jamais d'attente dans le fil audio : liste du bloc précédent sinon
        if (sl.isLocked())
        {
            audioList.clear();
            for (auto& [mac, b] : birds)
                audioList.emplace_back (mac, b);
        }
        solo = soloMac;
    }
    if (mix.size() < (size_t) (2 * n)) mix.resize ((size_t) (2 * n));
    for (auto& [mac, b] : audioList)
    {
        std::fill (mix.begin(), mix.begin() + 2 * n, 0.0f);
        pb_render (&b->pb, mix.data(), n, t); // tous les oiseaux avancent, même ceux qu'on n'écoute pas
        if (solo.isNotEmpty() && solo != mac)
            continue;
        for (int i = 0; i < 2 * n; ++i)
            interleaved[i] += mix[(size_t) i];
    }
    frames += n;
    const float g = gain.load();
    float p = 0.0f;
    for (int i = 0; i < 2 * n; ++i)
    {
        interleaved[i] *= g;
        p = juce::jmax (p, std::abs (interleaved[i]));
    }
    if (p > peak.load()) peak.store (p);
}

void PreviewEngine::renderForTest (float* interleaved, int n) { render48k (interleaved, n); }

void PreviewEngine::audioDeviceAboutToStart (juce::AudioIODevice* d)
{
    deviceRate = d->getCurrentSampleRate() > 0 ? d->getCurrentSampleRate() : 48000.0;
    for (auto& r : resampler) r.reset();
    pendingL.clear();
    pendingR.clear();
    const int maxBlock = juce::jmax (512, d->getCurrentBufferSizeSamples()) * 2 + 256;
    pendingL.reserve ((size_t) maxBlock * 2);
    pendingR.reserve ((size_t) maxBlock * 2);
    block.resize ((size_t) maxBlock * 2);
    mix.resize ((size_t) maxBlock * 2);
}

void PreviewEngine::audioDeviceIOCallbackWithContext (const float* const*, int, float* const* out, int numOut, int numSamples,
                                                      const juce::AudioIODeviceCallbackContext&)
{
    if (numOut <= 0) return;
    if (juce::exactlyEqual (deviceRate, (double) PB_RATE))
    {
        if (block.size() < (size_t) (2 * numSamples)) block.resize ((size_t) (2 * numSamples));
        render48k (block.data(), numSamples);
        for (int i = 0; i < numSamples; ++i)
        {
            out[0][i] = block[(size_t) (2 * i)];
            if (numOut > 1) out[1][i] = block[(size_t) (2 * i + 1)];
        }
    }
    else
    {
        // file d'attente à 48 kHz : on rend par blocs de 240 trames ce qui manque, le reste attend le bloc suivant
        const double ratio = PB_RATE / deviceRate;
        const int need = (int) std::ceil (numSamples * ratio) + 8;
        while ((int) pendingL.size() < need)
        {
            constexpr int chunk = 240;
            if (block.size() < (size_t) (2 * chunk)) block.resize ((size_t) (2 * chunk));
            render48k (block.data(), chunk);
            for (int i = 0; i < chunk; ++i)
            {
                pendingL.push_back (block[(size_t) (2 * i)]);
                pendingR.push_back (block[(size_t) (2 * i + 1)]);
            }
        }
        const int used = resampler[0].process (ratio, pendingL.data(), out[0], numSamples);
        if (numOut > 1) resampler[1].process (ratio, pendingR.data(), out[1], numSamples);
        pendingL.erase (pendingL.begin(), pendingL.begin() + used);
        pendingR.erase (pendingR.begin(), pendingR.begin() + used);
    }
    for (int c = 2; c < numOut; ++c)
        juce::FloatVectorOperations::clear (out[c], numSamples);
}
