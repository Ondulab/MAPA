#include "ui/MixerView.h"
#include "core/Text.h"

#include "ui/MapaTheme.h"
#include "nodes/FxSummary.h"
#include "midi/MidiScope.h"
#include "ui/NodeMenu.h"
#include "ui/EmptyState.h"
#include "mapa_protocol.h"

using namespace MapaTheme;

MixerStrip::MixerStrip (AppContext& c, const juce::String& m) : mac (m), ctx (c)
{
    fader.setNormalisableRange (faderRange());
    fader.setDoubleClickReturnValue (true, 0.0);
    fader.setSliderSnapsToMousePosition (false); // glisser relatif : un clic ne fait jamais sauter le niveau
    fader.setScrollWheelEnabled (true);
    fader.onValueChange = [this] { ctx.nodes.setGainDb (mac, (float) fader.getValue(), AppContext::kGainRampMs); };
    fader.setTooltip ("Gain · double-clic : 0 dB · clic droit : MIDI"_u8);
    fader.bind (ctx.midi, { MidiLearn::Target::NodeGain, mac });
    addAndMakeVisible (fader);

    muteButton.setClickingTogglesState (true);
    soloButton.setClickingTogglesState (true);
    muteButton.bind (ctx.midi, { MidiLearn::Target::NodeMute, mac });
    soloButton.bind (ctx.midi, { MidiLearn::Target::NodeSolo, mac });
    muteButton.setColour (juce::TextButton::buttonOnColourId, kRed);
    soloButton.setColour (juce::TextButton::buttonOnColourId, kAmber);
    muteButton.onClick = [this] { ctx.nodes.setMute (mac, muteButton.getToggleState()); };
    soloButton.onClick = [this] { ctx.nodes.setSolo (mac, soloButton.getToggleState()); };
    for (auto* b : { &muteButton, &soloButton }) addAndMakeVisible (b);

    for (int i = 0; i < FxSummary::kColumns; ++i)
    {
        auto& b = fxButtons[(size_t) i];
        b.setButtonText (FxSummary::columnTag (i));
        b.bind (ctx.midi, { MidiLearn::Target::FxToggle, mac, FxSummary::columnToggle[i] });
        b.onClick = [this, i] { toggleModule (i); };
        addAndMakeVisible (b);
    }
    addMouseListener (&selectOnTouch, true);
}

MixerStrip::~MixerStrip() { removeMouseListener (&selectOnTouch); }

void MixerStrip::toggleModule (int column)
{
    auto c = info.fx;
    const int id = FxSummary::columnToggle[column];
    const bool wantOn = ! FxSummary::columnOn (c, column);
    if (wantOn && ! MidiScope::toggleAllowed (info, online, id)) return;
    FxParameters::set (c, id, wantOn ? 1 : 0, info.lastHpfHz, info.lastLpfHz);
    c.modules = MAPA_FX_ALL;
    ctx.nodes.setFx (mac, c);
}

