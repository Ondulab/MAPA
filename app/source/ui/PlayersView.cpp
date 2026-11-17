#include "ui/PlayersView.h"

#include "core/Text.h"
#include "ui/EmptyState.h"
#include "ui/MapaTheme.h"

using namespace MapaTheme;

namespace
{
constexpr int kNameW = 140, kCellH = 66, kEditorW = 320;
int kCellW = 120; // ajusté à la largeur disponible (8 colonnes visibles si possible)

juce::String shortMode (int m)
{
    switch (m)
    {
        case PlayerSlot::Retrigger: return "RELANCER";
        case PlayerSlot::Gate:      return "MAINTENU";
        case PlayerSlot::OneShot:   return "UNE FOIS";
        default:                    return "BASCULE";
    }
}

juce::Colour stateColour (int s)
{
    return s == 2 ? kHandle : s == 3 ? kAmber : s == 1 ? kCyan : kSurface;
}

juce::String stateGlyph (int s) { return s == 2 ? juce::String ("▶"_u8) : s == 3 ? juce::String ("❚❚"_u8) : s == 1 ? "…" : juce::String ("■"_u8); }

const FileSyncService::LibraryItem* findItem (const std::vector<FileSyncService::LibraryItem>& lib, const juce::String& name)
{
    for (const auto& i : lib)
        if (i.name == name)
            return &i;
    return nullptr;
}
} // namespace

// =============================================================================
// Grille oiseaux × lecteurs
// =============================================================================
class PlayersView::Grid : public juce::Component
{
public:
    Grid (AppContext& c, PlayersView& o) : ctx (c), owner (o) {}

    std::vector<NodeInfo> rows;
    juce::String selMac;
    int selSlot = -1;

    void refresh()
    {
        rows = ctx.nodes.snapshot();
        setSize (kNameW + MAPA_PLAYERS * (kCellW + kGap) + kPad, juce::jmax (1, (int) rows.size()) * (kCellH + kGap) + 24 + kPad);
        repaint();
    }

    juce::Rectangle<int> cellBounds (int row, int slot) const
    {
        return { kNameW + slot * (kCellW + kGap), 24 + row * (kCellH + kGap), kCellW, kCellH };
    }

    std::pair<int, int> hit (juce::Point<int> p) const
    {
        for (int r = 0; r < (int) rows.size(); ++r)
            for (int s = 0; s < MAPA_PLAYERS; ++s)
                if (cellBounds (r, s).contains (p))
                    return { r, s };
        return { -1, -1 };
    }

    static juce::Rectangle<int> playArea (juce::Rectangle<int> cell) { return cell.reduced (6).removeFromLeft (22).removeFromTop (22); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (kBg);
        g.setFont (monoFont (kFontSmall));
        g.setColour (kHint);
        g.drawText ("OISEAU", 0, 0, kNameW, 20, juce::Justification::centredLeft);
        for (int s = 0; s < MAPA_PLAYERS; ++s)
            g.drawText ("LECTEUR " + juce::String (s + 1), cellBounds (0, s).withY (0).withHeight (20), juce::Justification::centredLeft);

        const auto lib = ctx.files.library();
        const double now = juce::Time::getMillisecondCounterHiRes();
        for (int r = 0; r < (int) rows.size(); ++r)
        {
            const auto& n = rows[(size_t) r];
            const bool online = n.isOnline (now, ctx.nodes.timeoutMs());
            auto nameArea = juce::Rectangle<int> (0, cellBounds (r, 0).getY(), kNameW - kGap, kCellH);
            g.setColour (n.colour);
            g.fillEllipse (nameArea.removeFromLeft (14).withSizeKeepingCentre (9, 9).toFloat());
            g.setColour (online ? kText : kTextMuted);
            g.setFont (juce::FontOptions (kFontLabel, juce::Font::bold));
            g.drawText (n.displayName(), nameArea.removeFromTop (kCellH / 2).withTrimmedLeft (4), juce::Justification::bottomLeft, true);
            g.setFont (juce::FontOptions (kFontSmall));
            g.setColour (kHint);
            juce::String sub = ! online ? "hors ligne"_u8
                             : ! n.isV2() ? "firmware 0.3 requis"_u8
                             : juce::String (n.freeVoices) + (n.freeVoices > 1 ? " voix libres" : " voix libre");
            g.drawText (sub, nameArea.withTrimmedLeft (4), juce::Justification::topLeft, true);

            for (int s = 0; s < MAPA_PLAYERS; ++s)
                paintCell (g, n, s, cellBounds (r, s), online, lib);
        }
    }

