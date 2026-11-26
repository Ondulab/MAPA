#include "ui/HeaderBar.h"
#include "MapaVersion.h"
#include "core/MasterClock.h"
#include "core/Readiness.h"
using namespace MapaTheme;

namespace
{
int textWidth (const juce::Font& f, const juce::String& s) { return (int) std::ceil (juce::GlyphArrangement::getStringWidth (f, s)); }
/** Largeur d'un bouton dérivée de son texte, avec un minimum par rôle (plus de largeurs codées). */
int buttonWidth (const juce::Button& b, int minimum) { return juce::jmax (minimum, textWidth (juce::FontOptions (kFontButton), b.getButtonText()) + 2 * kHPad + 4); }
} // namespace

HeaderBar::HeaderBar (AppContext& c) : ctx (c)
{
    playButton.setColour (juce::TextButton::buttonColourId, kGreen.withAlpha (.18f));
    rewindButton.bind (ctx.midi, { MidiLearn::Target::Rewind, {} });
    playButton.bind (ctx.midi, { MidiLearn::Target::Play, {} });
    pauseButton.bind (ctx.midi, { MidiLearn::Target::Pause, {} });
    stopButton.bind (ctx.midi, { MidiLearn::Target::Stop, {} });
    rewindButton.onClick = [this] { if (onRewind) onRewind(); };
    playButton.onClick = [this] { if (onPlay) onPlay(); };
    pauseButton.onClick = [this] { if (onPause) onPause(); };
    stopButton.onClick = [this] { if (onStop) onStop(); };
    rewindButton.setTooltip ("Retour au début · Origine"_u8);
    playButton.setTooltip ("Lecture, ou GO après un point d'arrêt · Espace"_u8);
    pauseButton.setTooltip ("Pause, position gardée · Espace ; pause d'urgence · Échap"_u8);
    stopButton.setTooltip ("Arrêt et retour au début · ⇧Échap"_u8);
    readyButton.onClick = [this] { if (onReadiness) onReadiness (readyButton); };
    readyButton.setTooltip ("Prêt à jouer : réseau, fichiers, lecteurs, partition et effets de chaque oiseau ; mode Spectacle"_u8);
    sessionButton.onClick = [this] { if (onSessionMenu) onSessionMenu (sessionButton); };
    midiButton.onClick = [this] { if (onMidiMenu) onMidiMenu (midiButton); };
    helpButton.onClick = [this] { if (onHelpMenu) onHelpMenu (helpButton); };
    aboutButton.onClick = [this] { if (onAboutMenu) onAboutMenu (aboutButton); };
    for (auto* b : std::initializer_list<juce::Button*> { &rewindButton, &playButton, &pauseButton, &stopButton, &readyButton, &sessionButton, &midiButton, &helpButton, &aboutButton })
        addAndMakeVisible (b);
    setSessionName ({});
    startTimerHz (10);
}

void HeaderBar::setSessionName (const juce::String& name)
{
    sessionName = name;
    sessionButton.setButtonText ("Session · "_u8 + name);
    sessionButton.setTooltip (savedText.isNotEmpty() ? savedText : "Session « "_u8 + name + " »"_u8);
    resized();
}

void HeaderBar::setSessionSaved (juce::Time when)
{
    savedText = "Enregistrée à "_u8 + when.formatted ("%H:%M:%S");
    sessionButton.setTooltip (savedText);
}

void HeaderBar::setBanner (const juce::String& text, juce::Colour colour)
{
    if (banner == text && bannerColour == colour) return;
    banner = text;
    bannerColour = colour;
    repaint();
}

void HeaderBar::flashStop()
{
    stopFlashUntilMs = juce::Time::getMillisecondCounterHiRes() + 300;
    pauseButton.setColour (juce::TextButton::buttonColourId, kAmber.withAlpha (.6f));
}

void HeaderBar::setUpdatePending (bool pending)
{
    if (updatePending == pending) return;
    updatePending = pending;
    helpButton.setTooltip (pending ? "Mise à jour de MAPA Master disponible : menu Aide"_u8 : juce::String());
    repaint();
}

