#include "ui/MixerView.h"
#include "core/Text.h"

#include "ui/MapaTheme.h"

using namespace MapaTheme;

namespace
{
constexpr int kStripW = 96;
}

MixerStrip::MixerStrip (AppContext& c, const juce::String& m) : mac (m), ctx (c)
{
    fader.setNormalisableRange (faderRange());
    fader.setDoubleClickReturnValue (true, 0.0);
    fader.onValueChange = [this] { ctx.nodes.setGainDb (mac, (float) fader.getValue(), AppContext::kGainRampMs); };
    fader.addMouseListener (this, false);
    addAndMakeVisible (fader);

    muteButton.setClickingTogglesState (true);
    soloButton.setClickingTogglesState (true);
    muteButton.setColour (juce::TextButton::buttonOnColourId, kRed);
    soloButton.setColour (juce::TextButton::buttonOnColourId, kAmber);
    muteButton.onClick = [this] { ctx.nodes.setMute (mac, muteButton.getToggleState()); };
    soloButton.onClick = [this] { ctx.nodes.setSolo (mac, soloButton.getToggleState()); };
    identButton.onClick = [this] { ctx.nodes.identify (mac, 3000); };
    identButton.setTooltip ("Identifier : LED + bip sur le nœud"_u8);
    for (auto* b : { &muteButton, &soloButton, &identButton })
        addAndMakeVisible (b);
}

MixerStrip::~MixerStrip() { fader.removeMouseListener (this); }

void MixerStrip::update (const NodeInfo& n, bool isOnline)
{
    info = n;
    online = isOnline;
    if (! fader.isMouseButtonDown())
        fader.setValue (n.gainDb, juce::dontSendNotification);
    muteButton.setToggleState (n.mute, juce::dontSendNotification);
    soloButton.setToggleState (n.solo, juce::dontSendNotification);
    midiDesc = ctx.midi.describe ({ MidiLearn::Target::NodeGain, mac });
    fader.setColour (juce::Slider::thumbColourId, online ? kHandle : kTextMuted);
    repaint();
}

void MixerStrip::paint (juce::Graphics& g)
{
    const bool sel = ctx.selectedMac == mac;
    const auto learning = ctx.midi.learningTarget();
    const bool learningThis = learning && learning->kind == MidiLearn::Target::NodeGain && learning->mac == mac;

    g.setColour (sel ? kPanel.brighter (0.06f) : kPanel);
    g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (2.0f), 4.0f);
    if (learningThis)
    {
        g.setColour (kMidi);
        g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (2.0f), 4.0f, 2.0f);
    }

    // titre coloré
    g.setColour (info.colour.withAlpha (online ? 1.0f : 0.35f));
    auto title = titleArea;
    g.fillRect (title.removeFromTop (3).withTrimmedLeft (4).withTrimmedRight (4));
    g.setColour (online ? kText : kTextMuted);
    g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
    g.drawFittedText (info.displayName(), title, juce::Justification::centred, 1);

    // vumètre (peak + rms)
    auto m = meterArea.toFloat();
    g.setColour (kSurface);
    g.fillRect (m);
    auto toY = [&] (float lin) {
        const float db = juce::Decibels::gainToDecibels (lin, -60.0f);
        return m.getBottom() - (float) faderRange().convertTo0to1 (juce::jlimit (-60.0, 6.0, (double) db)) * m.getHeight();
    };
    if (online)
    {
        g.setColour (info.colour.withAlpha (0.8f));
        g.fillRect (m.withTop (toY (info.rms)));
        g.setColour (info.peak > 0.98f ? kRed : kHandleHot.withAlpha (0.8f));
        g.fillRect (m.withTop (toY (info.peak)).withHeight (2.0f));
    }

    g.setFont (juce::FontOptions (11.0f));
    g.setColour (kText);
    g.drawText (formatDb ((float) fader.getValue()) + " dB", dbArea, juce::Justification::centred);

    g.setColour (midiDesc.isNotEmpty() || learningThis ? kMidi : kHint);
    g.setFont (juce::FontOptions (10.0f));
    auto s = statusArea;
    g.drawText (learningThis ? juce::String ("learn…"_u8) : (midiDesc.isNotEmpty() ? midiDesc : juce::String ("MIDI -")),
                s.removeFromTop (13), juce::Justification::centred);
    g.setColour (kTextMuted);
    g.drawText (online ? juce::String (info.rssi) + " dBm · "_u8 + juce::String (info.rttUs / 1000.0, 1) + " ms"
                       : juce::String ("hors ligne"),
                s.removeFromTop (13), juce::Justification::centred);
}