void MixerStrip::update (const NodeInfo& n, bool isOnline)
{
    info = n;
    online = isOnline;
    const auto name = n.displayName();
    fader.setScopeName (name); muteButton.setScopeName (name); soloButton.setScopeName (name);
    for (auto& b : fxButtons) b.setScopeName (name);
    if (! fader.isMouseButtonDown())
        fader.setValue (n.gainDb, juce::dontSendNotification);
    muteButton.setToggleState (n.mute, juce::dontSendNotification);
    soloButton.setToggleState (n.solo, juce::dontSendNotification);
    midiDesc = ctx.midi.describe ({ MidiLearn::Target::NodeGain, mac });
    fader.setColour (juce::Slider::thumbColourId, online ? kHandle : kTextMuted);
    const double now = juce::Time::getMillisecondCounterHiRes();
    clipping = online && n.clipping (now);
    fader.setTooltip (clipping ? "Saturation (crête "_u8 + formatDb (juce::Decibels::gainToDecibels (n.clipPeak))
                                     + " dB au-dessus du maximum) : baisser ce gain et monter plutôt le niveau de sortie (clic droit → Sortie audio)"_u8
                               : "Gain · double-clic : 0 dB · clic droit : MIDI"_u8);
    fxState = FxStatus::of (n, now, ctx.nodes.timeoutMs());
    reductionDb = fxState.kind == FxStatus::Confirmed ? fxState.reductionDb : 0.0f;
    reductionPeakDb = reductionPeak.update (reductionDb, now);
    // pastilles : lime = actif et entendu, liseré lime estompé = actif mais chaîne contournée, gris = OFF
    const bool live = online && n.fxProtocol == MAPA_FX_PROTOCOL_VERSION;
    for (int i = 0; i < FxSummary::kColumns; ++i)
    {
        auto& b = fxButtons[(size_t) i];
        const bool on = FxSummary::columnOn (n.fx, i), heard = on && n.fx.enabled;
        const bool available = FxSummary::moduleAvailable (n, online, FxSummary::columnModule[i]);
        b.setEnabled (available);
        b.setColour (juce::TextButton::buttonColourId, heard ? kHandle.withAlpha (live ? .30f : .15f) : kPanel);
        b.setColour (juce::TextButton::textColourOffId, heard ? (live ? kHandle : kTextMuted) : on ? kHandle.withAlpha (.5f) : kHint);
        b.setTooltip (FxSummary::name (FxSummary::columnModule[i]) + (! available ? " : indisponible sur cet oiseau"_u8
                                                                       : (on ? (n.fx.enabled ? " ON"_u8 : " ON, chaîne contournée"_u8) : " OFF"_u8) + " · clic : basculer · clic droit : MIDI"_u8));
    }
    repaint();
}

void MixerStrip::paint (juce::Graphics& g)
{
    const bool sel = ctx.selectedMac == mac;
    g.setColour (sel ? kPanel.brighter (0.08f) : kPanel);
    g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (2.0f), 4.0f);

    // titre coloré
    g.setColour (info.colour.withAlpha (online ? 1.0f : 0.35f));
    auto title = titleArea;
    g.fillRect (title.removeFromTop (3));
    g.setColour (sel ? kHandle : online ? kText : kTextMuted);
    g.setFont (juce::FontOptions (kFontSmall, juce::Font::bold));
    g.drawFittedText (info.displayName(), title, juce::Justification::centred, 2, 0.8f);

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

    // saturation (crête > 0 dBFS après gain et effets, tenue 3 s) : témoin rouge en haut du vumètre et valeur du gain
    // sur fond rouge, pour désigner le réglage à baisser
    if (clipping)
    {
        g.setColour (kRed);
        g.fillRect (m.withHeight (6.0f).expanded (1.0f, 0.0f));
        g.fillRoundedRectangle (dbArea.toFloat(), 3.0f);
    }
    g.setFont (juce::FontOptions (kFontSmall, clipping ? juce::Font::bold : juce::Font::plain));
    g.setColour (kText);
    g.drawText (clipping ? "SAT " + formatDb ((float) fader.getValue()) : formatDb ((float) fader.getValue()), dbArea, juce::Justification::centred);

    // réduction du limiteur : barre ambre → rouge, trait = maximum sur 2 s
    if (online && info.fxProtocol == MAPA_FX_PROTOCOL_VERSION && fxState.limiterActive)
    {
        auto bar = reductionArea.toFloat();
        g.setColour (kSurface);
        g.fillRoundedRectangle (bar, 2.0f);
        const float scale = 12.0f;
        g.setColour (kAmber.interpolatedWith (kRed, juce::jlimit (0.0f, 1.0f, reductionDb / scale)));
        g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * juce::jlimit (0.0f, 1.0f, reductionDb / scale)), 2.0f);
        if (reductionPeakDb > 0.05f)
        {
            g.setColour (kHandleHot);
            g.fillRect (bar.getX() + bar.getWidth() * juce::jlimit (0.0f, 1.0f, reductionPeakDb / scale) - 1.0f, bar.getY() - 1.0f, 2.0f, bar.getHeight() + 2.0f);
        }
    }

    const auto learning = ctx.midi.learningTarget();
    const bool learningThis = learning && learning->kind == MidiLearn::Target::NodeGain && learning->mac == mac;
    g.setColour (! online ? kTextMuted : midiDesc.isNotEmpty() || learningThis ? kMidi : kHint);
    g.drawFittedText (! online ? juce::String ("hors ligne") : learningThis ? juce::String ("learn…"_u8) : midiDesc.isNotEmpty() ? midiDesc : juce::String ("MIDI -"),
                      statusArea, juce::Justification::centred, 1, 0.8f);
}

