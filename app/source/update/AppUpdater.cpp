#include "update/AppUpdater.h"
#include "update/UpdateLogic.h"
#include "core/Text.h"
#include "MapaVersion.h"

#include <unistd.h> // getpid

JUCE_IMPLEMENT_SINGLETON (AppUpdater)

namespace
{
juce::String fetchText (const juce::String& url)
{
    auto stream = juce::URL (url).createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                                         .withConnectionTimeoutMs (10000)
                                                         .withNumRedirectsToFollow (5)
                                                         .withExtraHeaders (UpdateLogic::kApiHeaders));
    return stream != nullptr ? stream->readEntireStreamAsString() : juce::String();
}

juce::String megabytes (juce::int64 b) { return juce::String ((double) b / (1024.0 * 1024.0), 1).replaceCharacter ('.', ','); }
} // namespace

AppUpdater::AppUpdater() : juce::Thread ("MAPA Update"), current (MAPA_VERSION_STRING) {}

AppUpdater::~AppUpdater()
{
    signalThreadShouldExit();
    stopThread (10000);
    clearSingletonInstance();
}

void AppUpdater::startupCheck (int delayMs)
{
    if (startupCheckDone.exchange (true)) return;
    juce::Timer::callAfterDelay (delayMs, [] {
        if (auto* u = AppUpdater::getInstanceWithoutCreating()) u->check();
    });
}

void AppUpdater::check()
{
    const auto s = state();
    if (s == State::downloading || s == State::installing || s == State::readyToRestart) return;
    startOp (Op::check);
}

void AppUpdater::downloadAndInstall()
{
    if (state() != State::updateAvailable || ! canSelfInstall()) return;
    startOp (Op::download);
}

juce::File AppUpdater::targetApp() const
{
    const juce::ScopedLock sl (lock);
    return testTarget != juce::File() ? testTarget : juce::File::getSpecialLocation (juce::File::currentApplicationFile);
}

juce::File AppUpdater::workDir() const
{
    const juce::ScopedLock sl (lock);
    return testWorkDir != juce::File() ? testWorkDir : juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("MAPAUpdate");
}

bool AppUpdater::canSelfInstall() const { return UpdateLogic::canSelfInstall (targetApp()); }

void AppUpdater::setForTesting (const juce::String& version, const juce::File& target, const juce::File& dir)
{
    const juce::ScopedLock sl (lock);
    current = version;
    testTarget = target;
    testWorkDir = dir;
    state_.store (State::idle);
}

bool AppUpdater::launchRelauncher()
{
    if (state() != State::readyToRestart) return false;
    const auto app = targetApp();
    const auto dir = workDir();
    dir.createDirectory();
    // Le nouveau bundle est déjà en place : un shell détaché attend la fin de ce processus puis rouvre l'app.
    // ChildProcess ne tue pas le processus fils à sa destruction.
    auto script = dir.getChildFile ("relaunch.sh");
    script.replaceWithText ("#!/bin/sh\n"
                            "while /bin/kill -0 " + juce::String ((int) getpid()) + " 2>/dev/null; do /bin/sleep 0.2; done\n"
                            "/bin/sleep 0.5\n"
                            "/usr/bin/open \"" + app.getFullPathName() + "\"\n");
    juce::ChildProcess relauncher;
    if (! relauncher.start (juce::StringArray { "/bin/sh", script.getFullPathName() }, 0))
    {
        fail ("Impossible de lancer le script de redémarrage. Relancez MAPA Master à la main."_u8);
        return false;
    }
    return true;
}

juce::String AppUpdater::latestVersion() const { const juce::ScopedLock sl (lock); return latest; }
juce::String AppUpdater::errorMessage() const { const juce::ScopedLock sl (lock); return error; }

juce::String AppUpdater::progressText() const
{
    const auto done = bytesDone.load(), total = bytesTotal.load();
    if (total > 0) return megabytes (done) + " / " + megabytes (total) + " Mo";
    return done > 0 ? megabytes (done) + " Mo" : juce::String();
}