    void paintCell (juce::Graphics& g, const NodeInfo& n, int s, juce::Rectangle<int> cell, bool online,
                    const std::vector<FileSyncService::LibraryItem>& lib)
    {
        const auto& p = n.players[(size_t) s];
        const bool selected = n.mac == selMac && s == selSlot;
        if (! p.defined())
        {
            g.setColour (selected ? kHandle : kBorder);
            float dashes[] = { 4.0f, 3.0f };
            juce::Path outline;
            outline.addRoundedRectangle (cell.toFloat().reduced (.5f), kRadius);
            juce::Path dashed;
            juce::PathStrokeType (1.0f).createDashedStroke (dashed, outline, dashes, 2);
            g.fillPath (dashed);
            g.setColour (kHint);
            g.setFont (juce::FontOptions (kFontSmall));
            g.drawText ("+ fichier"_u8, cell, juce::Justification::centred);
            return;
        }
        const int st = online && n.isV2() ? n.playerState[(size_t) s] : 0;
        g.setColour (kPanel);
        g.fillRoundedRectangle (cell.toFloat(), kRadius);
        g.setColour (selected ? kHandle : kBorder);
        g.drawRoundedRectangle (cell.toFloat().reduced (.5f), kRadius, selected ? 2.0f : 1.0f);

        auto inner = cell.reduced (6);
        auto top = inner.removeFromTop (22);
        const auto play = top.removeFromLeft (22);
        g.setColour (stateColour (st));
        g.fillRoundedRectangle (play.toFloat(), 3.0f);
        g.setColour (st == 0 ? kTextMuted : juce::Colours::black);
        g.setFont (juce::FontOptions (kFontSmall, juce::Font::bold));
        g.drawText (stateGlyph (st), play, juce::Justification::centred);
        top.removeFromLeft (6);
        g.setColour (kText);
        g.setFont (juce::FontOptions (kFontSmall));
        g.drawText (p.file, top, juce::Justification::centredLeft, true);

        inner.removeFromTop (5);
        auto bar = inner.removeFromTop (4);
        g.setColour (kSurface);
        g.fillRoundedRectangle (bar.toFloat(), 2.0f);
        if (const auto* item = findItem (lib, p.file); item != nullptr && st != 0)
        {
            const double total = (double) (p.out > 0 ? p.out : juce::jmax<juce::int64> (1, item->frames));
            const double frac = juce::jlimit (0.0, 1.0, (double) (n.playerPos[(size_t) s]) / total);
            g.setColour (st == 3 ? kAmber : kHandle);
            g.fillRoundedRectangle (bar.withWidth ((int) (bar.getWidth() * frac)).toFloat(), 2.0f);
        }
        inner.removeFromTop (5);
        juce::StringArray badges;
        badges.add (shortMode (p.mode));
        if (p.loop) badges.add ("↻"_u8);
        if (std::abs (p.speed - 1.0f) > 0.005f) badges.add ("×" + juce::String (p.speed, 2).replaceCharacter ('.', ','));
        if (p.synced) badges.add ("SYNC");
        if (p.group > 0) badges.add ("G" + juce::String (p.group));
        g.setFont (monoFont (10.0f));
        g.setColour (kTextMuted);
        g.drawText (badges.joinIntoString (" "), inner, juce::Justification::topLeft, true);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        const auto [r, s] = hit (e.getPosition());
        if (r < 0)
            return;
        const auto& n = rows[(size_t) r];
        owner.select (n.mac, s);
        if (e.mods.isPopupMenu())
        {
            showMenu (n, s);
            return;
        }
        if (n.players[(size_t) s].defined() && playArea (cellBounds (r, s)).contains (e.getPosition()))
        {
            pressedMac = n.mac;
            pressedSlot = s;
            ctx.nodes.triggerPlayer (n.mac, s, MAPA_ACT_PRESS, 1.0f, n.players[(size_t) s].synced);
        }
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (pressedSlot >= 0)
            ctx.nodes.triggerPlayer (pressedMac, pressedSlot, MAPA_ACT_RELEASE, 1.0f);
        pressedSlot = -1;
    }