void MixerStrip::paintOverChildren (juce::Graphics& g)
{
    // sélection : cadre lime franc, lisible de loin (le panneau Effets en dessous montre cette tranche)
    if (ctx.selectedMac == mac)
    {
        g.setColour (kHandle);
        g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.5f), 5.0f, 2.0f);
    }
}

void MixerStrip::resized()
{
    auto r = getLocalBounds().reduced (6, 6);
    titleArea = r.removeFromTop (30);
    statusArea = r.removeFromBottom (14);
    auto buttons = r.removeFromBottom (24);
    muteButton.setBounds (buttons.removeFromLeft (buttons.getWidth() / 2).reduced (1));
    soloButton.setBounds (buttons.reduced (1));
    r.removeFromBottom (3);
    reductionArea = r.removeFromBottom (4);
    r.removeFromBottom (3);
    auto fxRow2 = r.removeFromBottom (18), fxRow1 = r.removeFromBottom (18);
    for (int i = 0; i < FxSummary::kColumns; ++i)
    {
        auto& row = i < 2 ? fxRow1 : fxRow2;
        fxButtons[(size_t) i].setBounds ((i % 2 == 0 ? row.removeFromLeft (row.getWidth() / 2) : row).reduced (1));
    }
    r.removeFromBottom (4);
    dbArea = r.removeFromBottom (16);
    meterArea = r.removeFromRight (8).reduced (0, 2);
    r.removeFromRight (4);
    fader.setBounds (r);
}

void MixerStrip::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
        NodeMenu::show (ctx, info, this);
}

// ---------------------------------------------------------------------------
MixerView::MixerView (AppContext& c) : ctx (c)
{
    viewport.setViewedComponent (&content, false);
    viewport.setScrollBarsShown (false, true);
    addAndMakeVisible (viewport);
    fx.onExpandedChange = [this] { resized(); };
    addAndMakeVisible (fx);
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
    // la tranche sélectionnée (par le plan, l'onglet Oiseaux ou le MIDI) reste visible
    if (ctx.selectedMac != lastSelected)
    {
        lastSelected = ctx.selectedMac;
        for (auto& s : strips)
            if (s->mac == lastSelected && ! viewport.getViewArea().contains (s->getBounds()))
                viewport.setViewPosition (juce::jmax (0, s->getX() - viewport.getWidth() / 2), 0);
    }
}

void MixerView::paint (juce::Graphics& g)
{
    g.fillAll (kBg);
    if (strips.empty())
        EmptyState::draw (g, viewport.getBounds(), "Aucun oiseau"_u8, "Allumez un oiseau sur le réseau Wi-Fi : il apparaît ici."_u8);
}

void MixerView::resized()
{
    auto r = getLocalBounds();
    fx.setBounds (r.removeFromBottom (juce::jmin (fx.preferredHeight(), r.getHeight() - 220)));
    viewport.setBounds (r.reduced (8));
    const int h = viewport.getHeight() - viewport.getScrollBarThickness();
    content.setSize (juce::jmax (viewport.getWidth(), (int) strips.size() * kStripW), h);
    for (size_t i = 0; i < strips.size(); ++i)
        strips[i]->setBounds ((int) i * kStripW, 0, kStripW, h);
}
