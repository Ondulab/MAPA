#include "spatial/SpatialRender.h"

#include "core/Text.h"

namespace SpatialRender
{
juce::String fileName (const juce::String& source, const juce::String& bird)
{
    auto clean = [] (juce::String s) { return juce::File::createLegalFileName (s.replaceCharacter (' ', '_')).substring (0, 36); };
    return "spat_" + clean (source) + "_" + clean (bird) + ".wav";
}

Result render (const SpatialSource& source, const juce::File& sourceFile, const std::vector<Speaker>& speakers,
               const juce::File& folder, std::function<bool (float)> progress)
{
    Result res;
    if (speakers.empty()) { res.error = "aucun oiseau sur le plan"_u8; return res; }
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader { formats.createReaderFor (sourceFile) };
    if (reader == nullptr) { res.error = "fichier de la source illisible"_u8; return res; }
    if (reader->sampleRate != 48000.0) { res.error = "fichier de la source pas à 48 kHz (l'importer dans la bibliothèque)"_u8; return res; }
    if (folder.createDirectory().failed()) { res.error = "dossier de rendu impossible à créer"_u8; return res; }

    struct Out
    {
        std::unique_ptr<juce::TemporaryFile> temp;
        std::unique_ptr<juce::AudioFormatWriter> writer;
        juce::File dst;
        juce::String mac;
    };
    std::vector<Out> outs;
    juce::WavAudioFormat wav;
    for (const auto& sp : speakers)
    {
        Out o;
        o.mac = sp.mac;
        o.dst = folder.getChildFile (fileName (source.name, sp.name));
        o.temp = std::make_unique<juce::TemporaryFile> (o.dst);
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (o.temp->getFile());
        o.writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions {}.withSampleRate (48000.0).withNumChannels (1).withBitsPerSample (24));
        if (o.writer == nullptr) { res.error = "écriture WAV impossible"_u8; return res; }
        outs.push_back (std::move (o));
    }
    std::vector<juce::Point<float>> pos;
    for (const auto& sp : speakers) pos.push_back (sp.position);

    const float master = juce::Decibels::decibelsToGain (source.gainDb, -80.0f);
    const juce::int64 total = reader->lengthInSamples;
    constexpr int block = 480; // 10 ms
    juce::AudioBuffer<float> in ((int) reader->numChannels, block), mono (1, block), out (1, block);
    auto gainsAt = [&] (juce::int64 frame) {
        return Dbap::gains (source.positionAt (frame * 1000000 / 48000), pos, source.rolloffDb, source.blurM);
    };
    auto g0 = gainsAt (0);
    for (juce::int64 at = 0; at < total; at += block)
    {
        const int n = (int) juce::jmin<juce::int64> (block, total - at);
        reader->read (&in, 0, n, at, true, true);
        mono.clear();
        for (int c = 0; c < (int) reader->numChannels; ++c)
            mono.addFrom (0, 0, in, c, 0, n, 1.0f / (float) reader->numChannels);
        const auto g1 = gainsAt (at + n);
        for (size_t s = 0; s < outs.size(); ++s)
        {
            out.copyFrom (0, 0, mono, 0, 0, n);
            out.applyGainRamp (0, n, g0[s] * master, g1[s] * master); // gain interpolé sur les 10 ms
            if (! outs[s].writer->writeFromAudioSampleBuffer (out, 0, n)) { res.error = "écriture interrompue"_u8; return res; }
        }
        g0 = g1;
        if (progress && ! progress ((float) at / (float) total)) { res.error = "annulé"_u8; return res; }
    }
    for (auto& o : outs)
    {
        o.writer.reset();
        if (! o.temp->overwriteTargetFileWithTemporary()) { res.error = "remplacement de « "_u8 + o.dst.getFileName() + " » impossible"; return res; }
        res.files.emplace_back (o.mac, o.dst);
    }
    res.frames = total;
    return res;
}
} // namespace SpatialRender