void HeaderBar::paintOverChildren (juce::Graphics& g)
{
    if (! updatePending) return;
    const auto b = helpButton.getBounds().toFloat();
    const auto dot = juce::Rectangle<float> (8.0f, 8.0f).withCentre ({ b.getRight() - 3.0f, b.getY() + 3.0f });
    g.setColour (kPanel);
    g.fillEllipse (dot.expanded (1.5f));
    g.setColour (kHandle);
    g.fillEllipse (dot);
}

void HeaderBar::timerCallback()
{
    const auto snap = ctx.nodes.snapshot();
    const double now = juce::Time::getMillisecondCounterHiRes();
    int online = 0;
    for (const auto& n : snap) if (n.isOnline (now, ctx.nodes.timeoutMs())) ++online;
    const double t = ctx.nodes.playheadSeconds();
    const int mins = (int) (t / 60);
    clockText = juce::String::formatted ("%02d:%06.3f", mins, t - mins * 60.0);

    juce::StringArray parts;
    if (snap.empty()) parts.add ("Aucun oiseau"_u8);
    else if (online == 0) parts.add ("Aucun oiseau en ligne sur "_u8 + juce::String ((int) snap.size()));
    else parts.add (juce::String (online) + (online > 1 ? " oiseaux en ligne sur " : " oiseau en ligne sur ") + juce::String ((int) snap.size()));
    const auto devices = ctx.midi.openDeviceNames();
    parts.add (devices.isEmpty() ? "MIDI : aucune entrée"_u8 : "MIDI : " + devices.joinIntoString (", "));
    const int next = ctx.cues.nextIndex();
    const auto& cues = ctx.cues.cues();
    if (next >= 0 && next < (int) cues.size()) parts.add ("Cue suivante : "_u8 + juce::String (next + 1) + ". " + cues[(size_t) next].name);
    else if (! cues.empty()) parts.add ("Fin des cues");

    statusHot = true;
    if (ctx.midi.learningTarget()) statusText = ctx.guidedLearnText.isNotEmpty() ? ctx.guidedLearnText : "MIDI learn : actionnez un contrôle (Échap pour annuler)"_u8;
    else if (ctx.midi.mapMode()) statusText = "Mode Map : cliquez un contrôle pour l’affecter (M pour quitter)"_u8;
    else { statusHot = false; statusText = parts.joinIntoString (" · "_u8); }

    const auto tr = ctx.nodes.transport();
    const int held = ctx.nodes.heldAt();
    const bool armed = tr.state == NodeManager::Transport::Play && MasterClock::nowUs() < tr.tMaster;
    {
        const auto [ok, total] = Readiness::count (ctx);
        const auto text = ctx.showMode ? "SPECTACLE · "_u8 + juce::String (ok) + "/" + juce::String (total)
                                       : "Prêt à jouer · "_u8 + juce::String (ok) + "/" + juce::String (total);
        if (readyButton.getButtonText() != text) { readyButton.setButtonText (text); resized(); }
        readyButton.setColour (juce::TextButton::buttonColourId, (total > 0 && ok == total ? kGreen : kRed).withAlpha (ctx.showMode ? .45f : .18f));
    }
    transportText = held >= 0 ? "attente GO · point "_u8 + juce::String (held + 1)
                  : armed ? "départ…"_u8
                  : tr.state == NodeManager::Transport::Pause ? "en pause"_u8 : juce::String();
    transportColour = held >= 0 ? kRed : armed ? kGreen : kAmber;
    playButton.setToggleState (tr.state == NodeManager::Transport::Play, juce::dontSendNotification);
    pauseButton.setToggleState (tr.state == NodeManager::Transport::Pause, juce::dontSendNotification);
    if (stopFlashUntilMs > 0 && now > stopFlashUntilMs) { stopFlashUntilMs = 0; pauseButton.removeColour (juce::TextButton::buttonColourId); }
    midiActive = ctx.midi.msSinceLastActivity() < 150;
    repaint();
}