    void showMenu (const NodeInfo& n, int s)
    {
        const auto& p = n.players[(size_t) s];
        const MidiLearn::Target pad { MidiLearn::Target::PlayerPad, n.mac, s };
        const auto midi = ctx.midi.describe (pad);
        juce::PopupMenu m;
        m.addSectionHeader (n.displayName() + " · lecteur "_u8 + juce::String (s + 1));
        m.addItem (1, "Lancer"_u8, p.defined());
        m.addItem (2, "Pause"_u8, p.defined() && n.playerState[(size_t) s] == 2);
        m.addItem (3, "Reprendre"_u8, p.defined() && n.playerState[(size_t) s] == 3);
        m.addItem (4, "Retour au début"_u8, p.defined());
        m.addItem (5, "Arrêter"_u8, p.defined());
        m.addSeparator();
        m.addItem (6, midi.isEmpty() ? "MIDI learn du pad…"_u8 : "MIDI learn du pad… ("_u8 + midi + ")");
        m.addItem (7, "Retirer l'affectation MIDI"_u8, midi.isNotEmpty());
        m.addSeparator();
        m.addItem (8, "Vider l'emplacement"_u8, p.defined() && ! ctx.showMode);
        const auto mac = n.mac;
        const bool synced = p.synced;
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(),
                         [this, mac, s, synced, pad] (int r) {
                             switch (r)
                             {
                                 case 1: ctx.nodes.triggerPlayer (mac, s, MAPA_ACT_PRESS, 1.0f, synced); break;
                                 case 2: ctx.nodes.triggerPlayer (mac, s, MAPA_ACT_PAUSE); break;
                                 case 3: ctx.nodes.triggerPlayer (mac, s, MAPA_ACT_RESUME); break;
                                 case 4: ctx.nodes.triggerPlayer (mac, s, MAPA_ACT_REWIND); break;
                                 case 5: ctx.nodes.triggerPlayer (mac, s, MAPA_ACT_STOP); break;
                                 case 6: ctx.midi.startLearn (pad); ctx.nodes.log ("MIDI learn : frappez le pad ou la touche du contrôleur"_u8); break;
                                 case 7: ctx.midi.clear (pad); break;
                                 case 8: ctx.nodes.setPlayerSlot (mac, s, {}); owner.select (mac, s); break;
                                 default: break;
                             }
                         });
    }

private:
    AppContext& ctx;
    PlayersView& owner;
    juce::String pressedMac;
    int pressedSlot = -1;
};

