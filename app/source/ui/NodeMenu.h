#pragma once

#include <JuceHeader.h>

#include "core/AppContext.h"
#include "core/Text.h"
#include "ui/MapaDialog.h"
#include "ui/MapaTheme.h"

/**
 * Menu commun d'un oiseau : le plan, l'onglet Oiseaux et la tranche du mixer affichent les mêmes entrées,
 * dans le même ordre, avec les mêmes mots. Les faders et boutons gardent leur propre menu MIDI (MidiControls).
 */
namespace NodeMenu
{
enum Ids { kIdentify = 1, kRename = 2, kColourFirst = 100, kEffects = 400, kSelectMidi = 500, kClearSelectMidi = 501, kForget = 600, kCardFirst = 700 };

struct Options
{
    bool colour = true;
    bool forget = true;
};

/** Sous-menu « Sortie audio ». Ids 300..354. */
inline juce::PopupMenu audioOutMenu (const NodeInfo& n)
{
    juce::PopupMenu m;
    // choix laissé à l'utilisateur quelle que soit la sortie (en jack seul, le découpage de l'ampli peut s'entendre au casque)
    m.addSectionHeader ("Ampli HP intégré"_u8);
    m.addItem (300, "Ampli HP activé"_u8, true, n.paOn);
    m.addItem (301, "Ampli HP coupé"_u8, true, ! n.paOn);
    m.addSectionHeader ("Sorties");
    m.addItem (310, "Jack et borniers HP", true, n.outRoute == 0);
    m.addItem (311, "Jack seulement", true, n.outRoute == 1);
    m.addItem (312, "Borniers HP seulement", true, n.outRoute == 2);
    m.addSectionHeader ("Niveau de sortie");
    m.addItem (327, "+3 dB", true, n.outVolDb == 3);
    for (int db : { 0, -6, -12, -18, -24 })
        m.addItem (330 - db, juce::String (db) + " dB", true, n.outVolDb == db);
    return m;
}

inline juce::PopupMenu build (AppContext& ctx, const NodeInfo& n, Options o = {})
{
    juce::PopupMenu m;
    m.addItem (kIdentify, "Identifier");
    m.addItem (kRename, "Renommer…"_u8);
    if (o.colour)
    {
        juce::PopupMenu colours;
        for (int i = 0; i < 12; ++i)
            colours.addColouredItem (kColourFirst + i, "Couleur " + juce::String (i + 1), MapaTheme::nodePalette (i), true, n.colour == MapaTheme::nodePalette (i));
        m.addSubMenu ("Couleur", colours);
    }
    m.addSubMenu ("Sortie audio", audioOutMenu (n));
    m.addItem (kEffects, "Effets…"_u8);
    {
        // rôle ↔ carte : associer un rôle prévu, ou remplacer une carte en panne (plan 0.3, E2, E30)
        juce::PopupMenu cards;
        const auto snap = ctx.nodes.snapshot();
        const double now = juce::Time::getMillisecondCounterHiRes();
        for (int i = 0; i < (int) snap.size(); ++i)
        {
            const auto& c = snap[(size_t) i];
            if (c.mac == n.mac || c.isVirtual()) continue;
            cards.addItem (kCardFirst + i, c.displayName() + " · " + c.mac.getLastCharacters (8)
                           + (c.isOnline (now, ctx.nodes.timeoutMs()) ? juce::String() : " (hors ligne)"_u8));
        }
        m.addSubMenu (n.isVirtual() ? "Associer à la carte"_u8 : "Remplacer la carte par"_u8, cards, cards.getNumItems() > 0);
    }
    m.addSeparator();
    const auto desc = ctx.midi.describe ({ MidiLearn::Target::SelectNode, n.mac });
    m.addItem (kSelectMidi, "Sélectionner par MIDI…"_u8 + (desc.isNotEmpty() ? "  [" + desc + "]" : juce::String()));
    m.addItem (kClearSelectMidi, "Supprimer la sélection MIDI"_u8, desc.isNotEmpty());
    if (o.forget)
    {
        m.addSeparator();
        m.addItem (kForget, "Oublier…"_u8);
    }
    return m;
}

/** Applique un choix ; `parent` sert à la confirmation d'Oublier. Retourne true si l'id appartient au menu. */
inline bool handle (AppContext& ctx, const NodeInfo& n, int id, juce::Component* parent)
{
    if (id == kIdentify) { ctx.nodes.identify (n.mac, 3000); return true; }
    if (id == kRename) { if (ctx.onRenameRequest) ctx.onRenameRequest (n.mac); return true; }
    if (id >= kColourFirst && id < kColourFirst + 12) { ctx.nodes.setColour (n.mac, MapaTheme::nodePalette (id - kColourFirst)); return true; }
    if (id == kEffects) { if (ctx.onEffectsRequest) ctx.onEffectsRequest (n.mac); return true; }
    if (id == kSelectMidi) { ctx.midi.startLearn ({ MidiLearn::Target::SelectNode, n.mac }); return true; }
    if (id == kClearSelectMidi) { ctx.midi.clear ({ MidiLearn::Target::SelectNode, n.mac }); return true; }
    if (id >= kCardFirst && id < kCardFirst + 200)
    {
        const auto snap = ctx.nodes.snapshot();
        const int i = id - kCardFirst;
        if (i < 0 || i >= (int) snap.size()) return true;
        const auto card = snap[(size_t) i];
        const auto role = n.mac;
        auto onAssign = ctx.onAssignCard;
        MapaDialog::confirm (parent, "« "_u8 + n.displayName() + " » sur la carte « "_u8 + card.displayName() + " » ?"_u8,
                             "Le rôle garde sa place, ses lecteurs, ses effets, ses cues et ses affectations MIDI ; il reprend l’identité réseau de la carte. "
                             "Les réglages propres de « "_u8 + card.displayName() + " » sont abandonnés."_u8,
                             "Associer", [onAssign, role, mac = card.mac] (bool ok) { if (ok && onAssign) onAssign (role, mac); });
        return true;
    }
    if (id == kForget)
    {
        auto& nodes = ctx.nodes;
        const auto mac = n.mac;
        MapaDialog::confirm (parent, "Oublier « "_u8 + n.displayName() + " » ?"_u8,
                             "Sa position, sa couleur, son fichier et ses effets sont retirés de la session. S’il est allumé, il réapparaîtra comme un nouvel oiseau."_u8,
                             "Oublier", [&nodes, mac] (bool ok) { if (ok) nodes.forgetNode (mac); });
        return true;
    }
    if (id == 300 || id == 301) { ctx.nodes.setAudioOut (n.mac, id == 300, n.outRoute, n.outVolDb); return true; }
    if (id >= 310 && id <= 312) { ctx.nodes.setAudioOut (n.mac, n.paOn, id - 310, n.outVolDb); return true; }
    if (id == 327 || (id >= 330 && id <= 354)) { ctx.nodes.setAudioOut (n.mac, n.paOn, n.outRoute, 330 - id); return true; }
    return false;
}

/** Affiche le menu commun (ancré sur `anchor` s'il est donné) et applique le choix. */
inline void show (AppContext& ctx, const NodeInfo& n, juce::Component* parent, Options o = {}, juce::Component* anchor = nullptr)
{
    auto opts = juce::PopupMenu::Options();
    if (anchor != nullptr) opts = opts.withTargetComponent (anchor);
    build (ctx, n, o).showMenuAsync (opts, [&ctx, n, parent] (int r) { handle (ctx, n, r, parent); });
}
} // namespace NodeMenu
