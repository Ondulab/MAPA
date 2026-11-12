#pragma once

#include <JuceHeader.h>

#include "core/AppContext.h"
#include "core/Text.h"

/** Sous-menu « Sortie audio » d'un nœud (plan et tableau des nœuds). Ids 300..399. */
namespace NodeMenu
{
inline juce::PopupMenu audioOutMenu (const NodeInfo& n)
{
    juce::PopupMenu m;
    m.addSectionHeader ("Ampli HP intégré (borniers HP de la carte)");
    m.addItem (300, "Ampli HP : activé", true, n.paOn);
    m.addItem (301, "Ampli HP : coupé (casque / ligne / enceinte active)"_u8, true, ! n.paOn);
    m.addSectionHeader ("Sorties du codec");
    m.addItem (310, "Casque/ligne + HP", true, n.outRoute == 0);
    m.addItem (311, "Casque/ligne seulement (jack)", true, n.outRoute == 1);
    m.addItem (312, "HP seulement (borniers)", true, n.outRoute == 2);
    m.addSectionHeader ("Volume analogique du codec");
    for (int db : { 0, -6, -12, -18, -24 })
        m.addItem (330 - db, juce::String (db) + " dB" + (db == 0 ? " (nominal)" : ""), true, n.outVolDb == db);
    return m;
}

/** Sous-menu « Diagnostic audio » : signaux de test générés par le nœud. Ids 400..499. */
inline juce::PopupMenu diagMenu()
{
    juce::PopupMenu m;
    m.addSectionHeader ("Signal de test (remplace la lecture)");
    m.addItem (401, "Sinus 1 kHz, -20 dBFS");
    m.addItem (402, "Sinus 1 kHz, -60 dBFS");
    m.addItem (403, "1 LSB continu (presque silence, mais non nul)");
    m.addItem (400, "Arrêter le signal de test"_u8);
    m.addSectionHeader ("Horloge audio I2S");
    m.addItem (410, "Horloge APLL (actuelle par défaut)");
    m.addItem (411, "Horloge PLL standard");
    m.addSectionHeader ("Codec ES8388 (essais à chaud)");
    m.addItem (436, "DAC : mots de 16 bits (défaut)"_u8);
    m.addItem (437, "DAC : mots de 24 bits");
    m.addItem (432, "LRCK du DAC séparé (DACCONTROL21 = 0x00)"_u8);
    m.addItem (433, "LRCK commun ADC/DAC (0x80, défaut)"_u8);
    m.addItem (434, "ADC coupé (ADCPOWER = 0xFF)"_u8);
    m.addItem (435, "ADC alimenté (0x09, défaut)"_u8);
    m.addSeparator();
    m.addItem (420, "Réinitialiser le codec");
    return m;
}

/** Applique un choix des sous-menus ; retourne true si l'id leur appartenait. */
inline bool handle (AppContext& ctx, const NodeInfo& n, int id)
{
    switch (id)
    {
        case 400: ctx.nodes.sendDiag (n.mac, "tone", 0); return true;
        case 401: ctx.nodes.sendDiag (n.mac, "tone", -20); return true;
        case 402: ctx.nodes.sendDiag (n.mac, "tone", -60); return true;
        case 403: ctx.nodes.sendDiag (n.mac, "lsb", 0); return true;
        case 410: ctx.nodes.sendDiag (n.mac, "clk", 1); return true;
        case 411: ctx.nodes.sendDiag (n.mac, "clk", 0); return true;
        case 420: ctx.nodes.sendDiag (n.mac, "codec", 0); return true;
        case 436: ctx.nodes.sendDiag (n.mac, "reg", (0x17 << 8) | 0x18); return true;
        case 437: ctx.nodes.sendDiag (n.mac, "reg", (0x17 << 8) | 0x00); return true;
        case 432: ctx.nodes.sendDiag (n.mac, "reg", (0x2B << 8) | 0x00); return true;
        case 433: ctx.nodes.sendDiag (n.mac, "reg", (0x2B << 8) | 0x80); return true;
        case 434: ctx.nodes.sendDiag (n.mac, "reg", (0x03 << 8) | 0xFF); return true;
        case 435: ctx.nodes.sendDiag (n.mac, "reg", (0x03 << 8) | 0x09); return true;
        default: break;
    }
    if (id == 300 || id == 301) { ctx.nodes.setAudioOut (n.mac, id == 300, n.outRoute, n.outVolDb); return true; }
    if (id >= 310 && id <= 312) { ctx.nodes.setAudioOut (n.mac, n.paOn, id - 310, n.outVolDb); return true; }
    if (id >= 330 && id <= 354) { ctx.nodes.setAudioOut (n.mac, n.paOn, n.outRoute, 330 - id); return true; }
    return false;
}
} // namespace NodeMenu