// =============================================================================
// Éditeur du lecteur sélectionné
// =============================================================================
class PlayersView::Editor : public juce::Component, private juce::ChangeListener
{
public:
    explicit Editor (AppContext& c) : ctx (c), thumb (512, formats, cache)
    {
        formats.registerBasicFormats();
        thumb.addChangeListener (this);
        addChildComponent (fileBox);
        fileBox.setTextWhenNothingSelected ("Choisir un fichier de la bibliothèque…"_u8);
        fileBox.onChange = [this] { if (! loading) applyFile(); };
        const char* modes[] = { "Bascule", "Relancer", "Maintenu", "Une fois" };
        for (int m = 0; m < 4; ++m)
        {
            modeButtons[m].setButtonText (juce::String::fromUTF8 (modes[m]));
            modeButtons[m].setRadioGroupId (41);
            modeButtons[m].setClickingTogglesState (true);
            modeButtons[m].onClick = [this, m] { if (! loading && modeButtons[m].getToggleState()) edit ([m] (PlayerSlot& p) { p.mode = m; }); };
            addChildComponent (modeButtons[m]);
        }
        syncedButton.setButtonText ("Départ synchronisé entre oiseaux"_u8);
        syncedButton.onClick = [this] { if (! loading) edit ([this] (PlayerSlot& p) { p.synced = syncedButton.getToggleState(); }); };
        loopButton.setButtonText ("Boucle"_u8);
        loopButton.onClick = [this] { if (! loading) edit ([this] (PlayerSlot& p) { p.loop = loopButton.getToggleState(); }); };
        addChildComponent (syncedButton);
        addChildComponent (loopButton);
        groupBox.addItem ("Aucun groupe", 1);
        for (int k = 1; k <= MAPA_PLAYERS; ++k)
            groupBox.addItem ("Groupe exclusif " + juce::String (k), k + 1);
        groupBox.onChange = [this] { if (! loading) edit ([this] (PlayerSlot& p) { p.group = groupBox.getSelectedId() - 1; }); };
        addChildComponent (groupBox);

        setupSlider (gain, "Gain", -60.0, 12.0, 0.1, " dB", [this] { live(); });
        setupSlider (speed, "Vitesse", 0.25, 2.0, 0.01, "", [this] { live(); });
        speed.setSkewFactorFromMidPoint (1.0);
        setupSlider (fadeIn, "Fondu d'entrée"_u8, 0, 10000, 10, " ms", [this] { edit ([this] (PlayerSlot& p) { p.fadeInMs = (int) fadeIn.getValue(); }); });
        setupSlider (fadeOut, "Fondu de sortie", 0, 10000, 10, " ms", [this] { edit ([this] (PlayerSlot& p) { p.fadeOutMs = (int) fadeOut.getValue(); }); });
        setupSlider (xfade, "Fondu de boucle", 0, 2000, 5, " ms", [this] { edit ([this] (PlayerSlot& p) { p.xfadeMs = (int) xfade.getValue(); }); });
        for (auto* s : { &fadeIn, &fadeOut })
            s->setSkewFactorFromMidPoint (1000.0);

        headphones.setButtonText ("Pré-écoute au casque"_u8);
        headphones.setTooltip ("Les boutons ci-dessous jouent ce lecteur sur le Mac (même moteur que l'oiseau), pas sur l'oiseau"_u8);
        headphones.onClick = [this] {
            if (headphones.getToggleState())
                if (const auto err = ctx.preview.open(); err.isNotEmpty())
                {
                    ctx.nodes.log ("Pré-écoute : sortie audio indisponible ("_u8 + err + ")");
                    headphones.setToggleState (false, juce::dontSendNotification);
                }
        };
        addChildComponent (headphones);
        const char* glyphs[] = { "▶", "❚❚", "⏮", "■" };
        const char* tips[] = { "Lancer (comme un appui sur le pad)", "Pause / reprise", "Retour au début", "Arrêter" };
        for (int k = 0; k < 4; ++k)
        {
            transport[k].setButtonText (juce::String::fromUTF8 (glyphs[k]));
            transport[k].setTooltip (juce::String::fromUTF8 (tips[k]));
            transport[k].onClick = [this, k] { transportClick (k); };
            addChildComponent (transport[k]);
        }
    }

    ~Editor() override { thumb.removeChangeListener (this); }

    void show (const juce::String& m, int s)
    {
        mac = m;
        slot = s;
        reload();
    }

