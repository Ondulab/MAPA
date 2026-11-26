#include "ui/PlayersView.h"

#include "core/Text.h"
#include "ui/EmptyState.h"
#include "ui/MapaTheme.h"
#include "ui/TransportIcons.h"
#include "ui/MapaDialog.h"
#include "audio/PitchRender.h"
#include "files/AudioConvert.h"

using namespace MapaTheme;

namespace
{
constexpr int kNameW = 140, kCellH = 66, kEditorW = 360;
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
        g.setColour (p.isSequence() && st == 2 ? kViolet : stateColour (st));
        g.fillRoundedRectangle (play.toFloat(), 3.0f);
        g.setColour (st == 0 ? kTextMuted : juce::Colours::black);
        if (st == 1) // chargement
        {
            g.setFont (juce::FontOptions (kFontSmall, juce::Font::bold));
            g.drawText ("…"_u8, play, juce::Justification::centred);
        }
        else
            TransportIcons::draw (g, play.toFloat(), st == 2 ? TransportIcons::Icon::Play : st == 3 ? TransportIcons::Icon::Pause : TransportIcons::Icon::Stop,
                                  st == 0 ? kTextMuted : juce::Colours::black, TransportIcons::sizeFor (play.getHeight()));
        top.removeFromLeft (6);
        g.setColour (kText);
        g.setFont (juce::FontOptions (kFontSmall));
        g.drawText (p.isSequence() ? "✱ Séquence"_u8 + (st != 0 && n.playerStep[(size_t) s] >= 0 ? " · étape "_u8 + juce::String (n.playerStep[(size_t) s] + 1) : juce::String())
                                   : p.file, top, juce::Justification::centredLeft, true);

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
        badges.add (p.isSequence() ? juce::String ("SÉQUENCE"_u8) : shortMode (p.mode));
        if (p.autostart) badges.add ("AUTO");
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
// Éditeur de séquence (blocs) — plan 0.3, lot 4
// =============================================================================
class SequenceEditor : public juce::Component
{
public:
    std::function<void (const juce::var&)> onChange; // nouvelle séquence { seed, steps }
    std::function<std::vector<FileSyncService::LibraryItem>()> library;

    SequenceEditor()
    {
        const char* adds[] = { "+ Jouer", "+ Attendre", "+ Choisir", "+ Répéter", "+ Parfois" };
        const char* ops[] = { "play", "wait", "choose", "repeat", "maybe" };
        for (int k = 0; k < 5; ++k)
        {
            addButtons[k].setButtonText (juce::String::fromUTF8 (adds[k]));
            addButtons[k].onClick = [this, op = juce::String (ops[k])] { addStep (op); };
            addAndMakeVisible (addButtons[k]);
        }
        upButton.setButtonText ("Monter"); downButton.setButtonText ("Descendre"); deleteButton.setButtonText ("Supprimer le bloc");
        upButton.onClick = [this] { move (-1); };
        downButton.onClick = [this] { move (1); };
        deleteButton.onClick = [this] { remove(); };
        for (auto* b : { &upButton, &downButton, &deleteButton }) addAndMakeVisible (b);
        seedButton.setButtonText ("Hasard rejouable (graine fixe)"_u8);
        seedButton.setTooltip ("Coché : la même graine rejoue le même déroulé ; décoché : nouveau tirage à chaque départ"_u8);
        seedButton.onClick = [this] {
            seq.getDynamicObject()->setProperty ("seed", seedButton.getToggleState() ? (int) juce::Random::getSystemRandom().nextInt ({ 1, 1000000 }) : 0);
            commit();
        };
        addAndMakeVisible (seedButton);
    }

