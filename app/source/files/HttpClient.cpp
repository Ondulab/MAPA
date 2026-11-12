#include "files/HttpClient.h"

#include "core/Text.h"

namespace HttpClient
{
namespace
{
/** Lit jusqu'à ce que `buf` contienne `needed` octets (ou fin / délai). */
bool readMore (juce::StreamingSocket& s, juce::MemoryOutputStream& buf, int timeoutMs)
{
    if (s.waitUntilReady (true, timeoutMs) != 1)
        return false;
    char tmp[8192];
    const int n = s.read (tmp, sizeof tmp, false);
    if (n <= 0)
        return false;
    buf.write (tmp, (size_t) n);
    return true;
}

int findHeaderEnd (const juce::MemoryOutputStream& buf)
{
    const auto* d = static_cast<const char*> (buf.getData());
    const int len = (int) buf.getDataSize();
    for (int i = 0; i + 3 < len; ++i)
        if (d[i] == '\r' && d[i + 1] == '\n' && d[i + 2] == '\r' && d[i + 3] == '\n')
            return i + 4;
    return -1;
}

/** Décode un corps chunked complet ; retourne false s'il manque des données. */
bool decodeChunked (const char* d, int len, juce::MemoryOutputStream& out)
{
    int p = 0;
    for (;;)
    {
        int eol = p;
        while (eol + 1 < len && ! (d[eol] == '\r' && d[eol + 1] == '\n'))
            ++eol;
        if (eol + 1 >= len)
            return false;
        const int size = juce::String (d + p, (size_t) (eol - p)).upToFirstOccurrenceOf (";", false, false)
                             .trim().getHexValue32();
        p = eol + 2;
        if (size == 0)
            return true;
        if (p + size + 2 > len)
            return false;
        out.write (d + p, (size_t) size);
        p += size + 2;
    }
}
} // namespace

Response request (const juce::String& host, int port, const juce::String& method, const juce::String& path,
                  juce::InputStream* body, juce::int64 bodyLength, Progress progress, int timeoutMs)
{
    Response r;
    juce::StreamingSocket s;
    if (! s.connect (host, port, timeoutMs))
    {
        r.error = "connexion impossible à "_u8 + host;
        return r;
    }

    juce::String head;
    head << method << " " << path << " HTTP/1.1\r\n"
         << "Host: " << host << "\r\n"
         << "User-Agent: MAPA-Master\r\n"
         << "Connection: close\r\n";
    if (body != nullptr)
        head << "Content-Type: application/octet-stream\r\nContent-Length: " << juce::String (bodyLength) << "\r\n";
    head << "\r\n";
    if (s.write (head.toRawUTF8(), (int) head.getNumBytesAsUTF8()) < 0)
    {
        r.error = "envoi de l'en-tête impossible"_u8;
        return r;
    }

    if (body != nullptr)
    {
        juce::HeapBlock<char> chunk (32768);
        juce::int64 sent = 0;
        while (sent < bodyLength)
        {
            const int n = body->read (chunk.get(), (int) juce::jmin<juce::int64> (32768, bodyLength - sent));
            if (n <= 0)
            {
                r.error = "lecture du fichier local interrompue";
                return r;
            }
            if (s.waitUntilReady (false, 20000) != 1 || s.write (chunk.get(), n) != n)
            {
                r.error = "envoi interrompu (" + juce::String (sent) + " octets envoyés)"_u8;
                return r;
            }
            sent += n;
            if (progress && ! progress (sent))
            {
                r.error = "annulé"_u8;
                return r;
            }
        }
    }

    // réponse : en-têtes puis corps (Content-Length, chunked, ou jusqu'à fermeture)
    juce::MemoryOutputStream buf;
    const int replyTimeout = body != nullptr ? 60000 : timeoutMs; // le nœud finit d'écrire la SD
    int headerEnd = -1;
    while ((headerEnd = findHeaderEnd (buf)) < 0)
        if (! readMore (s, buf, replyTimeout))
        {
            r.error = "pas de réponse du nœud"_u8;
            return r;
        }

    const juce::String headers (static_cast<const char*> (buf.getData()), (size_t) headerEnd);
    r.status = headers.fromFirstOccurrenceOf (" ", false, false).getIntValue();
    const auto lower = headers.toLowerCase();
    const bool chunked = lower.contains ("transfer-encoding: chunked");
    const int contentLength = lower.contains ("content-length:")
                                  ? lower.fromFirstOccurrenceOf ("content-length:", false, false).getIntValue()
                                  : -1;

    for (;;)
    {
        const auto* d = static_cast<const char*> (buf.getData()) + headerEnd;
        const int avail = (int) buf.getDataSize() - headerEnd;
        if (chunked)
        {
            juce::MemoryOutputStream decoded;
            if (decodeChunked (d, avail, decoded))
            {
                r.body = decoded.toString();
                break;
            }
        }
        else if (contentLength >= 0 && avail >= contentLength)
        {
            r.body = juce::String::fromUTF8 (d, contentLength);
            break;
        }
        if (! readMore (s, buf, timeoutMs))
        {
            if (! chunked && contentLength < 0) // fin de connexion = fin du corps
                r.body = juce::String::fromUTF8 (d, avail);
            else
                r.error = "réponse tronquée"_u8;
            break;
        }
    }
    return r;
}
} // namespace HttpClient