void MixerStrip::resized()
{
    auto r = getLocalBounds().reduced (6, 6);
    titleArea = r.removeFromTop (22);
    statusArea = r.removeFromBottom (28);
    auto buttons = r.removeFromBottom (24);
    const int bw = buttons.getWidth() / 3;
    muteButton.setBounds (buttons.removeFromLeft (bw).reduced (1));
    soloButton.setBounds (buttons.removeFromLeft (bw).reduced (1));
    identButton.setBounds (buttons.reduced (1));
    r.removeFromBottom (4);
    dbArea = r.removeFromBottom (16);
    meterArea = r.removeFromRight (10).reduced (0, 8);
    r.removeFromRight (4);
    fader.setBounds (r);
}

void MixerStrip::mouseDown (const juce::MouseEvent& e)
{
    ctx.selectedMac = mac;
    if (! e.mods.isPopupMenu())
        return;
    const MidiLearn::Target t { MidiLearn::Target::NodeGain, mac };
    juce::PopupMenu menu;
    menu.addItem (1, "MIDI learn");
    menu.addItem (2, "Effacer le MIDI", midiDesc.isNotEmpty());
    menu.addItem (3, "Annuler le learn", ctx.midi.learningTarget().has_value());
    menu.showMenuAsync (juce::PopupMenu::Options(), [this, t] (int r) {
        if (r == 1) ctx.midi.startLearn (t);
        if (r == 2) ctx.midi.clear (t);
        if (r == 3) ctx.midi.cancelLearn();
    });
}

// ---------------------------------------------------------------------------
MixerView::MixerView (AppContext& c) : ctx (c)
{
    viewport.setViewedComponent (&content, false);
    viewport.setScrollBarsShown (false, true);
    addAndMakeVisible (viewport);
    startTimerHz (20);
}

void MixerView::timerCallback()
{
    const auto snap = ctx.nodes.snapshot();
    bool same = snap.size() == strips.size();
    for (size_t i = 0; same && i < snap.size(); ++i)
        same = strips[i]->mac == snap[i].mac;
    if (! same)
    {
        strips.clear();
        for (auto& n : snap)
        {
            strips.push_back (std::make_unique<MixerStrip> (ctx, n.mac));
            content.addAndMakeVisible (*strips.back());
        }
        resized();
    }
    const double now = juce::Time::getMillisecondCounterHiRes();
    for (size_t i = 0; i < snap.size(); ++i)
        strips[i]->update (snap[i], snap[i].isOnline (now, ctx.nodes.timeoutMs()));
}

void MixerView::paint (juce::Graphics& g)
{
    g.fillAll (kBg);
    if (strips.empty())
    {
        g.setColour (kTextMuted);
        g.setFont (juce::FontOptions (14.0f));
        g.drawText (juce::CharPointer_UTF8 ("Aucun nœud : le mixer se remplit à la découverte."), getLocalBounds(),
                    juce::Justification::centred);
    }
}

void MixerView::resized()
{
    viewport.setBounds (getLocalBounds().reduced (8));
    const int h = viewport.getHeight() - viewport.getScrollBarThickness();
    content.setSize (juce::jmax (viewport.getWidth(), (int) strips.size() * kStripW), h);
    for (size_t i = 0; i < strips.size(); ++i)
        strips[i]->setBounds ((int) i * kStripW, 0, kStripW, h);
}