    void setSequence (const juce::var& s, int currentStep)
    {
        const bool changed = juce::JSON::toString (s) != juce::JSON::toString (seq);
        current = currentStep;
        if (! changed) { repaint(); return; }
        seq = juce::JSON::parse (juce::JSON::toString (s));
        if (! seq.isObject()) seq = juce::var (new juce::DynamicObject());
        if (! seq.getProperty ("steps", {}).isArray()) seq.getDynamicObject()->setProperty ("steps", juce::Array<juce::var>());
        seedButton.setToggleState ((int) seq.getProperty ("seed", 0) != 0, juce::dontSendNotification);
        flatten();
        buildProps();
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        using namespace MapaTheme;
        g.setColour (kBg);
        g.fillRoundedRectangle (listArea.toFloat(), kRadius);
        g.setFont (juce::FontOptions (kFontSmall));
        int y = listArea.getY() + 4;
        for (int i = 0; i < (int) rows.size(); ++i)
        {
            const auto& r = rows[(size_t) i];
            auto line = juce::Rectangle<int> (listArea.getX() + 4 + 14 * r.depth, y, listArea.getWidth() - 8 - 14 * r.depth, 20);
            if (line.getBottom() > listArea.getBottom()) break;
            const bool sel = r.path == selected, now = r.order == current;
            g.setColour (now ? kHandle.withAlpha (.18f) : kPanel);
            g.fillRoundedRectangle (line.toFloat(), 3.0f);
            g.setColour (opColour (r.op));
            g.fillRect (line.removeFromLeft (3));
            if (sel)
            {
                g.setColour (kHandle);
                g.drawRoundedRectangle (line.toFloat().expanded (3, 0), 3.0f, 1.0f);
            }
            g.setColour (kText);
            g.drawText (summary (r.step), line.reduced (6, 0), juce::Justification::centredLeft, true);
            y += 22;
        }
        if (rows.empty())
        {
            g.setColour (kHint);
            g.drawText ("Séquence vide : ajoutez des blocs ci-dessus."_u8, listArea, juce::Justification::centred);
        }
    }

    void resized() override
    {
        auto r = getLocalBounds();
        seedButton.setBounds (r.removeFromTop (MapaTheme::kControlH));
        auto bar = r.removeFromTop (MapaTheme::kControlH);
        const int w = bar.getWidth() / 5;
        for (auto& b : addButtons) b.setBounds (bar.removeFromLeft (w).reduced (1, 0));
        r.removeFromTop (2);
        auto actions = r.removeFromTop (MapaTheme::kControlH);
        const int a = actions.getWidth() / 3;
        for (auto* b : { &upButton, &downButton, &deleteButton }) b->setBounds (actions.removeFromLeft (a).reduced (1, 0));
        r.removeFromTop (4);
        propsArea = r.removeFromBottom (4 * (MapaTheme::kControlH + 2));
        listArea = r.withTrimmedBottom (4);
        layoutProps();
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! listArea.contains (e.getPosition())) return;
        const int i = (e.y - listArea.getY() - 4) / 22;
        if (i >= 0 && i < (int) rows.size()) { selected = rows[(size_t) i].path; buildProps(); repaint(); }
    }

private:
    struct Row { std::vector<int> path; int depth, order; juce::String op; juce::var step; };

    static juce::Colour opColour (const juce::String& op)
    {
        return op == "play" ? MapaTheme::kHandle : op == "wait" ? MapaTheme::kHint : MapaTheme::kCyan;
    }

    static juce::String range (const juce::var& v, const juce::String& unit, double scale = 1.0, int decimals = 1)
    {
        auto f = [&] (double x) { return juce::String (x * scale, decimals).replaceCharacter ('.', ','); };
        if (v.isArray() && v.size() == 2)
            return juce::exactlyEqual ((double) v[0], (double) v[1]) ? f (v[0]) + unit : f (v[0]) + juce::String::fromUTF8 (" à ") + f (v[1]) + unit;
        return v.isVoid() ? juce::String() : f (v) + unit;
    }

