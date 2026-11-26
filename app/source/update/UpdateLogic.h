#pragma once
#include <JuceHeader.h>
#include "core/Text.h"

#include <cstdio>

/**
 * Mise à jour de MAPA Master : la partie sans état, testable hors de l'app (MapaInteractionProbe, testUpdater).
 *
 * Le CI (.github/workflows/macos.yml) publie à chaque build vert de la branche de publication, dans la release
 * GitHub « vX.Y.0-beta.1 » du dépôt Ondulab/MAPA : le zip MAPA-X.Y.0-beta-macOS-arm64.zip (MAPA Master.app,
 * LICENSE, THIRD-PARTY-NOTICES.md) puis, en dernier, latest-macos.json = {"version":"x.y.z","standalone":"<zip>"}.
 * Le tag et le zip ne portent que x.y : seule la version du manifeste dit si la build est plus récente.
 * Même convention que Sp3ctra (AppUpdater de Sp3ctra_VST).
 */
namespace UpdateLogic
{
constexpr const char* kDefaultApiUrl = "https://api.github.com/repos/Ondulab/MAPA/releases?per_page=20";
constexpr const char* kManifestName = "latest-macos.json";
constexpr const char* kBundleName = "MAPA Master.app";
/** GitHub refuse les requêtes sans User-Agent ; Accept fige le format de l'API. */
constexpr const char* kApiHeaders = "User-Agent: MAPA-Updater\r\nAccept: application/vnd.github+json";
constexpr const char* kDownloadHeaders = "User-Agent: MAPA-Updater";

/** Surcharge pour les tests : MAPA_UPDATE_API_URL=http://127.0.0.1:8765/releases.json (faux manifeste servi en local). */
inline juce::String apiUrl()
{
    const auto env = juce::SystemStats::getEnvironmentVariable ("MAPA_UPDATE_API_URL", {});
    return env.isNotEmpty() ? env : juce::String (kDefaultApiUrl);
}

/** « 1.2.3 » → {1, 2, 3} ; refuse tout autre format (« 1.2 », « 1.2.3-beta », « v1.2.3 »). */
inline bool parseVersion (const juce::String& s, int out[3])
{
    const auto t = juce::StringArray::fromTokens (s.trim(), ".", {});
    if (t.size() != 3) return false;
    for (int i = 0; i < 3; ++i)
    {
        if (t[i].isEmpty() || t[i].length() > 6 || ! t[i].containsOnly ("0123456789")) return false;
        out[i] = t[i].getIntValue();
    }
    return true;
}

/** Vrai si candidate est strictement plus récente que current ; faux si l'une des deux est illisible. */
inline bool isNewer (const juce::String& candidate, const juce::String& current)
{
    int a[3], b[3];
    if (! parseVersion (candidate, a) || ! parseVersion (current, b)) return false;
    for (int i = 0; i < 3; ++i)
        if (a[i] != b[i]) return a[i] > b[i];
    return false;
}

/** Version x.y.z en tête d'une chaîne de firmware (« 0.3.1 · Nov 26 », « mapa_node 0.3.1 ») ; vide sinon. */
inline juce::String leadingVersion (const juce::String& s)
{
    for (const auto& token : juce::StringArray::fromTokens (s, " ", {}))
    {
        int v[3];
        if (parseVersion (token, v)) return token;
    }
    return {};
}

/** Release la plus récente (tag vX.Y le plus haut) qui publie le manifeste. */
struct Release
{
    juce::String tag, manifestUrl;
    juce::var assets;
    bool found() const { return manifestUrl.isNotEmpty(); }
};

inline Release pickRelease (const juce::var& releases)
{
    Release best;
    int bestMaj = -1, bestMin = -1;
    if (! releases.isArray()) return best;
    for (const auto& r : *releases.getArray())
    {
        if ((bool) r.getProperty ("draft", false)) continue;
        const auto tag = r.getProperty ("tag_name", {}).toString(); // « v0.3.0-beta.1 »
        int maj = 0, min = 0;
        if (std::sscanf (tag.toRawUTF8(), "v%d.%d", &maj, &min) != 2) continue;
        if (maj < bestMaj || (maj == bestMaj && min <= bestMin)) continue;
        const auto assets = r.getProperty ("assets", {});
        if (! assets.isArray()) continue;
        for (const auto& a : *assets.getArray())
            if (a.getProperty ("name", {}).toString() == kManifestName)
            {
                bestMaj = maj;
                bestMin = min;
                best = { tag, a.getProperty ("browser_download_url", {}).toString(), assets };
                break;
            }
    }
    return best;
}

inline juce::String assetUrl (const juce::var& assets, const juce::String& name)
{
    if (assets.isArray())
        for (const auto& a : *assets.getArray())
            if (a.getProperty ("name", {}).toString() == name) return a.getProperty ("browser_download_url", {}).toString();
    return {};
}

/** Vrai si l'app peut se remplacer sur place : bundle .app inscriptible, pas translocalisé par Gatekeeper. */
inline bool canSelfInstall (const juce::File& app)
{
    if (! app.getFileName().endsWith (".app")) return false;
    // Gatekeeper lance une app téléchargée non déplacée depuis un volume aléatoire en lecture seule.
    if (app.getFullPathName().contains ("/AppTranslocation/")) return false;
    return app.getParentDirectory().hasWriteAccess();
}

inline bool run (const juce::StringArray& args, int timeoutMs)
{
    juce::ChildProcess p;
    return p.start (args, 0) && p.waitForProcessToFinish (timeoutMs) && p.getExitCode() == 0;
}

/**
 * Remplace target (le .app installé, éventuellement en cours d'exécution) par le bundle contenu dans zip.
 * ditto -x -k (seul extracteur qui garde les bits d'exécution et les liens du bundle, miroir du zip du CI),
 * ancien bundle mis de côté dans workDir (renommage sur le même volume ; le processus garde ses fichiers ouverts),
 * nouveau bundle mis à sa place, retour en arrière si l'échange échoue, quarantaine retirée.
 * workDir doit être sur le même volume que target (sinon moveFileTo copie et l'échange n'est plus atomique).
 */
inline bool installBundle (const juce::File& zip, const juce::File& target, const juce::File& workDir, juce::String& error)
{
    if (! canSelfInstall (target)) { error = "Cet emplacement ne peut pas être mis à jour sur place."_u8; return false; }
    auto extracted = workDir.getChildFile ("extracted");
    extracted.deleteRecursively();
    if (! extracted.createDirectory()) { error = "Dossier temporaire impossible à créer."_u8; return false; }
    if (! run ({ "/usr/bin/ditto", "-x", "-k", zip.getFullPathName(), extracted.getFullPathName() }, 180000))
    {
        error = "Impossible de décompresser la mise à jour."_u8;
        return false;
    }
    juce::File fresh;
    for (const auto& e : juce::RangedDirectoryIterator (extracted, true, "*.app", juce::File::findDirectories))
        if (e.getFile().getFileName() == kBundleName) { fresh = e.getFile(); break; }
    if (fresh == juce::File() || ! fresh.getChildFile ("Contents/Info.plist").existsAsFile())
    {
        error = juce::String (kBundleName) + " absent du paquet de mise à jour."_u8;
        return false;
    }
    const auto previous = workDir.getChildFile ("MAPA Master (précédente).app"_u8);
    previous.deleteRecursively();
    if (! target.moveFileTo (previous)) { error = "Impossible de mettre de côté l’app actuelle."_u8; return false; }
    if (! fresh.moveFileTo (target))
    {
        previous.moveFileTo (target); // retour en arrière
        error = "Impossible d’installer la nouvelle app ; l’app actuelle est conservée."_u8;
        return false;
    }
    // Téléchargé par l'app elle-même (pas par un navigateur) : pas de quarantaine en principe ; on la retire quand même.
    run ({ "/usr/bin/xattr", "-dr", "com.apple.quarantine", target.getFullPathName() }, 30000);
    extracted.deleteRecursively();
    return true;
}
} // namespace UpdateLogic
