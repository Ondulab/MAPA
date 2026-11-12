#include "ui/HeaderBar.h"
#include "core/Text.h"

#include "MapaVersion.h"
#include "ui/MapaTheme.h"

using namespace MapaTheme;

HeaderBar::HeaderBar (AppContext& c) : ctx (c)
{
    playButton.setColour (juce::TextButton::buttonColourId, kGreen.withAlpha (0.18f));
    playButton.onClick = [this] { if (onPlay) onPlay(); };
    stopButton.onClick = [this] { if (onStop) onStop(); };
    playButton.setTooltip ("Lecture synchronisée de tous les nœuds en ligne (barre d'espace)"_u8);
    stopButton.setTooltip ("Arrêt avec fondu (Échap)"_u8);
    addAndMakeVisible (playButton);
    addAndMakeVisible (stopButton);

    masterFader.setNormalisableRange (faderRange());
    masterFader.setValue (ctx.nodes.getMasterDb(), juce::dontSendNotification);
    masterFader.setDoubleClickReturnValue (true, 0.0);
    masterFader.onValueChange = [this] { ctx.nodes.setMasterDb ((float) masterFader.getValue()); };
    masterFader.setTooltip ("Gain maître — clic droit : MIDI learn"_u8);
    masterFader.addMouseListener (this, false);
    addAndMakeVisible (masterFader);
    masterLabel.setJustificationType (juce::Justification::centredLeft);
    masterLabel.setFont (juce::FontOptions (12.0f));
    addAndMakeVisible (masterLabel);

    startTimerHz (20);
}

HeaderBar::~HeaderBar() { masterFader.removeMouseListener (this); }

void HeaderBar::timerCallback()
{
    const auto snap = ctx.nodes.snapshot();
    const double now = juce::Time::getMillisecondCounterHiRes();
    int online = 0, maxRtt = 0;
    for (auto& n : snap)
        if (n.isOnline (now, ctx.nodes.timeoutMs()))
        {
            ++online;
            maxRtt = juce::jmax (maxRtt, n.rttUs);
        }

    const bool playing = ctx.nodes.isPlaying();
    const double t = ctx.nodes.playheadSeconds();
    const int mins = (int) (t / 60.0);
    clockText = juce::String::formatted ("%02d:%06.3f", mins, t - mins * 60.0);
    netText = juce::String (online) + "/" + juce::String ((int) snap.size()) + juce::String (" nœuds"_u8)
              + (online > 0 ? "  ·  RTT max "_u8 + juce::String (maxRtt / 1000.0, 1) + " ms" : juce::String())
              + (ctx.nodes.isListening() ? "" : "  ·  RÉSEAU HS"_u8);
    const auto devs = ctx.midi.openDeviceNames();
    midiText = devs.isEmpty() ? "MIDI : aucun" : "MIDI : " + devs.joinIntoString (", ");
    if (auto l = ctx.midi.learningTarget())
        midiText = "MIDI LEARN : bougez un contrôle…"_u8;
    midiActive = ctx.midi.msSinceLastActivity() < 150.0;
    {
        const int cur = ctx.cues.currentIndex(), total = (int) ctx.cues.cues().size();
        cueText = total == 0 ? juce::String()
                             : "Cue " + juce::String (cur + 1) + "/" + juce::String (total)
                                   + (cur >= 0 ? "  " + ctx.cues.cues()[(size_t) cur].name : juce::String());
    }

    playButton.setToggleState (playing, juce::dontSendNotification);
    if (! masterFader.isMouseButtonDown())
        masterFader.setValue (ctx.nodes.getMasterDb(), juce::dontSendNotification);
    const auto midiDesc = ctx.midi.describe ({ MidiLearn::Target::MasterGain, {} });
    masterLabel.setText ("MAÎTRE "_u8 + formatDb ((float) masterFader.getValue()) + " dB"
                             + (midiDesc.isNotEmpty() ? "  [" + midiDesc + "]" : ""),
                         juce::dontSendNotification);
    repaint (textArea);
}