    static juce::String summary (const juce::var& st)
    {
        const auto op = st.getProperty ("op", "").toString();
        if (op == "play")
        {
            const auto f = st.getProperty ("file", "").toString();
            return juce::String::fromUTF8 ("JOUER  ") + (f.isEmpty() ? juce::String::fromUTF8 ("le fichier choisi") : f)
                   + juce::String::fromUTF8 (" · vitesse ") + (st.hasProperty ("speed") ? range (st["speed"], "", 1.0, 2) : "1")
                   + juce::String::fromUTF8 (" · gain ") + (st.hasProperty ("gain_db") ? range (st["gain_db"], " dB") : "0 dB");
        }
        if (op == "wait") return juce::String::fromUTF8 ("ATTENDRE  ") + range (st.getProperty ("ms", 1000), " s", 0.001);
        if (op == "choose")
        {
            juce::StringArray names;
            if (auto* fs = st.getProperty ("files", {}).getArray())
                for (int i = 0; i < fs->size(); ++i)
                {
                    const int w = (int) st.getProperty ("weights", {})[i];
                    names.add ((*fs)[i].toString() + (w > 1 ? juce::String::fromUTF8 (" ×") + juce::String (w) : juce::String()));
                }
            const auto m = st.getProperty ("mode", "random").toString();
            const auto mode = m == "norepeat" ? "au hasard, sans redire le dernier" : m == "order" ? "dans l'ordre" : m == "weighted" ? "au hasard pondéré" : "au hasard";
            return juce::String::fromUTF8 ("CHOISIR  ") + juce::String::fromUTF8 (mode) + " : " + names.joinIntoString (", ");
        }
        if (op == "repeat")
        {
            const int n = (int) st.getProperty ("count", 0);
            return juce::String::fromUTF8 ("RÉPÉTER  ") + (n == 0 ? juce::String::fromUTF8 ("sans fin") : juce::String (n) + " fois");
        }
        if (op == "maybe") return juce::String::fromUTF8 ("PARFOIS  ") + juce::String (juce::roundToInt ((double) st.getProperty ("p", 0.5) * 100)) + " %";
        return op;
    }

    void flatten()
    {
        rows.clear();
        int order = 0;
        std::function<void (const juce::var&, std::vector<int>, int)> walk = [&] (const juce::var& steps, std::vector<int> prefix, int depth) {
            if (auto* a = steps.getArray())
                for (int i = 0; i < a->size(); ++i)
                {
                    auto path = prefix;
                    path.push_back (i);
                    const auto& st = (*a)[i];
                    rows.push_back ({ path, depth, order++, st.getProperty ("op", "").toString(), st });
                    walk (st.getProperty ("body", {}), path, depth + 1);
                }
        };
        walk (seq.getProperty ("steps", {}), {}, 0);
        bool found = false;
        for (const auto& r : rows) found |= r.path == selected;
        if (! found) selected = rows.empty() ? std::vector<int> {} : rows.front().path;
    }

    // tableau qui contient l'élément `path` (racine ou corps d'un bloc), et l'élément lui-même
    juce::Array<juce::var>* container (const std::vector<int>& path)
    {
        juce::var node = seq;
        juce::Array<juce::var>* arr = seq.getProperty ("steps", {}).getArray();
        for (size_t k = 0; k + 1 < path.size(); ++k)
        {
            if (arr == nullptr || path[k] >= arr->size()) return nullptr;
            node = (*arr)[path[k]];
            if (! node.getProperty ("body", {}).isArray()) node.getDynamicObject()->setProperty ("body", juce::Array<juce::var>());
            arr = node.getProperty ("body", {}).getArray();
        }
        return arr;
    }

    juce::var selectedStep()
    {
        auto* arr = container (selected);
        return arr != nullptr && ! selected.empty() && selected.back() < arr->size() ? (*arr)[selected.back()] : juce::var();
    }

