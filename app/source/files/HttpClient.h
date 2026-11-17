#pragma once

#include <JuceHeader.h>

#include <functional>

/**
 * Client HTTP/1.1 minimal sur socket TCP, pour parler aux nœuds (port 80).
 * Volontairement sans juce::URL : sur macOS, celui-ci passe par NSURLSession,
 * soumis à l'App Transport Security (HTTP en clair bloqué).
 * Gère Content-Length et Transfer-Encoding: chunked (esp_http_server).
 */
namespace HttpClient
{
struct Response
{
    int status = 0;          // 0 = échec réseau
    juce::String body;
    juce::String error;
    bool ok() const { return status >= 200 && status < 300 && error.isEmpty(); }
};

/** progress(octetsEnvoyés) : retourner false annule l'envoi. */
using Progress = std::function<bool (juce::int64)>;

Response request (const juce::String& host, int port, const juce::String& method, const juce::String& path,
                  juce::InputStream* body = nullptr, juce::int64 bodyLength = 0, Progress progress = {},
                  int timeoutMs = 4000, const juce::String& sha256 = {});

inline Response get (const juce::String& host, const juce::String& path, int timeoutMs = 3000)
{
    return request (host, 80, "GET", path, nullptr, 0, {}, timeoutMs);
}
} // namespace HttpClient
