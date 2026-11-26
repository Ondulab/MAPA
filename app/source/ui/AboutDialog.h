#pragma once

#include "ui/MapaDialog.h"
#include "ui/OndulabLinks.h"
#include "MapaVersion.h"

/** Boîtes « À propos » et « Crédits et licences », même structure que celles de Sp3ctra. */
namespace AboutDialog
{
/** « 2026-11-14 12:20 » (MAPA_BUILD_DATE) → « 14/11/2026 ». */
inline juce::String buildDate()
{
    const juce::String d (MAPA_BUILD_DATE);
    return d.length() >= 10 ? d.substring (8, 10) + "/" + d.substring (5, 7) + "/" + d.substring (0, 4) : d;
}

inline void showCredits (juce::Component* parent)
{
    auto& d = MapaDialog::create (parent, "Crédits et licences"_u8,
        "MAPA Master est une œuvre combinée distribuée sous licence GNU GPL v3 ou ultérieure. Elle comprend ou lie :\n\n"
        "JUCE 9.0.1 (AGPL v3) et zlib (licence zlib, via JUCE)\n"
        "ESP-IDF 5.5.6 (Apache 2.0) pour le firmware des oiseaux\n"
        "Audio EQ Cookbook de Robert Bristow-Johnson : filtres et égaliseur\n"
        "Réverbération à réseau de délais d’après J. O. Smith, Physical Audio Signal Processing (implémentation MAPA)\n"
        "Interface et gestes MIDI repris de Sp3ctra (Ondulab, GPL v3)"_u8);
    d.addLink ("Notices complètes"_u8, OndulabLinks::kNoticesUrl);
    d.addLink ("Texte de la GNU GPL v3", OndulabLinks::kLicenseUrl);
    d.addButton ("Fermer", 0, true);
    d.show();
}

/** onUpdate : ouvre la boîte de mise à jour (MainComponent::showUpdateDialog). */
inline void show (juce::Component* parent, std::function<void()> onUpdate = {})
{
    auto& d = MapaDialog::create (parent, "MAPA Master",
        "Version " MAPA_VERSION_STRING " · "_u8 + buildDate() + "\n\n"
        "© 2026 Ondulab. Logiciel libre sous licence GNU GPL v3 ou ultérieure."_u8);
    d.addLink ("Site Ondulab", OndulabLinks::kWebsiteUrl);
    d.addLink ("Code source", OndulabLinks::kSourceUrl);
    d.addLink ("Signaler un problème"_u8, OndulabLinks::kIssuesUrl);
    d.addLink ("Contact", OndulabLinks::contactUrl());
    if (onUpdate) d.addAction ("Rechercher une mise à jour…"_u8, [onUpdate] (juce::Component*) { onUpdate(); });
    d.addAction ("Crédits et licences…"_u8, [] (juce::Component* host) { showCredits (host); });
    d.addButton ("Fermer", 0, true);
    d.show();
}
} // namespace AboutDialog
