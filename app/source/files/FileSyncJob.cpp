#include "files/FileSyncJob.h"
#include "files/HttpClient.h"
#include "core/Text.h"

namespace FileSyncJob
{
namespace
{
class CheckedInput : public juce::FileInputStream
{
public:
    CheckedInput (const juce::File& file, const Progress& p) : FileInputStream (file), progress (p) {}
    int read (void* dest, int bytes) override
    {
        if (progress && ! progress ("Vérification locale…"_u8, 0, getTotalLength()))
        { cancelled = true; return 0; }
        const int count = FileInputStream::read (dest, bytes);
        totalRead += count;
        return count;
    }
    bool cancelled = false;
    juce::int64 totalRead = 0;
    const Progress& progress;
};

juce::String error (const HttpClient::Response& response)
{
    return response.error.isNotEmpty() ? response.error
                                      : "HTTP " + juce::String (response.status) + " : " + response.body.substring (0, 180);
}

bool matches (const juce::var& v, const juce::String& name, juce::int64 size, const juce::String& hash)
{
    return v.isObject() && v.getProperty ("name", {}).toString() == name
        && (juce::int64) v.getProperty ("size", -1) == size && v.getProperty ("sha256", {}).toString() == hash;
}
}

Result run (const juce::String& host, int port, const juce::File& file,
            const juce::String& name, Progress progress)
{
    Result result;
    auto fail = [&] (const juce::String& message) { result.error = message; return result; };
    juce::String phase = "Vérification locale…"_u8;
    auto update = [&] (juce::int64 sent) { return ! progress || progress (phase, sent, result.size); };
    if (! update (0)) return fail ("annulé"_u8);
    const auto modified = file.getLastModificationTime();
    result.size = file.getSize();
    CheckedInput in (file, progress);
    if (! in.openedOk()) return fail ("lecture locale impossible");
    const auto hash = juce::SHA256 (in).toHexString();
    if (in.cancelled) return fail ("annulé"_u8);
    auto unchanged = [&] { return file.existsAsFile() && file.getSize() == result.size
                             && file.getLastModificationTime() == modified; };
    if (in.totalRead != result.size || in.getStatus().failed() || ! unchanged())
        return fail ("fichier local modifié ou illisible pendant la vérification"_u8);

    phase = "Vérification sur la SD…"_u8;
    // Capability check prevents treating an old firmware's missing endpoint as a missing file.
    auto response = HttpClient::request (host, port, "GET", "/files", nullptr, 0, update);
    if (! response.ok()) return fail (error (response));
    if (juce::JSON::parse (response.body).getProperty ("checksum", {}).toString() != "sha256")
        return fail ("mettre le firmware à jour (0.2.3 minimum) pour vérifier les fichiers"_u8);
    const auto escaped = juce::URL::addEscapeChars (name, false);
    response = HttpClient::request (host, port, "GET", "/checksum/" + escaped, nullptr, 0, update, 300000);
    if (response.ok())
    {
        const auto remote = juce::JSON::parse (response.body);
        const auto remoteHash = remote.getProperty ("sha256", {}).toString();
        if (remote.getProperty ("name", {}).toString() != name || remoteHash.length() != 64
            || ! remoteHash.containsOnly ("0123456789abcdef") || (juce::int64) remote.getProperty ("size", -1) < 0)
            return fail ("réponse de vérification invalide"_u8);
        if (matches (remote, name, result.size, hash))
        {
            if (! unchanged()) return fail ("fichier local modifié pendant la vérification"_u8);
            result.ok = true;
            return result;
        }
    }
    else if (response.status != 404 || response.error.isNotEmpty()) return fail (error (response));

    if (! unchanged() || ! in.setPosition (0)) return fail ("fichier local modifié ou illisible"_u8);
    phase = "Envoi…"_u8;
    // Use the base reader: progress now describes sending, not hashing.
    juce::FileInputStream upload (file);
    if (! upload.openedOk()) return fail ("lecture locale impossible");
    response = HttpClient::request (host, port, "PUT", "/files/" + escaped, &upload, result.size,
        [&] (juce::int64 sent) {
            if (sent == result.size) phase = "Vérification après écriture…"_u8;
            return update (sent);
        }, 300000, hash);
    if (! response.ok()) return fail (error (response));
    const auto received = juce::JSON::parse (response.body);
    if (! (bool) received.getProperty ("ok", false) || ! matches (received, name, result.size, hash))
        return fail ("contenu reçu non confirmé ; relancer la synchronisation"_u8);
    if (! unchanged()) return fail ("fichier local modifié pendant l'envoi ; relancer la synchronisation"_u8);
    result.ok = result.uploaded = true;
    return result;
}
}
