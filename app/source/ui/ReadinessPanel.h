#pragma once

#include <JuceHeader.h>

#include "core/AppContext.h"
#include "core/Readiness.h"
#include "ui/MapaTheme.h"

/**
 * Panneau Prêt à jouer (plan 0.3, E16, E17), ouvert depuis l'en-tête : une
 * ligne par oiseau, une colonne par condition (vert, orange, rouge), le
 * bouton « Préparer les absents » et le mode Spectacle, qui verrouille
 * l'édition des lecteurs et du montage pendant la représentation.
 */
class ReadinessPanel : public juce::Component, private juce::Timer
{
public:
    explicit ReadinessPanel (AppContext& c) : ctx (c)
    {
        prepare.setButtonText ("Préparer les absents"_u8);
        prepare.setTooltip ("Envoie aux oiseaux au repos les fichiers qui leur manquent"_u8);
        prepare.onClick = [this] { ctx.files.syncAll(); };
        show.setButtonText ("Mode Spectacle"_u8);
        show.setClickingTogglesState (true);
        show.setToggleState (ctx.showMode, juce::dontSendNotification);
        show.setColour (juce::TextButton::buttonOnColourId, MapaTheme::kRed);
        show.setTooltip ("Verrouille l’édition des lecteurs et du montage ; le transport, les pads et les cues restent actifs"_u8);
        show.onClick = [this] { ctx.showMode = show.getToggleState(); ctx.nodes.log (ctx.showMode ? "Mode Spectacle : édition verrouillée"_u8 : "Mode Spectacle quitté"_u8); };
        addAndMakeVisible (prepare);
        addAndMakeVisible (show);
        refresh();
        startTimerHz (2);
    }

    void refresh()
    {
        birds = Readiness::compute (ctx);
        setSize (860, 96 + juce::jmax (1, (int) birds.size()) * kRow);
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        using namespace MapaTheme;
        g.fillAll (kPanel);
        int ok = 0;
        for (const auto& b : birds) ok += b.ready() ? 1 : 0;
        g.setFont (juce::FontOptions (kFontWindowTitle, juce::Font::bold));
        g.setColour (birds.empty() ? kTextMuted : ok == (int) birds.size() ? kGreen : kRed);
        g.drawText (birds.empty() ? "Aucun oiseau"_u8 : juce::String (ok) + " / " + juce::String ((int) birds.size()) + (ok > 1 ? " prêts" : " prêt"),
                    kPad, kPad, 300, 30, juce::Justification::centredLeft);
        static const char* heads[] = { "Oiseau", "Carte", "Réseau", "Firmware", "Fichiers", "Lecteurs · partition", "Effets", "Synchro" };
        static const int widths[] = { 150, 90, 90, 80, 130, 130, 100, 80 };
        int x = kPad, y = 50;
        g.setFont (monoFont (kFontSmall));
        g.setColour (kHint);
        for (int k = 0; k < 8; ++k) { g.drawText (juce::String::fromUTF8 (heads[k]).toUpperCase(), x, y, widths[k], 18, juce::Justification::centredLeft); x += widths[k]; }
        y += 22;
        for (const auto& b : birds)
        {
            x = kPad;
            g.setColour (kBorder);
            g.drawHorizontalLine (y - 2, (float) kPad, (float) getWidth() - kPad);
            g.setColour (b.colour);
            g.fillEllipse ((float) x, (float) y + 7, 9, 9);
            g.setColour (b.ready() ? kText : kRed);
            g.setFont (juce::FontOptions (kFontLabel, juce::Font::bold));
            g.drawText (b.name, x + 14, y, widths[0] - 14, kRow - 4, juce::Justification::centredLeft, true);
            x += widths[0];
            const Readiness::Check* checks[] = { &b.card, &b.network, &b.firmware, &b.files, &b.docs, &b.effects, &b.sync };
            g.setFont (juce::FontOptions (kFontSmall));
            for (int k = 0; k < 7; ++k)
            {
                const auto lv = checks[k]->level;
                g.setColour (lv == Readiness::Level::Ok ? kGreen : lv == Readiness::Level::Warn ? kAmber : kRed);
                g.drawText (checks[k]->text, x, y, widths[k + 1] - 6, kRow - 4, juce::Justification::centredLeft, true);
                x += widths[k + 1];
            }
            y += kRow;
        }
    }

    void resized() override
    {
        auto top = getLocalBounds().reduced (MapaTheme::kPad).removeFromTop (30);
        show.setBounds (top.removeFromRight (140));
        top.removeFromRight (MapaTheme::kGap);
        prepare.setBounds (top.removeFromRight (170));
    }

private:
    void timerCallback() override { refresh(); }
    static constexpr int kRow = 26;
    AppContext& ctx;
    std::vector<Readiness::Bird> birds;
    juce::TextButton prepare, show;
};
