#include "ui/NodesView.h"
#include "core/Text.h"

#include "ui/MapaTheme.h"
#include "ui/NodeMenu.h"

using namespace MapaTheme;

namespace
{
enum Col { cName = 1, cMac, cIp, cFw, cState, cRssi, cOffset, cRtt, cCodec, cPsram, cSd, cFile, cSeen };

juce::String stateName (int s)
{
    switch (s)
    {
        case 0: return "repos";
        case 1: return juce::CharPointer_UTF8 ("armé");
        case 2: return "lecture";
        case 3: return "ERREUR";
        default: return "?";
    }
}

juce::String codecName (int c)
{
    switch (c)
    {
        case 1: return "ES8388";
        case 2: return "AC101";
        default: return "aucun";
    }
}
} // namespace

NodesView::NodesView (AppContext& c) : ctx (c)
{
    table.setModel (this);
    table.setRowHeight (24);
    auto& h = table.getHeader();
    h.addColumn ("Nom", cName, 130);
    h.addColumn ("MAC", cMac, 130);
    h.addColumn ("IP", cIp, 140);
    h.addColumn ("Firmware", cFw, 110);
    h.addColumn (juce::CharPointer_UTF8 ("État"), cState, 70);
    h.addColumn ("RSSI", cRssi, 60);
    h.addColumn ("Offset (ms)", cOffset, 110);
    h.addColumn ("RTT (ms)", cRtt, 70);
    h.addColumn ("Codec", cCodec, 70);
    h.addColumn ("PSRAM", cPsram, 70);
    h.addColumn ("SD libre", cSd, 80);
    h.addColumn ("Fichier", cFile, 170);
    h.addColumn ("Vu il y a", cSeen, 80);
    addAndMakeVisible (table);

    identifyButton.onClick = [this] { if (ctx.selectedMac.isNotEmpty()) ctx.nodes.identify (ctx.selectedMac, 3000); };
    renameButton.onClick = [this] { if (ctx.selectedMac.isNotEmpty() && onRenameRequest) onRenameRequest (ctx.selectedMac); };
    forgetButton.onClick = [this] { if (ctx.selectedMac.isNotEmpty()) ctx.nodes.forgetNode (ctx.selectedMac); };
    firmwareButton.setButtonText ("Mettre à jour le firmware…"_u8);
    firmwareButton.setTooltip ("Envoie un firmware (build/mapa_node.bin) à tous les nœuds en ligne, qui redémarrent ensuite"_u8);
    firmwareButton.onClick = [this] { chooseFirmware(); };
    for (auto* b : { &identifyButton, &renameButton, &forgetButton, &firmwareButton })
        addAndMakeVisible (b);

    hint.setText (juce::CharPointer_UTF8 ("Offset = horloge maître − horloge nœud, estimé par le nœud (synchro type NTP, RTT minimal). "
                                          "Double-clic : renommer."),
                  juce::dontSendNotification);
    hint.setColour (juce::Label::textColourId, kHint);
    hint.setFont (juce::FontOptions (11.0f));
    addAndMakeVisible (hint);
    startTimerHz (4);
}

void NodesView::timerCallback()
{
    snap = ctx.nodes.snapshot();
    table.updateContent();
    for (int i = 0; i < (int) snap.size(); ++i)
        if (snap[(size_t) i].mac == ctx.selectedMac && ! table.isRowSelected (i))
            table.selectRow (i, false, true);
    table.repaint();
}

void NodesView::paint (juce::Graphics& g) { g.fillAll (kBg); }

void NodesView::resized()
{
    auto r = getLocalBounds().reduced (8);
    auto bar = r.removeFromBottom (30);
    identifyButton.setBounds (bar.removeFromLeft (100).reduced (2));
    renameButton.setBounds (bar.removeFromLeft (100).reduced (2));
    forgetButton.setBounds (bar.removeFromLeft (100).reduced (2));
    firmwareButton.setBounds (bar.removeFromRight (230).reduced (2));
    hint.setBounds (bar.reduced (8, 0));
    r.removeFromBottom (4);
    table.setBounds (r);
}

int NodesView::getNumRows() { return (int) snap.size(); }

void NodesView::paintRowBackground (juce::Graphics& g, int row, int, int, bool selected)
{
    g.fillAll (selected ? kHandle.withAlpha (0.12f) : (row % 2 ? kBg : kPanel.withAlpha (0.5f)));
}