    void reload()
    {
        loading = true;
        const auto n = node();
        const bool ok = n.has_value() && slot >= 0;
        for (auto* c : allControls())
            c->setVisible (ok);
        fileBox.clear (juce::dontSendNotification);
        if (! ok)
        {
            thumb.setSource (nullptr);
            loading = false;
            repaint();
            return;
        }
        const auto& p = n->players[(size_t) slot];
        const auto lib = ctx.files.library();
        int id = 1, selected = 0;
        for (const auto& item : lib)
        {
            fileBox.addItem (item.name, id);
            if (item.name == p.file) selected = id;
            ++id;
        }
        fileBox.setSelectedId (selected, juce::dontSendNotification);
        modeButtons[juce::jlimit (0, 3, p.mode)].setToggleState (true, juce::dontSendNotification);
        syncedButton.setToggleState (p.synced, juce::dontSendNotification);
        loopButton.setToggleState (p.loop, juce::dontSendNotification);
        groupBox.setSelectedId (p.group + 1, juce::dontSendNotification);
        gain.setValue (p.gainDb, juce::dontSendNotification);
        speed.setValue (p.speed, juce::dontSendNotification);
        fadeIn.setValue (p.fadeInMs, juce::dontSendNotification);
        fadeOut.setValue (p.fadeOutMs, juce::dontSendNotification);
        xfade.setValue (p.xfadeMs, juce::dontSendNotification);
        for (auto* sl : { &gain, &speed, &fadeIn, &fadeOut, &xfade })
            sl->updateText();
        loadedFile = juce::File();
        totalFrames = 0;
        if (const auto* item = findItem (lib, p.file); item != nullptr && item->file.existsAsFile())
        {
            loadedFile = item->file;
            totalFrames = juce::jmax<juce::int64> (1, item->frames);
            thumb.setSource (new juce::FileInputSource (item->file));
        }
        else
            thumb.setSource (nullptr);
        loading = false;
        resized();
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (kSurface);
        g.setColour (kBorder);
        g.drawVerticalLine (0, 0, (float) getHeight());
        const auto n = node();
        if (! n.has_value() || slot < 0)
        {
            EmptyState::draw (g, getLocalBounds().reduced (kPad), "Aucun lecteur sélectionné"_u8,
                              "Cliquez une case pour la régler, ou glissez-y un fichier audio."_u8);
            return;
        }
        auto title = titleArea; // copie : paint() ne doit pas modifier la mise en page
        g.setColour (n->colour);
        g.fillEllipse (title.removeFromLeft (14).withSizeKeepingCentre (9, 9).toFloat());
        g.setColour (kText);
        g.setFont (juce::FontOptions (kFontSection, juce::Font::bold));
        g.drawText (n->displayName() + " · lecteur "_u8 + juce::String (slot + 1), title.withTrimmedLeft (4),
                    juce::Justification::centredLeft, true);

        // forme d'onde, bornes et position
        g.setColour (kBg);
        g.fillRoundedRectangle (waveArea.toFloat(), kRadius);
        g.setColour (kBorder);
        g.drawRoundedRectangle (waveArea.toFloat(), kRadius, 1.0f);
        if (thumb.getTotalLength() > 0)
        {
            g.setColour (kCyan.withAlpha (.8f));
            thumb.drawChannels (g, waveArea.reduced (2), 0.0, thumb.getTotalLength(), 1.0f);
            const auto& p = n->players[(size_t) slot];
            const int x0 = xOf (p.in), x1 = xOf (p.out > 0 ? p.out : totalFrames);
            g.setColour (juce::Colours::black.withAlpha (.55f));
            g.fillRect (waveArea.withRight (x0));
            g.fillRect (waveArea.withLeft (x1));
            if (p.loop)
            {
                const int l0 = xOf (p.loopOut > 0 ? p.loopIn : p.in), l1 = xOf (p.loopOut > 0 ? p.loopOut : (p.out > 0 ? p.out : totalFrames));
                g.setColour (kCyan.withAlpha (.25f));
                g.fillRect (juce::Rectangle<int>::leftTopRightBottom (l0, waveArea.getY(), l1, waveArea.getY() + 6));
                g.setColour (kCyan);
                g.fillRect (l0, waveArea.getY(), 2, waveArea.getHeight());
                g.fillRect (l1 - 2, waveArea.getY(), 2, waveArea.getHeight());
            }
            g.setColour (kHandle);
            g.fillRect (x0, waveArea.getY(), 2, waveArea.getHeight());
            g.fillRect (x1 - 2, waveArea.getY(), 2, waveArea.getHeight());
            const int st = n->playerState[(size_t) slot];
            if (st >= 2)
            {
                g.setColour (juce::Colours::white);
                g.fillRect (xOf (n->playerPos[(size_t) slot]), waveArea.getY(), 1, waveArea.getHeight());
            }
        }
        else
        {
            g.setColour (kHint);
            g.setFont (juce::FontOptions (kFontSmall));
            g.drawText (n->players[(size_t) slot].defined() ? "fichier absent de la bibliothèque"_u8 : "aucun fichier"_u8,
                        waveArea, juce::Justification::centred);
        }
        g.setColour (kHint);
        g.setFont (juce::FontOptions (kFontSmall));
        g.drawText (boundsText(), hintArea, juce::Justification::centredLeft, true);
        const float semis = 12.0f * std::log2 ((float) speed.getValue());
        g.drawText ("Hauteur liée à la vitesse : "_u8 + (semis >= 0 ? "+" : "") + juce::String (semis, 1).replaceCharacter ('.', ',')
                    + " demi-ton"_u8 + (std::abs (semis) >= 2 ? "s" : ""), pitchArea, juce::Justification::centredLeft);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (kPad);
        titleArea = r.removeFromTop (kControlH);
        r.removeFromTop (kGap);
        fileBox.setBounds (r.removeFromTop (kControlH));
        r.removeFromTop (kGap);
        waveArea = r.removeFromTop (72);
        hintArea = r.removeFromTop (18);
        auto modes = r.removeFromTop (kControlH);
        const int w = modes.getWidth() / 4;
        for (int m = 0; m < 4; ++m)
            modeButtons[m].setBounds (modes.removeFromLeft (m == 3 ? modes.getWidth() : w));
        r.removeFromTop (kGap);
        syncedButton.setBounds (r.removeFromTop (kControlH));
        auto loopRow = r.removeFromTop (kControlH);
        loopButton.setBounds (loopRow.removeFromLeft (110));
        groupBox.setBounds (loopRow.withTrimmedLeft (kGap));
        r.removeFromTop (kGap);
        for (auto* s : { &gain, &speed })
        {
            s->setBounds (r.removeFromTop (kControlH));
            r.removeFromTop (4);
        }
        pitchArea = r.removeFromTop (16);
        for (auto* s : { &fadeIn, &fadeOut, &xfade })
        {
            s->setBounds (r.removeFromTop (kControlH));
            r.removeFromTop (4);
        }
        r.removeFromTop (kGap);
        headphones.setBounds (r.removeFromTop (kControlH));
        auto tr = r.removeFromTop (kControlH);
        const int tw = tr.getWidth() / 4;
        for (int k = 0; k < 4; ++k)
            transport[k].setBounds (tr.removeFromLeft (k == 3 ? tr.getWidth() : tw).reduced (2, 0));
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        dragHandle = -1;
        if (! waveArea.contains (e.getPosition()) || totalFrames <= 0)
            return;
        const auto n = node();
        if (! n.has_value()) return;
        const auto& p = n->players[(size_t) slot];
        const juce::int64 handles[4] = { p.in, p.out > 0 ? p.out : totalFrames,
                                         p.loopOut > 0 ? p.loopIn : p.in, p.loopOut > 0 ? p.loopOut : (p.out > 0 ? p.out : totalFrames) };
        int best = 8;
        for (int k = 0; k < (p.loop ? 4 : 2); ++k)
            if (std::abs (xOf (handles[k]) - e.x) < best) { best = std::abs (xOf (handles[k]) - e.x); dragHandle = k; }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragHandle < 0) return;
        const juce::int64 f = juce::jlimit<juce::int64> (0, totalFrames,
            (juce::int64) ((double) (e.x - waveArea.getX()) / (double) juce::jmax (1, waveArea.getWidth()) * (double) totalFrames));
        const int h = dragHandle;
        const auto total = totalFrames;
        edit ([h, f, total] (PlayerSlot& p) {
            const auto out = p.out > 0 ? p.out : total;
            switch (h)
            {
                case 0: p.in = juce::jmin (f, out - 480); break;
                case 1: p.out = juce::jmax (f, p.in + 480); if (p.out >= total) p.out = 0; break;
                case 2: p.loopIn = juce::jmin (f, (p.loopOut > 0 ? p.loopOut : out) - 480); if (p.loopOut == 0) p.loopOut = out; break;
                case 3: p.loopOut = juce::jmax (f, p.loopIn + 480); break;
                default: break;
            }
        });
    }

