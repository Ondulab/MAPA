#pragma once

#include <JuceHeader.h>
#include "MapaVersion.h"

/**
 * Liens Ondulab partagés par les boîtes À propos, Crédits et Aide, pour qu'ils ne divergent jamais.
 * Même rôle que OndulabLinks.h dans Sp3ctra_VST.
 */
namespace OndulabLinks
{
constexpr const char* kWebsiteUrl = "https://www.ondulab.com";
constexpr const char* kSourceUrl  = "https://github.com/Ondulab/MAPA";
constexpr const char* kIssuesUrl  = "https://github.com/Ondulab/MAPA/issues";
constexpr const char* kLicenseUrl = "https://www.gnu.org/licenses/gpl-3.0.html";
constexpr const char* kNoticesUrl = "https://github.com/Ondulab/MAPA/blob/master/THIRD-PARTY-NOTICES.md";
/** Page publique de téléchargement (installation, premier oiseau) ; repli de la mise à jour intégrée. */
constexpr const char* kDownloadsUrl = "https://www.ondulab.com/mapa.html";
constexpr const char* kReleasesUrl  = "https://github.com/Ondulab/MAPA/releases";

/** Courriel de contact ; la version dans le sujet identifie la build d'un coup d'œil. */
inline juce::String contactUrl()
{
    return juce::String ("mailto:contact@ondulab.com?subject=")
         + juce::URL::addEscapeChars ("MAPA Master v" MAPA_VERSION_STRING, true);
}
} // namespace OndulabLinks