void AppUpdater::startOp (Op op)
{
    if (isThreadRunning()) return; // une opération à la fois
    pendingOp.store (op);
    startThread();
}

void AppUpdater::run()
{
    switch (pendingOp.exchange (Op::none))
    {
        case Op::check: runCheck(); break;
        case Op::download: runDownloadAndInstall(); break;
        case Op::none: break;
    }
}

void AppUpdater::setState (State s)
{
    state_.store (s);
    sendChangeMessage();
}

void AppUpdater::fail (const juce::String& why)
{
    { const juce::ScopedLock sl (lock); error = why; }
    setState (State::failed);
}

void AppUpdater::runCheck()
{
    setState (State::checking);
    const auto body = fetchText (UpdateLogic::apiUrl());
    if (body.isEmpty()) { fail ("GitHub injoignable : vérifiez la connexion à Internet."_u8); return; }
    const auto release = UpdateLogic::pickRelease (juce::JSON::parse (body));
    if (! release.found()) { fail ("Aucune version publiée pour l’instant."_u8); return; }

    const auto manifest = juce::JSON::parse (fetchText (release.manifestUrl));
    const auto version = manifest.getProperty ("version", {}).toString();
    const auto zipName = manifest.getProperty ("standalone", {}).toString();
    int parsed[3];
    if (! UpdateLogic::parseVersion (version, parsed) || zipName.isEmpty()) { fail ("Manifeste de mise à jour illisible."_u8); return; }
    const auto url = UpdateLogic::assetUrl (release.assets, zipName);
    if (url.isEmpty()) { fail ("Paquet de mise à jour absent de la release "_u8 + release.tag + "."); return; }

    juce::String installed;
    { const juce::ScopedLock sl (lock); installed = current; latest = version; zipUrl = url; }
    setState (UpdateLogic::isNewer (version, installed) ? State::updateAvailable : State::upToDate);
}

void AppUpdater::runDownloadAndInstall()
{
    progress_.store (-1.0f);
    bytesDone.store (0);
    bytesTotal.store (0);
    setState (State::downloading);
    auto dir = workDir();
    dir.deleteRecursively();
    if (! dir.createDirectory()) { fail ("Dossier temporaire impossible à créer."_u8); return; }
    const auto zip = dir.getChildFile ("MAPA-update.zip");
    juce::String err;
    if (! download (zip, err)) { fail (err); return; }
    setState (State::installing);
    if (! UpdateLogic::installBundle (zip, targetApp(), dir, err)) { fail (err); return; }
    zip.deleteFile();
    setState (State::readyToRestart);
}

bool AppUpdater::download (const juce::File& zip, juce::String& err)
{
    juce::String url;
    { const juce::ScopedLock sl (lock); url = zipUrl; }
    auto stream = juce::URL (url).createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                                         .withConnectionTimeoutMs (15000)
                                                         .withNumRedirectsToFollow (5)
                                                         .withExtraHeaders (UpdateLogic::kDownloadHeaders));
    if (stream == nullptr) { err = "Téléchargement impossible : vérifiez la connexion à Internet."_u8; return false; }
    const auto total = stream->getTotalLength();
    bytesTotal.store (total > 0 ? total : 0);
    juce::FileOutputStream out (zip);
    if (! out.openedOk()) { err = "Impossible d’écrire le fichier de mise à jour."_u8; return false; }
    juce::HeapBlock<char> buffer (1 << 18);
    juce::int64 done = 0;
    while (! stream->isExhausted())
    {
        if (threadShouldExit()) { err = "Mise à jour annulée."_u8; return false; }
        const auto n = stream->read (buffer, 1 << 18);
        if (n < 0) { err = "Téléchargement interrompu."_u8; return false; }
        if (n == 0) break;
        if (! out.write (buffer, (size_t) n)) { err = "Disque plein ou fichier inaccessible."_u8; return false; }
        done += n;
        bytesDone.store (done);
        if (total > 0) progress_.store ((float) done / (float) total);
        sendChangeMessage();
    }
    out.flush();
    if (done == 0 || (total > 0 && done != total)) { err = "Téléchargement incomplet."_u8; return false; }
    return true;
}