private:
    std::optional<NodeInfo> node() const
    {
        for (const auto& n : ctx.nodes.snapshot())
            if (n.mac == mac)
                return n;
        return std::nullopt;
    }

    std::vector<juce::Component*> allControls()
    {
        std::vector<juce::Component*> v { &fileBox, &syncedButton, &loopButton, &groupBox, &gain, &speed, &fadeIn, &fadeOut, &xfade, &headphones };
        for (auto& b : modeButtons) v.push_back (&b);
        for (auto& b : transport) v.push_back (&b);
        return v;
    }

    void setupSlider (juce::Slider& s, const juce::String& name, double lo, double hi, double step, const juce::String& suffix,
                      std::function<void()> changed)
    {
        s.setSliderStyle (juce::Slider::LinearBar);
        s.setRange (lo, hi, step);
        s.setTextBoxIsEditable (true);
        s.setTooltip (name);
        s.setName (name);
        const int decimals = step < 0.05 ? 2 : step < 1 ? 1 : 0;
        s.textFromValueFunction = [name, suffix, decimals] (double v) {
            return name + " : " + juce::String (v, decimals).replaceCharacter ('.', ',') + suffix;
        };
        s.valueFromTextFunction = [] (const juce::String& t) {
            return t.fromLastOccurrenceOf (":", false, false).replaceCharacter (',', '.').getDoubleValue();
        };
        s.onValueChange = [this, changed] { if (! loading) changed(); };
        s.updateText();
        addChildComponent (s);
    }

    template <typename F> void edit (F&& f)
    {
        auto n = node();
        if (! n.has_value() || slot < 0) return;
        auto p = n->players[(size_t) slot];
        f (p);
        ctx.nodes.setPlayerSlot (mac, slot, p);
        repaint();
    }

    void live()
    {
        ctx.nodes.setPlayerLive (mac, slot, (float) gain.getValue(), (float) speed.getValue());
        repaint();
    }

    void applyFile()
    {
        const auto name = fileBox.getText();
        edit ([name] (PlayerSlot& p) {
            if (p.file != name) { p.in = p.out = p.loopIn = p.loopOut = 0; }
            p.file = name;
        });
        reload();
    }

    void transportClick (int k)
    {
        const auto n = node();
        if (! n.has_value()) return;
        if (headphones.getToggleState())
        {
            // pré-écoute : mêmes lecteurs que l'oiseau, joués sur le Mac
            ctx.preview.setSolo (mac);
            ctx.preview.setPlayers (mac, n->players);
            const int action = k == 0 ? MAPA_ACT_PRESS : k == 1 ? (previewPaused ? MAPA_ACT_RESUME : MAPA_ACT_PAUSE)
                             : k == 2 ? MAPA_ACT_REWIND : MAPA_ACT_STOP;
            previewPaused = k == 1 ? ! previewPaused : false;
            juce::Timer::callAfterDelay (30, [this, action, m = mac, s = slot] { ctx.preview.trigger (m, s, action); });
            return;
        }
        const int st = n->playerState[(size_t) slot];
        switch (k)
        {
            case 0: ctx.nodes.triggerPlayer (mac, slot, MAPA_ACT_PRESS, 1.0f, n->players[(size_t) slot].synced); break;
            case 1: ctx.nodes.triggerPlayer (mac, slot, st == 3 ? MAPA_ACT_RESUME : MAPA_ACT_PAUSE); break;
            case 2: ctx.nodes.triggerPlayer (mac, slot, MAPA_ACT_REWIND); break;
            default: ctx.nodes.triggerPlayer (mac, slot, MAPA_ACT_STOP); break;
        }
    }

    int xOf (juce::int64 frame) const
    {
        return waveArea.getX() + (int) ((double) frame / (double) juce::jmax<juce::int64> (1, totalFrames) * waveArea.getWidth());
    }

    juce::String boundsText() const
    {
        const auto n = node();
        if (! n.has_value() || totalFrames <= 0) return {};
        const auto& p = n->players[(size_t) slot];
        auto sec = [] (juce::int64 f) { return juce::String ((double) f / 48000.0, 2).replaceCharacter ('.', ',') + " s"; };
        juce::String t = "Entrée "_u8 + sec (p.in) + " · sortie "_u8 + sec (p.out > 0 ? p.out : totalFrames);
        if (p.loop) t << " · boucle "_u8 << sec (p.loopOut > 0 ? p.loopIn : p.in) << " – " << sec (p.loopOut > 0 ? p.loopOut : (p.out > 0 ? p.out : totalFrames));
        return t;
    }

    void changeListenerCallback (juce::ChangeBroadcaster*) override { repaint(); }

    AppContext& ctx;
    juce::String mac;
    int slot = -1;
    bool loading = false;
    juce::AudioFormatManager formats;
    juce::AudioThumbnailCache cache { 16 };
    juce::AudioThumbnail thumb;
    juce::File loadedFile;
    juce::int64 totalFrames = 0;
    int dragHandle = -1;
    juce::ComboBox fileBox, groupBox;
    juce::TextButton modeButtons[4];
    juce::ToggleButton syncedButton, loopButton, headphones;
    bool previewPaused = false;
    juce::Slider gain, speed, fadeIn, fadeOut, xfade;
    juce::TextButton transport[4];
    juce::Rectangle<int> titleArea, waveArea, hintArea, pitchArea;
};