void NodesView::paintCell (juce::Graphics& g, int row, int col, int w, int h, bool)
{
    if (row < 0 || row >= (int) snap.size())
        return;
    const auto& n = snap[(size_t) row];
    const double now = juce::Time::getMillisecondCounterHiRes();
    const bool online = n.isOnline (now, ctx.nodes.timeoutMs());
    juce::String s;
    juce::Colour c = online ? kText : kTextMuted;

    switch (col)
    {
        case cName:
            g.setColour (n.colour);
            g.fillEllipse (4.0f, (float) h / 2 - 5, 10, 10);
            s = n.displayName();
            break;
        case cMac: s = n.mac; break;
        case cIp: s = n.ip.isNotEmpty() ? n.ip + ":" + juce::String (n.port) : "-"; break;
        case cFw:
        {
            const auto t = ctx.files.otaTransfer (n.mac);
            using TS = FileSyncService::TransferState;
            if (t.state == TS::Queued) { s = "MàJ en attente"_u8; c = kCyan; }
            else if (t.state == TS::Running) { s = "MàJ "_u8 + juce::String (t.total > 0 ? (int) (100 * t.sent / t.total) : 0) + " %"; c = kCyan; }
            else if (t.state == TS::Failed && juce::Time::getMillisecondCounterHiRes() - t.endMs < 60000) { s = "MàJ : "_u8 + t.message; c = kRed; }
            else if (t.state == TS::Done && juce::Time::getMillisecondCounterHiRes() - t.endMs < 20000) { s = "redémarrage…"_u8; c = kGreen; }
            else s = n.fw;
            break;
        }
        case cState:
            s = online ? stateName (n.state) : "hors ligne";
            c = ! online ? kRed : (n.state == 2 ? kGreen : (n.state == 3 ? kRed : kText));
            break;
        case cRssi:
            s = online ? juce::String (n.rssi) : "-";
            if (online && n.rssi < -75) c = kAmber;
            break;
        case cOffset: s = n.everSeen ? juce::String ((double) n.offsetUs / 1000.0, 3) : "-"; break;
        case cRtt:
            s = n.everSeen ? juce::String (n.rttUs / 1000.0, 2) : "-";
            if (n.rttUs > 20000) c = kAmber;
            break;
        case cCodec:
            s = n.everSeen ? codecName (n.codec) : "-";
            if (n.everSeen && n.codec == 0) c = kAmber;
            break;
        case cPsram: s = n.everSeen ? (n.psramKb > 0 ? juce::String (n.psramKb / 1024) + " Mo" : "aucune") : "-"; break;
        case cSd: s = n.everSeen ? (n.sdFreeMb >= 0 ? juce::String (n.sdFreeMb) + " Mo" : "pas de SD") : "-"; break;
        case cFile: s = n.file.isNotEmpty() ? n.file : (n.defaultFile.isNotEmpty() ? n.defaultFile + juce::String (" (défaut)"_u8) : "-"); break;
        case cSeen: s = n.everSeen ? juce::String ((now - n.lastSeenMs) / 1000.0, 1) + " s" : "jamais"; break;
        default: break;
    }
    g.setColour (c);
    g.setFont (juce::FontOptions (12.0f));
    g.drawText (s, col == cName ? 20 : 4, 0, w - (col == cName ? 24 : 8), h, juce::Justification::centredLeft, true);
}

void NodesView::cellClicked (int row, int, const juce::MouseEvent& e)
{
    if (row < 0 || row >= (int) snap.size())
        return;
    ctx.selectedMac = snap[(size_t) row].mac;
    if (! e.mods.isPopupMenu())
        return;
    const auto info = snap[(size_t) row];
    juce::PopupMenu m;
    m.addItem (1, "Identifier (LED + arpège)"_u8);
    m.addItem (2, "Renommer…"_u8);
    m.addSubMenu ("Sortie audio", NodeMenu::audioOutMenu (info));
    m.addSubMenu ("Diagnostic audio", NodeMenu::diagMenu());
    m.showMenuAsync (juce::PopupMenu::Options(), [this, info] (int r) {
        if (NodeMenu::handle (ctx, info, r)) return;
        if (r == 1) ctx.nodes.identify (info.mac, 3000);
        if (r == 2 && onRenameRequest) onRenameRequest (info.mac);
    });
}

void NodesView::cellDoubleClicked (int row, int, const juce::MouseEvent&)
{
    if (row >= 0 && row < (int) snap.size() && onRenameRequest)
        onRenameRequest (snap[(size_t) row].mac);
}

void NodesView::selectedRowsChanged (int lastRow)
{
    if (lastRow >= 0 && lastRow < (int) snap.size())
        ctx.selectedMac = snap[(size_t) lastRow].mac;
}

void NodesView::chooseFirmware()
{
    // dossier par défaut : firmware/node/build du dépôt, retrouvé depuis l'emplacement de l'app
    auto start = juce::File::getSpecialLocation (juce::File::currentApplicationFile);
    for (int i = 0; i < 5; ++i) // MAPA Master.app → Release → artefacts → build → app → dépôt
        start = start.getParentDirectory();
    auto buildDir = start.getChildFile ("firmware/node/build");
    chooser = std::make_unique<juce::FileChooser> ("Firmware MAPA (.bin)",
                                                   buildDir.isDirectory() ? buildDir.getChildFile ("mapa_node.bin") : juce::File(),
                                                   "*.bin");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& fc) {
                              const auto bin = fc.getResult();
                              if (bin == juce::File())
                                  return;
                              if (const auto err = FileSyncService::checkFirmwareImage (bin); err.isNotEmpty())
                              {
                                  juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                                          "Firmware", err);
                                  return;
                              }
                              int online = 0;
                              for (auto& n : snap)
                                  if (n.isOnline (juce::Time::getMillisecondCounterHiRes(), ctx.nodes.timeoutMs()))
                                      ++online;
                              const auto opts = juce::MessageBoxOptions()
                                                    .withIconType (juce::MessageBoxIconType::QuestionIcon)
                                                    .withTitle ("Mettre à jour le firmware"_u8)
                                                    .withMessage (bin.getFileName() + " ("
                                                                  + juce::String ((double) bin.getSize() / 1.0e6, 2) + " Mo, "
                                                                  + bin.getLastModificationTime().toString (true, true, false)
                                                                  + ")\n\nEnvoyer à " + juce::String (online)
                                                                  + " nœud(s) en ligne ? La lecture s'arrête et chaque nœud redémarre."_u8)
                                                    .withButton ("Mettre à jour"_u8)
                                                    .withButton ("Annuler");
                              juce::AlertWindow::showAsync (opts, [this, bin] (int r) {
                                  if (r == 1)
                                      ctx.files.updateFirmware (bin);
                              });
                          });
}