void HeaderBar::paint (juce::Graphics& g)
{
    g.fillAll (kPanel);
    g.setColour (kBorder);
    g.drawHorizontalLine (getHeight() - 1, 0.0f, (float) getWidth());

    // logo « MAPA » (le P en lime, comme la doc)
    auto r = getLocalBounds().reduced (14, 0);
    g.setFont (juce::FontOptions (26.0f, juce::Font::bold));
    float x = (float) r.getX();
    const char* letters[] = { "M", "A", "P", "A" };
    for (int i = 0; i < 4; ++i)
    {
        g.setColour (i == 2 ? kHandle : juce::Colour (0xffeeeeee));
        g.drawText (letters[i], juce::Rectangle<float> (x, 0.0f, 22.0f, (float) getHeight()),
                    juce::Justification::centred);
        x += 20.0f;
    }
    g.setColour (kTextMuted);
    g.setFont (juce::FontOptions (11.0f));
    g.drawText ("Master v" MAPA_VERSION_STRING, juce::Rectangle<float> (x + 6.0f, 0.0f, 120.0f, (float) getHeight()),
                juce::Justification::centredLeft);

    // zone texte : mode, horloge, réseau, MIDI
    auto t = textArea;
    g.setFont (juce::FontOptions (12.0f));
    g.setColour (kCyan);
    g.drawText (juce::CharPointer_UTF8 ("\xe2\x91\xa0 Lecture SD"), t.removeFromLeft (100), juce::Justification::centredLeft);
    g.setColour (ctx.nodes.isPlaying() ? kGreen : kText);
    g.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 18.0f, juce::Font::plain));
    g.drawText (clockText, t.removeFromLeft (120), juce::Justification::centredLeft);
    g.setFont (juce::FontOptions (12.0f));
    g.setColour (ctx.nodes.isListening() ? kText : kRed);
    g.drawText (netText, t.removeFromLeft (220), juce::Justification::centredLeft);
    if (cueText.isNotEmpty())
    {
        g.setColour (kGreen);
        g.drawText (cueText, t.removeFromLeft (190), juce::Justification::centredLeft, true);
    }

    auto led = t.removeFromLeft (16).withSizeKeepingCentre (8, 8).toFloat();
    g.setColour (midiActive ? kMidi : kMidi.withAlpha (0.2f));
    g.fillEllipse (led);
    g.setColour (ctx.midi.learningTarget() ? kMidi : kTextMuted);
    g.drawText (midiText, t, juce::Justification::centredLeft, true);
}

void HeaderBar::resized()
{
    auto r = getLocalBounds().reduced (10, 8);
    r.removeFromLeft (200); // logo
    playButton.setBounds (r.removeFromLeft (92));
    r.removeFromLeft (6);
    stopButton.setBounds (r.removeFromLeft (92));
    r.removeFromLeft (16);

    auto right = r.removeFromRight (300);
    masterLabel.setBounds (right.removeFromTop (right.getHeight() / 2));
    masterFader.setBounds (right);
    textArea = r;
}

void HeaderBar::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu() && (e.eventComponent == &masterFader || e.eventComponent == this))
        showMasterMidiMenu();
}

void HeaderBar::showMasterMidiMenu()
{
    const MidiLearn::Target target { MidiLearn::Target::MasterGain, {} };
    juce::PopupMenu m;
    m.addItem (1, "MIDI learn (fader maître)"_u8);
    m.addItem (2, "MIDI learn : PLAY");
    m.addItem (3, "MIDI learn : STOP");
    m.addItem (4, "Effacer le MIDI du fader maître"_u8, ctx.midi.describe (target).isNotEmpty());
    m.showMenuAsync (juce::PopupMenu::Options(), [this, target] (int r) {
        if (r == 1) ctx.midi.startLearn (target);
        if (r == 2) ctx.midi.startLearn ({ MidiLearn::Target::Play, {} });
        if (r == 3) ctx.midi.startLearn ({ MidiLearn::Target::Stop, {} });
        if (r == 4) ctx.midi.clear (target);
    });
}