// =============================================================================
PlayersView::PlayersView (AppContext& c) : ctx (c)
{
    grid = std::make_unique<Grid> (ctx, *this);
    editor = std::make_unique<Editor> (ctx);
    viewport.setViewedComponent (grid.get(), false);
    viewport.setScrollBarsShown (true, true);
    addAndMakeVisible (viewport);
    addAndMakeVisible (*editor);
    grid->refresh();
    startTimerHz (12);
}

PlayersView::~PlayersView() = default;

void PlayersView::select (const juce::String& mac, int slot)
{
    selMac = mac;
    selSlot = slot;
    grid->selMac = mac;
    grid->selSlot = slot;
    ctx.selectedMac = mac;
    editor->show (mac, slot);
    grid->repaint();
}

void PlayersView::timerCallback()
{
    grid->refresh();
    editor->setEnabled (! ctx.showMode); // mode Spectacle : réglages verrouillés, pads toujours jouables
    editor->repaint();
}

void PlayersView::paint (juce::Graphics& g)
{
    g.fillAll (kBg);
    if (grid->rows.empty())
        EmptyState::draw (g, viewport.getBounds(), "Aucun oiseau"_u8,
                          "Les oiseaux apparaissent ici dès qu'ils sont en ligne ; chacun a 8 lecteurs."_u8);
}