void HeaderBar::paint (juce::Graphics& g)
{
    g.fillAll (kPanel);
    g.setColour (kBorder);
    g.drawHorizontalLine (getHeight() - 1, 0, (float) getWidth());

    // identité : MAPA avec le P en lime, version à côté
    juce::AttributedString logo;
    const juce::Font bold (juce::FontOptions (kFontTitle, juce::Font::bold));
    logo.append ("MA", bold, kText);
    logo.append ("P", bold, kHandle);
    logo.append ("A", bold, kText);
    logo.setJustification (juce::Justification::centredLeft);
    logo.draw (g, logoArea.toFloat());
    g.setColour (kTextMuted);
    g.setFont (juce::FontOptions (kFontSmall));
    g.drawText ("v" MAPA_VERSION_STRING, versionArea, juce::Justification::bottomLeft);

    // transport : horloge en vert pendant la lecture, ambre en pause ; état à côté
    const auto st = ctx.nodes.transport().state;
    g.setColour (st == NodeManager::Transport::Play ? kGreen : st == NodeManager::Transport::Pause ? kAmber : kText);
    g.setFont (monoFont (kFontClock));
    g.drawText (clockText, clockArea, juce::Justification::centredRight);
    if (transportText.isNotEmpty())
    {
        g.setColour (transportColour);
        g.setFont (juce::FontOptions (kFontSmall, juce::Font::bold));
        g.drawText (transportText, transportArea, juce::Justification::centredLeft, true);
    }

    // ligne d'état, ou bannière persistante
    if (banner.isNotEmpty())
    {
        g.setColour (bannerColour.withAlpha (.18f));
        g.fillRoundedRectangle (statusArea.toFloat(), kRadius);
        g.setColour (bannerColour);
        g.setFont (juce::FontOptions (kFontLabel, juce::Font::bold));
        g.drawText (banner, statusArea.reduced (kPad, 0), juce::Justification::centredLeft, true);
    }
    else
    {
        g.setColour (statusHot ? kMidi : kTextMuted);
        g.setFont (juce::FontOptions (kFontLabel));
        g.drawText (statusText, statusArea, juce::Justification::centredLeft, true);
    }
    g.setColour (midiActive ? kMidi : kMidi.withAlpha (.2f));
    g.fillEllipse (dotArea.toFloat());
}

void HeaderBar::resized()
{
    auto r = getLocalBounds();
    auto top = r.removeFromTop (kHeaderH - kStatusH);
    auto row = top.withSizeKeepingCentre (top.getWidth() - 2 * kHPad, kControlH);
    const juce::Font bold (juce::FontOptions (kFontTitle, juce::Font::bold));
    logoArea = row.removeFromLeft (textWidth (bold, "MAPA") + 6).expanded (0, 2);
    versionArea = row.removeFromLeft (textWidth (juce::FontOptions (kFontSmall), "v" MAPA_VERSION_STRING) + 4).withTrimmedBottom (3);
    row.removeFromLeft (2 * kHPad);
    for (auto* b : { &rewindButton, &playButton, &pauseButton, &stopButton })
    {
        b->setBounds (row.removeFromLeft (buttonWidth (*b, 38)));
        row.removeFromLeft (kGap);
    }
    aboutButton.setBounds (row.removeFromRight (buttonWidth (aboutButton, 0)));
    row.removeFromRight (kGap);
    helpButton.setBounds (row.removeFromRight (buttonWidth (helpButton, 54)));
    row.removeFromRight (kGap);
    midiButton.setBounds (row.removeFromRight (buttonWidth (midiButton, 54)));
    row.removeFromRight (kGap);
    sessionButton.setBounds (row.removeFromRight (juce::jmin (240, buttonWidth (sessionButton, 120))));
    row.removeFromRight (kGap);
    readyButton.setBounds (row.removeFromRight (buttonWidth (readyButton, 120)));
    row.removeFromRight (kGap);
    clockArea = row.removeFromLeft (juce::jmin (row.getWidth() / 2, textWidth (monoFont (kFontClock), "00:00.000") + 2 * kHPad));
    row.removeFromLeft (kGap);
    transportArea = row;

    auto status = r.withTrimmedBottom (2).reduced (kHPad, 0);
    dotArea = status.removeFromRight (12).withSizeKeepingCentre (9, 9);
    status.removeFromRight (kGap);
    statusArea = status;
}
