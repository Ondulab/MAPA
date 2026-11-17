#include "audio/PitchRender.h"

#include "core/Text.h"

#if MAPA_HAS_RUBBERBAND
 #include <rubberband/RubberBandStretcher.h>
#endif

namespace PitchRender
{
bool available()
{
#if MAPA_HAS_RUBBERBAND
    return true;
#else
    return false;
#endif
}

juce::String derivedName (const juce::String& name, double tempo, double semitones)
{
    auto num = [] (double v, int decimals) { return juce::String (v, decimals); }; // point : la virgule n'est pas admise dans un nom
    return juce::File::createLegalFileName (name.upToLastOccurrenceOf (".", false, false) + "_t" + num (tempo, 2) + "_p"
                                            + (semitones >= 0 ? "+" : "") + num (semitones, 1) + ".wav");
}

juce::String render (const juce::File& src, const juce::File& dst, double tempo, double semitones,
                     std::function<bool (float)> progress)
{
#if MAPA_HAS_RUBBERBAND
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader { formats.createReaderFor (src) };
    if (reader == nullptr)
        return "fichier audio illisible"_u8;
    if (reader->sampleRate != 48000.0)
        return "le fichier doit être à 48 kHz (il l'est après import dans la bibliothèque)"_u8;
    tempo = juce::jlimit (0.25, 4.0, tempo);
    semitones = juce::jlimit (-24.0, 24.0, semitones);
    const int channels = juce::jlimit (1, 2, (int) reader->numChannels);
    using RB = RubberBand::RubberBandStretcher;
    RB rb (48000, (size_t) channels, RB::OptionProcessOffline | RB::OptionEngineFiner | RB::OptionPitchHighConsistency);
    rb.setTimeRatio (1.0 / tempo);
    rb.setPitchScale (std::pow (2.0, semitones / 12.0));
    rb.setExpectedInputDuration ((size_t) reader->lengthInSamples);

    const juce::int64 total = reader->lengthInSamples;
    constexpr int chunk = 16384;
    juce::AudioBuffer<float> in ((int) reader->numChannels, chunk);
    // 1er passage : étude (obligatoire en hors ligne)
    for (juce::int64 pos = 0; pos < total; pos += chunk)
    {
        const int n = (int) juce::jmin<juce::int64> (chunk, total - pos);
        reader->read (&in, 0, n, pos, true, true);
        rb.study (in.getArrayOfReadPointers(), (size_t) n, pos + n >= total);
        if (progress && ! progress (0.3f * (float) pos / (float) total)) return "annulé"_u8;
    }
    if (dst.getParentDirectory().createDirectory().failed())
        return "dossier de la bibliothèque impossible à créer"_u8;
    juce::TemporaryFile temp (dst);
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (temp.getFile());
    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions {}.withSampleRate (48000.0).withNumChannels (channels).withBitsPerSample (24));
    if (writer == nullptr)
        return "écriture WAV impossible"_u8;
    juce::AudioBuffer<float> out (channels, chunk * 4);
    auto drain = [&] {
        while (rb.available() > 0)
        {
            const int n = juce::jmin (rb.available(), out.getNumSamples());
            rb.retrieve (out.getArrayOfWritePointers(), (size_t) n);
            if (! writer->writeFromAudioSampleBuffer (out, 0, n)) return false;
        }
        return true;
    };
    // 2e passage : traitement
    for (juce::int64 pos = 0; pos < total; pos += chunk)
    {
        const int n = (int) juce::jmin<juce::int64> (chunk, total - pos);
        reader->read (&in, 0, n, pos, true, true);
        rb.process (in.getArrayOfReadPointers(), (size_t) n, pos + n >= total);
        if (! drain()) return "écriture interrompue"_u8;
        if (progress && ! progress (0.3f + 0.7f * (float) pos / (float) total)) return "annulé"_u8;
    }
    if (! drain()) return "écriture interrompue"_u8; // dernières trames (available() vaut -1 à la fin)
    writer.reset();
    if (! temp.overwriteTargetFileWithTemporary())
        return "remplacement du fichier impossible"_u8;
    return {};
#else
    juce::ignoreUnused (src, dst, tempo, semitones, progress);
    return "MAPA a été compilé sans Rubber Band (brew install rubberband)"_u8;
#endif
}
} // namespace PitchRender
