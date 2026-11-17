#include "ui/HeaderBar.h"
#include "MapaVersion.h"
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
    playButton.bind (ctx.midi, { MidiLearn::Target::Play, {} });
    stopButton.bind (ctx.midi, { MidiLearn::Target::Stop, {} });
    playButton.onClick = [this] { if (onPlay) onPlay(); };
    stopButton.onClick = [this] { if (onStop) onStop(); };
    playButton.setTooltip ("PLAY · Espace"_u8);
    stopButton.setTooltip ("STOP · Échap"_u8);
    sessionButton.onClick = [this] { if (onSessionMenu) onSessionMenu (sessionButton); };
    midiButton.onClick = [this] { if (onMidiMenu) onMidiMenu (midiButton); };
    helpButton.onClick = [this] { if (onHelpMenu) onHelpMenu (helpButton); };
    aboutButton.onClick = [this] { if (onAboutMenu) onAboutMenu (aboutButton); };
    for (auto* b : std::initializer_list<juce::Button*> { &playButton, &stopButton, &sessionButton, &midiButton, &helpButton, &aboutButton })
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
    stopButton.setColour (juce::TextButton::buttonColourId, kRed.withAlpha (.6f));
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

    playButton.setToggleState (ctx.nodes.isPlaying(), juce::dontSendNotification);
    if (stopFlashUntilMs > 0 && now > stopFlashUntilMs) { stopFlashUntilMs = 0; stopButton.removeColour (juce::TextButton::buttonColourId); }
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

    // transport : horloge en vert pendant la lecture
    g.setColour (ctx.nodes.isPlaying() ? kGreen : kText);
    g.setFont (monoFont (kFontClock));
    g.drawText (clockText, clockArea, juce::Justification::centred);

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
    playButton.setBounds (row.removeFromLeft (buttonWidth (playButton, 72)));
    row.removeFromLeft (kGap);
    stopButton.setBounds (row.removeFromLeft (buttonWidth (stopButton, 72)));
    aboutButton.setBounds (row.removeFromRight (buttonWidth (aboutButton, 0)));
    row.removeFromRight (kGap);
    helpButton.setBounds (row.removeFromRight (buttonWidth (helpButton, 54)));
    row.removeFromRight (kGap);
    midiButton.setBounds (row.removeFromRight (buttonWidth (midiButton, 54)));
    row.removeFromRight (kGap);
    sessionButton.setBounds (row.removeFromRight (juce::jmin (240, buttonWidth (sessionButton, 120))));
    row.removeFromRight (kGap);
    clockArea = row;

    auto status = r.withTrimmedBottom (2).reduced (kHPad, 0);
    dotArea = status.removeFromRight (12).withSizeKeepingCentre (9, 9);
    status.removeFromRight (kGap);
    statusArea = status;
}
