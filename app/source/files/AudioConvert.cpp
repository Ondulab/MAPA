#include "files/AudioConvert.h"

#include "core/Text.h"

namespace AudioConvert
{
std::optional<Info> probe (juce::AudioFormatManager& formats, const juce::File& file)
{
    std::unique_ptr<juce::AudioFormatReader> r { formats.createReaderFor (file) };
    if (r == nullptr || r->sampleRate <= 0 || r->numChannels == 0)
        return std::nullopt;
    Info i;
    i.sampleRate = r->sampleRate;
    i.channels = (int) r->numChannels;
    i.bits = (int) r->bitsPerSample;
    i.frames = r->lengthInSamples;
    i.wavPcm = file.hasFileExtension ("wav") && ! r->usesFloatingPointData;
    return i;
}

bool birdReady (const Info& i, const juce::File& file)
{
    return file.hasFileExtension ("wav") && i.wavPcm && (i.bits == 16 || i.bits == 24) && i.sampleRate == 48000.0
        && i.channels >= 1 && i.channels <= 2;
}

juce::File libraryFolder()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
        .getChildFile ("Application Support/MAPA/Bibliotheque");
}

juce::String convert (juce::AudioFormatManager& formats, const juce::File& src, const juce::File& dst)
{
    std::unique_ptr<juce::AudioFormatReader> reader { formats.createReaderFor (src) };
    if (reader == nullptr)
        return "fichier audio illisible"_u8;
    const int channels = juce::jlimit (1, 2, (int) reader->numChannels);
    const double ratio = reader->sampleRate / 48000.0; // échantillons source par échantillon de sortie
    if (dst.getParentDirectory().createDirectory().failed())
        return "dossier de la bibliothèque impossible à créer"_u8;
    juce::TemporaryFile temp (dst);
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (temp.getFile());
    if (! static_cast<juce::FileOutputStream*> (stream.get())->openedOk())
        return "écriture impossible"_u8;
    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions {}
                                                   .withSampleRate (48000.0)
                                                   .withNumChannels (channels)
                                                   .withBitsPerSample (24));
    if (writer == nullptr)
        return "écriture WAV impossible"_u8;

    constexpr int chunk = 32768, margin = 64;
    juce::AudioBuffer<float> in (channels, chunk * 3), out (channels, (int) (chunk * 3 / ratio) + 64);
    const juce::int64 length = reader->lengthInSamples;
    juce::int64 readPos = 0;
    int have = 0; // échantillons source en attente dans `in`
    auto refill = [&] (int wanted) {
        while (have < wanted)
        {
            const int n = (int) juce::jmin<juce::int64> (chunk, length - readPos);
            if (n > 0)
            {
                juce::AudioBuffer<float> tmp ((int) reader->numChannels, n);
                reader->read (&tmp, 0, n, readPos, true, true);
                for (int c = 0; c < channels; ++c)
                    in.copyFrom (c, have, tmp, c, 0, n);
                readPos += n;
                have += n;
            }
            else
            {
                for (int c = 0; c < channels; ++c) // après la fin : des zéros pour vider l'interpolateur
                    in.clear (c, have, chunk);
                have += chunk;
            }
        }
    };

    if (ratio == 1.0) // même fréquence : copie (format, bits ou canaux différents)
    {
        while (readPos < length)
        {
            have = 0;
            const int n = (int) juce::jmin<juce::int64> (chunk, length - readPos);
            refill (n);
            if (! writer->writeFromAudioSampleBuffer (in, 0, n))
                return "écriture interrompue"_u8;
        }
    }
    else
    {
        // durée exacte, sans la latence de l'interpolateur (le son reste calé au début : le montage en dépend)
        const int latency = (int) std::ceil (juce::WindowedSincInterpolator::getBaseLatency() / ratio);
        const juce::int64 expected = (juce::int64) std::llround ((double) length / ratio);
        std::vector<juce::WindowedSincInterpolator> interp ((size_t) channels);
        juce::int64 produced = 0, written = 0;
        while (written < expected)
        {
            refill (chunk + margin);
            const int nOut = (int) ((double) (have - margin) / ratio);
            int used = 0;
            for (int c = 0; c < channels; ++c)
                used = interp[(size_t) c].process (ratio, in.getReadPointer (c), out.getWritePointer (c), nOut);
            const int skip = (int) juce::jlimit<juce::int64> (0, nOut, latency - produced);
            const int n = (int) juce::jmin<juce::int64> (nOut - skip, expected - written);
            produced += nOut;
            if (n > 0)
            {
                if (! writer->writeFromAudioSampleBuffer (out, skip, n))
                    return "écriture interrompue"_u8;
                written += n;
            }
            for (int c = 0; c < channels; ++c)
                std::memmove (in.getWritePointer (c), in.getReadPointer (c) + used, sizeof (float) * (size_t) (have - used));
            have -= used;
        }
    }
    writer.reset();
    if (! temp.overwriteTargetFileWithTemporary())
        return "remplacement du fichier impossible"_u8;
    return {};
}
} // namespace AudioConvert
