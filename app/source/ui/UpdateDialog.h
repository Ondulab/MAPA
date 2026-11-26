#pragma once

#include "ui/MapaDialog.h"
#include "ui/OndulabLinks.h"
#include "update/AppUpdater.h"

/**
 * Boîte « Mise à jour » (MapaDialog) : vérifie à l'ouverture, puis Installer → progression → Redémarrer.
 * Fermer n'annule rien : AppUpdater garde l'état, la pastille de l'en-tête reste allumée. Une app qui ne peut
 * pas se remplacer (translocalisée, dossier en lecture seule) propose la page de téléchargement.
 * Le redémarrage est confié à l'appelant (MainComponent::restartForUpdate : refus pendant une lecture,
 * session enregistrée avant de relancer).
 */
namespace UpdateDialog
{
class Status : public juce::Component, private juce::ChangeListener, private juce::Timer
{
public:
    explicit Status (std::function<void()> restart) : onRestart (std::move (restart))
    {
        action.setColour (juce::TextButton::buttonColourId, MapaTheme::kHandle);
        action.setColour (juce::TextButton::textColourOffId, juce::Colours::black);
        action.onClick = [this] { act(); };
        addAndMakeVisible (action);
        auto* up = AppUpdater::getInstance();
        up->addChangeListener (this);
        const auto s = up->state();
        if (s == AppUpdater::State::idle || s == AppUpdater::State::upToDate || s == AppUpdater::State::failed)
            up->check(); // ouvrir la boîte = vérifier maintenant
        refresh();
        startTimerHz (10);
    }

    ~Status() override
    {
        if (auto* up = AppUpdater::getInstanceWithoutCreating()) up->removeChangeListener (this);
    }

    void paint (juce::Graphics& g) override
    {
        using namespace MapaTheme;
        auto* up = AppUpdater::getInstance();
        auto r = getLocalBounds();
        g.setFont (juce::FontOptions (kFontSmall));
        g.setColour (kTextMuted);
        g.drawText ("Version installée : "_u8 + up->currentVersion(), r.removeFromTop (16), juce::Justification::centredLeft);
        r.removeFromTop (kGap);
        g.setFont (juce::FontOptions (kFontLabel));
        g.setColour (up->state() == AppUpdater::State::failed ? kRed : kText);
        g.drawFittedText (statusText(), r.removeFromTop (36), juce::Justification::topLeft, 2);
        if (up->state() == AppUpdater::State::downloading)
        {
            const auto track = r.removeFromTop (8).toFloat();
            g.setColour (kSurface);
            g.fillRoundedRectangle (track, kRadius);
            if (const float p = up->progress(); p > 0)
            {
                g.setColour (kHandle);
                g.fillRoundedRectangle (track.withWidth (track.getWidth() * juce::jlimit (0.0f, 1.0f, p)), kRadius);
            }
        }
        g.setFont (juce::FontOptions (kFontSmall));
        g.setColour (kTextMuted);
        g.drawFittedText ("Après une mise à jour, macOS redemande l’autorisation « Réseau local » : acceptez-la, "
                          "sinon aucun oiseau n’apparaît. La mise à jour ne redémarre jamais pendant une lecture."_u8,
                          noteArea, juce::Justification::topLeft, 3);
    }

    void resized() override
    {
        auto r = getLocalBounds();
        auto row = r.removeFromBottom (MapaTheme::kControlH);
        const int w = juce::jmax (120, (int) std::ceil (juce::GlyphArrangement::getStringWidth (juce::FontOptions (MapaTheme::kFontButton), action.getButtonText())) + 32);
        action.setBounds (row.removeFromLeft (w));
        r.removeFromBottom (MapaTheme::kGap);
        noteArea = r.removeFromBottom (44);
    }

private:
    juce::String statusText() const
    {
        auto* up = AppUpdater::getInstance();
        switch (up->state())
        {
            case AppUpdater::State::idle:
            case AppUpdater::State::checking: return "Recherche d’une mise à jour…"_u8;
            case AppUpdater::State::upToDate: return "MAPA Master est à jour."_u8;
            case AppUpdater::State::updateAvailable:
                return "Nouvelle version disponible : "_u8 + up->latestVersion()
                       + (up->canSelfInstall() ? juce::String()
                                               : "\nCette copie ne peut pas se mettre à jour sur place (déplacez-la dans Applications) : utilisez la page de téléchargement."_u8);
            case AppUpdater::State::downloading: return "Téléchargement de la version "_u8 + up->latestVersion() + "…   "_u8 + up->progressText();
            case AppUpdater::State::installing: return "Installation…"_u8;
            case AppUpdater::State::readyToRestart: return "Version "_u8 + up->latestVersion() + " installée : redémarrez MAPA Master pour l’utiliser."_u8;
            case AppUpdater::State::failed: return up->errorMessage();
        }
        return {};
    }

    void act()
    {
        auto* up = AppUpdater::getInstance();
        switch (up->state())
        {
            case AppUpdater::State::updateAvailable:
                if (up->canSelfInstall()) up->downloadAndInstall();
                else juce::URL (OndulabLinks::kDownloadsUrl).launchInDefaultBrowser();
                break;
            case AppUpdater::State::readyToRestart: if (onRestart) onRestart(); break;
            case AppUpdater::State::idle:
            case AppUpdater::State::checking:
            case AppUpdater::State::upToDate:
            case AppUpdater::State::downloading:
            case AppUpdater::State::installing:
            case AppUpdater::State::failed: up->check(); break;
        }
    }

    void refresh()
    {
        auto* up = AppUpdater::getInstance();
        juce::String label = "Rechercher";
        bool enabled = true;
        switch (up->state())
        {
            case AppUpdater::State::idle:
            case AppUpdater::State::checking: label = "Recherche…"_u8; enabled = false; break;
            case AppUpdater::State::upToDate: label = "Vérifier à nouveau"_u8; break;
            case AppUpdater::State::updateAvailable: label = up->canSelfInstall() ? "Installer" : "Page de téléchargement…"_u8; break;
            case AppUpdater::State::downloading: label = "Téléchargement…"_u8; enabled = false; break;
            case AppUpdater::State::installing: label = "Installation…"_u8; enabled = false; break;
            case AppUpdater::State::readyToRestart: label = "Redémarrer"_u8; break;
            case AppUpdater::State::failed: label = "Réessayer"_u8; break;
        }
        action.setButtonText (label);
        action.setEnabled (enabled);
        resized();
        repaint();
    }

    void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh(); }
    void timerCallback() override
    {
        if (AppUpdater::getInstance()->state() == AppUpdater::State::downloading) repaint();
    }

    std::function<void()> onRestart;
    juce::TextButton action;
    juce::Rectangle<int> noteArea;
};

inline void show (juce::Component* parent, std::function<void()> restart)
{
    static juce::Component::SafePointer<MapaDialog> open;
    if (open != nullptr) { open->toFront (true); return; } // un seul affichage de l'unique état
    auto& d = MapaDialog::create (parent, "Mise à jour de MAPA Master"_u8);
    d.setWidth (500);
    d.addContent (std::make_unique<Status> (std::move (restart)), 16 + MapaTheme::kGap + 36 + 8 + MapaTheme::kGap + 44 + MapaTheme::kGap + MapaTheme::kControlH);
    d.addLink ("Notes de version et téléchargements"_u8, OndulabLinks::kReleasesUrl);
    d.addButton ("Fermer", 0, true);
    open = &d;
    d.show();
}
} // namespace UpdateDialog