void PlayersView::resized()
{
    auto r = getLocalBounds();
    editor->setBounds (r.removeFromRight (kEditorW));
    viewport.setBounds (r.reduced (kPad, 0).withTrimmedTop (kPad));
    kCellW = juce::jlimit (96, 150, (viewport.getWidth() - kNameW - MAPA_PLAYERS * kGap - kPad - 2) / MAPA_PLAYERS);
    grid->refresh();
}

std::pair<juce::String, int> PlayersView::cellAt (juce::Point<int> p) const
{
    const auto local = grid->getLocalPoint (this, p);
    const auto [r, s] = grid->hit (local);
    if (r < 0) return { {}, -1 };
    return { grid->rows[(size_t) r].mac, s };
}

bool PlayersView::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& f : files)
        if (juce::File (f).hasFileExtension ("wav;aif;aiff;flac;mp3;m4a;ogg"))
            return true;
    return false;
}

void PlayersView::filesDropped (const juce::StringArray& files, int x, int y)
{
    const auto [mac, slot] = cellAt ({ x, y });
    juce::Array<juce::File> list;
    for (const auto& f : files)
        list.add (juce::File (f));
    const auto errors = ctx.files.addFiles (list);
    for (const auto& e : errors)
        ctx.nodes.log (e);
    if (mac.isEmpty() || slot < 0 || list.isEmpty())
        return;
    // nom dans la bibliothèque du premier fichier déposé
    for (const auto& item : ctx.files.library())
        if (item.file == list[0] || item.sourceFile == list[0])
        {
            PlayerSlot p;
            for (const auto& n : ctx.nodes.snapshot())
                if (n.mac == mac) p = n.players[(size_t) slot];
            if (p.file != item.name) p.in = p.out = p.loopIn = p.loopOut = 0;
            p.file = item.name;
            ctx.nodes.setPlayerSlot (mac, slot, p);
            select (mac, slot);
            ctx.nodes.log ("Lecteur "_u8 + juce::String (slot + 1) + " : « "_u8 + item.name + " »"_u8);
            break;
        }
}