    void addStep (const juce::String& op)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("op", op);
        if (op == "wait") o->setProperty ("ms", juce::Array<juce::var> { 4000, 12000 });
        if (op == "repeat") { o->setProperty ("count", 0); o->setProperty ("body", juce::Array<juce::var>()); }
        if (op == "maybe") { o->setProperty ("p", 0.3); o->setProperty ("body", juce::Array<juce::var>()); }
        if (op == "choose") { o->setProperty ("mode", "norepeat"); o->setProperty ("files", juce::Array<juce::var>()); }
        const juce::var step (o);
        // dans le bloc sélectionné s'il en contient (Répéter, Parfois), sinon juste après lui
        const auto sel = selectedStep();
        std::vector<int> path;
        if (sel.getProperty ("body", {}).isArray())
        {
            sel.getProperty ("body", {}).getArray()->add (step);
            path = selected;
            path.push_back (sel.getProperty ("body", {}).size() - 1);
        }
        else
        {
            auto* arr = selected.empty() ? seq.getProperty ("steps", {}).getArray() : container (selected);
            const int at = selected.empty() ? (arr != nullptr ? arr->size() : 0) : selected.back() + 1;
            if (arr != nullptr) arr->insert (at, step);
            path = selected.empty() ? std::vector<int> { at } : selected;
            if (! selected.empty()) path.back() = at;
        }
        selected = path;
        commit();
    }

    void move (int d)
    {
        auto* arr = container (selected);
        if (arr == nullptr || selected.empty()) return;
        const int i = selected.back(), j = i + d;
        if (j < 0 || j >= arr->size()) return;
        arr->swap (i, j);
        selected.back() = j;
        commit();
    }

    void remove()
    {
        auto* arr = container (selected);
        if (arr == nullptr || selected.empty() || selected.back() >= arr->size()) return;
        arr->remove (selected.back());
        if (selected.back() > 0) selected.back()--;
        else selected.pop_back();
        commit();
    }

    void commit()
    {
        flatten();
        buildProps();
        repaint();
        if (onChange) onChange (seq);
    }

    // --- réglages du bloc sélectionné
    void clearProps()
    {
        for (auto& c : props) removeChildComponent (c.get());
        props.clear();
    }

    juce::Slider& addSlider (const juce::String& name, double lo, double hi, double step, double value, const juce::String& suffix,
                             std::function<void (double)> set, double skewMid = 0)
    {
        auto s = std::make_unique<juce::Slider> (juce::Slider::LinearBar, juce::Slider::TextBoxLeft);
        s->setRange (lo, hi, step);
        if (skewMid > 0) s->setSkewFactorFromMidPoint (skewMid);
        s->setValue (value, juce::dontSendNotification);
        const int decimals = step < 0.05 ? 2 : step < 1 ? 1 : 0;
        s->textFromValueFunction = [name, suffix, decimals] (double v) { return name + " : " + juce::String (v, decimals).replaceCharacter ('.', ',') + suffix; };
        s->valueFromTextFunction = [] (const juce::String& t) { return t.fromLastOccurrenceOf (":", false, false).replaceCharacter (',', '.').getDoubleValue(); };
        s->updateText();
        auto* raw = s.get();
        auto apply = [this, raw, set] { set (raw->getValue()); commitQuiet(); };
        s->onDragEnd = apply;
        s->onValueChange = [raw, apply] { if (! raw->isMouseButtonDown()) apply(); };
        addAndMakeVisible (*s);
        props.push_back (std::move (s));
        return *raw;
    }

    void commitQuiet()
    {
        flatten();
        repaint();
        if (onChange) onChange (seq);
    }

    void addButton (const juce::String& text, std::function<void()> click)
    {
        auto b = std::make_unique<juce::TextButton> (text);
        b->onClick = std::move (click);
        addAndMakeVisible (*b);
        props.push_back (std::move (b));
    }

    static juce::var pair (double a, double b) { return juce::Array<juce::var> { a, b }; }

    void buildProps()
    {
        clearProps();
        auto st = selectedStep();
        if (! st.isObject()) { layoutProps(); return; }
        auto* o = st.getDynamicObject();
        const auto op = st.getProperty ("op", "").toString();
        auto lo = [&] (const char* key, double def) { const auto v = st.getProperty (key, def); return v.isArray() ? (double) v[0] : (double) v; };
        auto hi = [&] (const char* key, double def) { const auto v = st.getProperty (key, def); return v.isArray() ? (double) v[1] : (double) v; };
        if (op == "play")
        {
            auto box = std::make_unique<juce::ComboBox>();
            box->addItem ("Le fichier choisi (bloc Choisir)"_u8, 1);
            const auto lib = library ? library() : std::vector<FileSyncService::LibraryItem> {};
            for (int i = 0; i < (int) lib.size(); ++i)
            {
                box->addItem (lib[(size_t) i].name, i + 2);
                if (lib[(size_t) i].name == st.getProperty ("file", "").toString()) box->setSelectedId (i + 2, juce::dontSendNotification);
            }
            if (box->getSelectedId() == 0) box->setSelectedId (1, juce::dontSendNotification);
            auto* raw = box.get();
            box->onChange = [this, o, raw] { o->setProperty ("file", raw->getSelectedId() > 1 ? raw->getText() : juce::String()); commitQuiet(); };
            addAndMakeVisible (*box);
            props.push_back (std::move (box));
            addSlider ("Vitesse min", 0.25, 2.0, 0.01, lo ("speed", 1), "", [o] (double v) { o->setProperty ("speed", pair (v, juce::jmax (v, (double) o->getProperty ("speed")[1]))); }, 1.0);
            addSlider ("Vitesse max", 0.25, 2.0, 0.01, hi ("speed", 1), "", [o] (double v) { o->setProperty ("speed", pair (juce::jmin (v, (double) o->getProperty ("speed")[0]), v)); }, 1.0);
            addSlider ("Gain min", -40.0, 12.0, 0.5, lo ("gain_db", 0), " dB", [o] (double v) { o->setProperty ("gain_db", pair (v, juce::jmax (v, (double) o->getProperty ("gain_db")[1]))); });
            addSlider ("Gain max", -40.0, 12.0, 0.5, hi ("gain_db", 0), " dB", [o] (double v) { o->setProperty ("gain_db", pair (juce::jmin (v, (double) o->getProperty ("gain_db")[0]), v)); });
            if (! st.getProperty ("speed", {}).isArray()) o->setProperty ("speed", pair (lo ("speed", 1), hi ("speed", 1)));
            if (! st.getProperty ("gain_db", {}).isArray()) o->setProperty ("gain_db", pair (lo ("gain_db", 0), hi ("gain_db", 0)));
            addSlider ("Fondu d'entrée"_u8, 0, 10000, 10, (double) st.getProperty ("fade_in_ms", 0), " ms", [o] (double v) { o->setProperty ("fade_in_ms", (int) v); }, 1000);
            addSlider ("Fondu de sortie", 0, 10000, 10, (double) st.getProperty ("fade_out_ms", 0), " ms", [o] (double v) { o->setProperty ("fade_out_ms", (int) v); }, 1000);
        }
        else if (op == "wait")
        {
            addSlider ("Au moins", 0, 600, 0.1, lo ("ms", 1000) / 1000.0, " s", [o] (double v) {
                const double h = juce::jmax (v, (double) o->getProperty ("ms")[1] / 1000.0);
                o->setProperty ("ms", pair (v * 1000.0, h * 1000.0)); }, 30);
            addSlider ("Au plus", 0, 600, 0.1, hi ("ms", 1000) / 1000.0, " s", [o] (double v) {
                const double l = juce::jmin (v, (double) o->getProperty ("ms")[0] / 1000.0);
                o->setProperty ("ms", pair (l * 1000.0, v * 1000.0)); }, 30);
            if (! st.getProperty ("ms", {}).isArray()) o->setProperty ("ms", pair (lo ("ms", 1000), hi ("ms", 1000)));
        }
        else if (op == "choose")
        {
            auto box = std::make_unique<juce::ComboBox>();
            const char* modes[] = { "Au hasard", "Au hasard, sans redire le dernier", "Dans l'ordre", "Au hasard pondéré" };
            const char* keys[] = { "random", "norepeat", "order", "weighted" };
            for (int m = 0; m < 4; ++m)
            {
                box->addItem (juce::String::fromUTF8 (modes[m]), m + 1);
                if (st.getProperty ("mode", "random").toString() == keys[m]) box->setSelectedId (m + 1, juce::dontSendNotification);
            }
            auto* raw = box.get();
            box->onChange = [this, o, raw] {
                const char* k[] = { "random", "norepeat", "order", "weighted" };
                o->setProperty ("mode", k[juce::jlimit (0, 3, raw->getSelectedId() - 1)]);
                commitQuiet();
            };
            addAndMakeVisible (*box);
            props.push_back (std::move (box));
            addButton ("Fichiers…"_u8, [this, o] {
                juce::PopupMenu m;
                const auto lib = library ? library() : std::vector<FileSyncService::LibraryItem> {};
                juce::StringArray chosen;
                if (auto* fs = o->getProperty ("files").getArray()) for (const auto& f : *fs) chosen.add (f.toString());
                for (int i = 0; i < (int) lib.size(); ++i)
                    m.addItem (i + 1, lib[(size_t) i].name, true, chosen.contains (lib[(size_t) i].name));
                m.showMenuAsync (juce::PopupMenu::Options().withMousePosition(), [this, o, lib] (int id) {
                    if (id <= 0) return;
                    const auto name = lib[(size_t) (id - 1)].name;
                    juce::Array<juce::var> files, weights;
                    if (auto* fs = o->getProperty ("files").getArray()) files = *fs;
                    if (auto* ws = o->getProperty ("weights").getArray()) weights = *ws;
                    const int at = files.indexOf (name);
                    if (at >= 0) { files.remove (at); if (at < weights.size()) weights.remove (at); }
                    else if (files.size() < PB_SEQ_FILES) { files.add (name); weights.add (1); }
                    o->setProperty ("files", files);
                    o->setProperty ("weights", weights);
                    commit();
                });
            });
            addButton ("Poids…", [this, o] {
                juce::PopupMenu m;
                if (auto* fs = o->getProperty ("files").getArray())
                    for (int i = 0; i < fs->size(); ++i)
                    {
                        juce::PopupMenu w;
                        for (int k = 1; k <= 5; ++k)
                            w.addItem (100 * (i + 1) + k, juce::String::fromUTF8 ("×") + juce::String (k), true, (int) o->getProperty ("weights")[i] == k);
                        m.addSubMenu ((*fs)[i].toString(), w);
                    }
                m.showMenuAsync (juce::PopupMenu::Options().withMousePosition(), [this, o] (int id) {
                    if (id < 100) return;
                    juce::Array<juce::var> weights;
                    if (auto* ws = o->getProperty ("weights").getArray()) weights = *ws;
                    const int i = id / 100 - 1, k = id % 100;
                    while (weights.size() <= i) weights.add (1);
                    weights.set (i, k);
                    o->setProperty ("weights", weights);
                    o->setProperty ("mode", "weighted");
                    commit();
                });
            });
        }
        else if (op == "repeat")
            addSlider ("Fois (0 = sans fin)", 0, 100, 1, (double) st.getProperty ("count", 0), "", [o] (double v) { o->setProperty ("count", (int) v); });
        else if (op == "maybe")
            addSlider ("Probabilité"_u8, 0, 100, 1, (double) st.getProperty ("p", 0.5) * 100.0, " %", [o] (double v) { o->setProperty ("p", v / 100.0); });
        layoutProps();
    }

    void layoutProps()
    {
        auto r = propsArea;
        const int h = MapaTheme::kControlH;
        for (size_t i = 0; i < props.size(); ++i)
        {
            auto row = r.removeFromTop (h);
            r.removeFromTop (2);
            // deux réglages par ligne quand il y en a beaucoup
            if (props.size() > 4 && i + 1 < props.size())
            {
                props[i]->setBounds (row.removeFromLeft (row.getWidth() / 2).reduced (1, 0));
                props[++i]->setBounds (row.reduced (1, 0));
            }
            else
                props[i]->setBounds (row);
        }
    }

    juce::var seq;
    std::vector<Row> rows;
    std::vector<int> selected;
    int current = -1;
    juce::TextButton addButtons[5], upButton, downButton, deleteButton;
    juce::ToggleButton seedButton;
    juce::Rectangle<int> listArea, propsArea;
    std::vector<std::unique_ptr<juce::Component>> props;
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

        for (auto* b : { &kindFile, &kindSeq })
        {
            b->setRadioGroupId (42);
            b->setClickingTogglesState (true);
            addChildComponent (*b);
        }
        kindFile.onClick = [this] {
            if (loading || ! kindFile.getToggleState()) return;
            edit ([] (PlayerSlot& p) { p.sequence = juce::var(); });
            reload();
        };
        kindSeq.onClick = [this] {
            if (loading || ! kindSeq.getToggleState()) return;
            edit ([] (PlayerSlot& p) {
                if (! p.isSequence())
                {
                    auto* o = new juce::DynamicObject();
                    o->setProperty ("seed", 0);
                    o->setProperty ("steps", juce::Array<juce::var>());
                    p.sequence = juce::var (o);
                }
            });
            reload();
        };
        kindSeq.setTooltip ("Programme en blocs : jouer, attendre, choisir au hasard, répéter, parfois ; tourne dans l'oiseau"_u8);
        autostartButton.setButtonText ("Démarrage autonome"_u8);
        autostartButton.setTooltip ("L'oiseau lance ce lecteur seul à l'allumage, même sans Mac (installation)"_u8);
        autostartButton.onClick = [this] { if (! loading) edit ([this] (PlayerSlot& p) { p.autostart = autostartButton.getToggleState(); }); };
        addChildComponent (autostartButton);
        seqEditor.library = [this] { return ctx.files.library(); };
        seqEditor.onChange = [this] (const juce::var& seqVar) { edit ([seqVar] (PlayerSlot& p) { p.sequence = seqVar; }); };
        addChildComponent (seqEditor);
        pitchButton.setButtonText ("Hauteur indépendante…"_u8);
        pitchButton.setTooltip (PitchRender::available() ? "Calcule sur le Mac un fichier au tempo et à la hauteur choisis séparément (Rubber Band), puis le charge dans ce lecteur"_u8
                                                         : "Indisponible : MAPA compilé sans Rubber Band (brew install rubberband)"_u8);
        pitchButton.onClick = [this] { askPitch(); };
        addChildComponent (pitchButton);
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
        const char* tips[] = { "Lancer (comme un appui sur le pad)", "Pause / reprise", "Retour au début", "Arrêter" };
        for (int k = 0; k < 4; ++k)
        {
            transport[k].setTooltip (juce::String::fromUTF8 (tips[k]));
            transport[k].onClick = [this, k] { transportClick (k); };
            addChildComponent (transport[k]);
        }
    }

    ~Editor() override { thumb.removeChangeListener (this); }

    /** Étape de séquence en cours, remontée par l'oiseau (surlignée dans l'éditeur). */
    void refreshStep()
    {
        if (! seqMode) return;
        if (const auto n = node(); n.has_value() && slot >= 0)
            seqEditor.setSequence (n->players[(size_t) slot].sequence, n->playerStep[(size_t) slot]);
    }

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
            seqEditor.setVisible (false);
            thumb.setSource (nullptr);
            loading = false;
            repaint();
            return;
        }
        const auto& p = n->players[(size_t) slot];
        seqMode = p.isSequence();
        kindFile.setToggleState (! seqMode, juce::dontSendNotification);
        kindSeq.setToggleState (seqMode, juce::dontSendNotification);
        autostartButton.setToggleState (p.autostart, juce::dontSendNotification);
        for (auto* c : std::initializer_list<juce::Component*> { &fileBox, &loopButton, &xfade, &speed, &fadeIn, &fadeOut, &syncedButton, &pitchButton })
            c->setVisible (! seqMode);
        for (auto& b : modeButtons) b.setVisible (! seqMode);
        seqEditor.setVisible (seqMode);
        if (seqMode) seqEditor.setSequence (p.sequence, n->playerStep[(size_t) slot]);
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

        if (seqMode)
            return; // l'éditeur de séquence se dessine lui-même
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
        {
            auto kinds = r.removeFromTop (kControlH);
            kindFile.setBounds (kinds.removeFromLeft (kinds.getWidth() / 2));
            kindSeq.setBounds (kinds);
            r.removeFromTop (kGap);
        }
        if (seqMode)
        {
            auto row = r.removeFromTop (kControlH);
            autostartButton.setBounds (row.removeFromLeft (row.getWidth() / 2));
            groupBox.setBounds (row.withTrimmedLeft (kGap));
            r.removeFromTop (kGap);
            gain.setBounds (r.removeFromTop (kControlH));
            r.removeFromTop (kGap);
            auto tr = r.removeFromBottom (kControlH);
            const int tw = tr.getWidth() / 4;
            for (int k = 0; k < 4; ++k)
                transport[k].setBounds (tr.removeFromLeft (k == 3 ? tr.getWidth() : tw).reduced (2, 0));
            r.removeFromBottom (kGap);
            headphones.setBounds (r.removeFromBottom (kControlH));
            r.removeFromBottom (kGap);
            seqEditor.setBounds (r);
            waveArea = hintArea = pitchArea = {};
            return;
        }
        autostartButton.setBounds ({});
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
        {
            auto row = r.removeFromTop (16);
            pitchButton.setBounds (row.removeFromRight (150).withHeight (20).translated (0, -2));
            pitchArea = row;
        }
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
        std::vector<juce::Component*> v { &fileBox, &syncedButton, &loopButton, &groupBox, &gain, &speed, &fadeIn, &fadeOut, &xfade, &headphones,
                                          &kindFile, &kindSeq, &autostartButton, &pitchButton };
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

    void askPitch()
    {
        const auto n = node();
        if (! n.has_value() || slot < 0 || ! PitchRender::available()) return;
        const auto file = n->players[(size_t) slot].file;
        if (file.isEmpty()) return;
        auto& d = MapaDialog::create (this, "Hauteur indépendante de la vitesse"_u8,
                                      "Le Mac calcule un nouveau fichier (Rubber Band) au tempo et à la hauteur choisis, l'ajoute à la bibliothèque "
                                      "et le charge dans ce lecteur, joué ensuite à vitesse 1."_u8);
        d.addTextEditor ("tempo", juce::String (speed.getValue(), 2).replaceCharacter ('.', ','), "Tempo (× 0,25 à 4)"_u8);
        d.addTextEditor ("semis", "0", "Hauteur en demi-tons (−24 à +24)"_u8);
        d.addButton ("Calculer", 1, true);
        d.addButton ("Annuler", 0);
        d.onResult = [this, file, m = mac, s = slot] (MapaDialog& dlg, int r) {
            if (r != 1) return;
            const double tempo = dlg.textEditorContents ("tempo").replaceCharacter (',', '.').getDoubleValue();
            const double semis = dlg.textEditorContents ("semis").replaceCharacter (',', '.').replaceCharacter (0x2212, '-').getDoubleValue();
            renderPitch (m, s, file, tempo > 0 ? tempo : 1.0, semis);
        };
        d.show();
    }

    void renderPitch (const juce::String& m, int s, const juce::String& file, double tempo, double semis)
    {
        juce::File src;
        for (const auto& item : ctx.files.library())
            if (item.name == file) src = item.file;
        if (! src.existsAsFile()) return;
        const auto dst = AudioConvert::libraryFolder().getChildFile (PitchRender::derivedName (file, tempo, semis));
        ctx.nodes.log ("Hauteur indépendante : calcul de « "_u8 + dst.getFileName() + " »…"_u8);
        juce::Component::SafePointer<Editor> safe (this);
        auto* files = &ctx.files;
        auto* nodes = &ctx.nodes;
        juce::Thread::launch ([safe, files, nodes, src, dst, tempo, semis, m, s] {
            const auto err = PitchRender::render (src, dst, tempo, semis);
            juce::MessageManager::callAsync ([safe, files, nodes, dst, err, m, s] {
                if (err.isNotEmpty()) { nodes->log ("Hauteur indépendante : "_u8 + err); return; }
                for (const auto& e : files->addFiles ({ dst })) nodes->log (e);
                for (const auto& n : nodes->snapshot())
                    if (n.mac == m)
                    {
                        auto p = n.players[(size_t) s];
                        p.file = dst.getFileName();
                        p.speed = 1.0f;
                        p.in = p.out = p.loopIn = p.loopOut = 0;
                        nodes->setPlayerSlot (m, s, p);
                    }
                nodes->log ("Hauteur indépendante : « "_u8 + dst.getFileName() + " » chargé ; « Synchroniser » l'enverra à l'oiseau"_u8);
                if (safe != nullptr) safe->reload();
            });
        });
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
    juce::ToggleButton syncedButton, loopButton, headphones, autostartButton;
    juce::TextButton kindFile { "Fichier" }, kindSeq { "Séquence"_u8 }, pitchButton;
    SequenceEditor seqEditor;
    bool seqMode = false;
    bool previewPaused = false;
    juce::Slider gain, speed, fadeIn, fadeOut, xfade;
    TransportButton transport[4] { { TransportIcons::Icon::Play, "Lancer"_u8 }, { TransportIcons::Icon::Pause, "Pause"_u8 },
                                   { TransportIcons::Icon::Rewind, "Retour au début"_u8 }, { TransportIcons::Icon::Stop, "Arrêter"_u8 } };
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
    editor->refreshStep();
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
