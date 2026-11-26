#include "ui/NodesView.h"
#include "core/Format.h"
#include "core/Text.h"
#include "files/HttpClient.h"

#include "ui/EmptyState.h"
#include "ui/MapaDialog.h"
#include "ui/MapaTheme.h"
#include "ui/NodeMenu.h"
#include "ui/UsbPanel.h"
#include "nodes/FirmwareBundle.h"
#include "update/UpdateLogic.h"

using namespace MapaTheme;
using FS = FileSyncService;

namespace
{
// l'essentiel d'abord (préparer le concert), le diagnostic derrière « Détails techniques »
enum Col { cName = 1, cState, cOnSd, cTransfer, cSd, cFw, cIp, cRssi, cRtt, cOffset, cCodec, cPsram, cMac, cSeen };
constexpr int kDetailCols[] { cIp, cRssi, cRtt, cOffset, cCodec, cPsram, cMac, cSeen };

juce::String stateName (int s)
{
    switch (s)
    {
        case 0: return "repos";
        case 1: return "armé"_u8;
        case 2: return "lecture";
        case 3: return "erreur";
        default: return "?";
    }
}

/** firmware/node/build du dépôt, retrouvé depuis l'emplacement de l'app. */
juce::File repoBuildDir()
{
    auto start = juce::File::getSpecialLocation (juce::File::currentApplicationFile);
    for (int i = 0; i < 5; ++i) // MAPA Master.app → Release → artefacts → build → app → dépôt
        start = start.getParentDirectory();
    return start.getChildFile ("firmware/node/build");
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

// --- bibliothèque de la session ---------------------------------------------------------------
class NodesView::LibraryModel : public juce::TableListBoxModel
{
public:
    explicit LibraryModel (AppContext& c) : ctx (c) {}
    std::vector<FS::LibraryItem> items;
    std::map<juce::String, int> onBirds; // nom -> oiseaux dont la SD a le fichier (taille identique)
    int birdsKnown = 0;                  // oiseaux en ligne dont la liste SD est connue

    int getNumRows() override { return (int) items.size(); }
    void paintRowBackground (juce::Graphics& g, int row, int, int, bool sel) override
    {
        g.fillAll (sel ? kHandle.withAlpha (0.12f) : (row % 2 ? kBg : kPanel.withAlpha (0.5f)));
    }
    void paintCell (juce::Graphics& g, int row, int col, int w, int h, bool) override
    {
        if (row >= (int) items.size()) return;
        const auto& it = items[(size_t) row];
        g.setFont (juce::FontOptions (kFontLabel));
        if (col == 4)
        {
            const int n = onBirds.count (it.name) ? onBirds.at (it.name) : 0;
            g.setColour (birdsKnown == 0 || ! it.valid ? kTextMuted : n < birdsKnown ? kAmber : kText);
            g.drawText (birdsKnown == 0 || ! it.valid ? juce::String ("-") : juce::String (n) + "/" + juce::String (birdsKnown),
                        6, 0, w - 10, h, juce::Justification::centredLeft, true);
            return;
        }
        g.setColour (it.file.existsAsFile() ? (it.valid ? kText : kAmber) : kRed);
        const juce::String s = col == 1 ? it.name : col == 2 ? it.format : Format::bytes (it.size);
        g.drawText (it.file.existsAsFile() || col != 1 ? s : s + " (introuvable)", 6, 0, w - 10, h, juce::Justification::centredLeft, true);
    }
    juce::String getCellTooltip (int row, int col) override
    {
        if (row >= (int) items.size()) return {};
        if (col == 4) return "Oiseaux en ligne dont la carte SD contient ce fichier (même taille) ; « Synchroniser les SD » complète les autres"_u8;
        return items[(size_t) row].file.getFullPathName();
    }
    void deleteKeyPressed (int row) override
    {
        if (row < (int) items.size()) { ctx.files.removeFromLibrary (items[(size_t) row].name); ctx.nodes.markDirty(); }
    }

private:
    AppContext& ctx;
};

// --- vue ----------------------------------------------------------------------------------------
NodesView::NodesView (AppContext& c) : ctx (c)
{
    table.setModel (this);
    table.setRowHeight (kRowH);
    auto& h = table.getHeader();
    h.addColumn ("Oiseau", cName, 140);
    h.addColumn ("État"_u8, cState, 80);
    h.addColumn ("Bibliothèque sur la SD"_u8, cOnSd, 200);
    h.addColumn ("Transfert", cTransfer, 160);
    h.addColumn ("SD libre", cSd, 80);
    h.addColumn ("Firmware", cFw, 120);
    h.addColumn ("IP", cIp, 140);
    h.addColumn ("RSSI", cRssi, 60);
    h.addColumn ("RTT (ms)", cRtt, 75);
    h.addColumn ("Décalage (ms)"_u8, cOffset, 110);
    h.addColumn ("Codec", cCodec, 70);
    h.addColumn ("PSRAM", cPsram, 70);
    h.addColumn ("MAC", cMac, 135);
    h.addColumn ("Vu il y a", cSeen, 80);
    addAndMakeVisible (table);
    showDetails (false);

    libModel = std::make_unique<LibraryModel> (ctx);
    libTable.setModel (libModel.get());
    libTable.setRowHeight (24);
    libTable.getHeader().addColumn ("Fichier", 1, 170);
    libTable.getHeader().addColumn ("Format", 2, 120);
    libTable.getHeader().addColumn ("Taille", 3, 70);
    libTable.getHeader().addColumn ("Oiseaux", 4, 60);
    libTable.setMultipleSelectionEnabled (true);
    libTable.getHeader().setStretchToFitActive (true);
    addAndMakeVisible (libTable);

    for (auto* l : { &libTitle, &birdsTitle })
    {
        l->setFont (juce::FontOptions (kFontLabel, juce::Font::bold));
        l->setColour (juce::Label::textColourId, kText);
        addAndMakeVisible (l);
    }
    libTitle.setText ("Bibliothèque de la session"_u8, juce::dontSendNotification);
    birdsTitle.setText ("Oiseaux"_u8, juce::dontSendNotification);

    addButton.onClick = [this] { chooseFiles(); };
    removeButton.onClick = [this] {
        const auto rows = libTable.getSelectedRows();
        juce::StringArray names;
        for (int i = 0; i < rows.size(); ++i)
            if (rows[i] < (int) libModel->items.size()) names.add (libModel->items[(size_t) rows[i]].name);
        for (auto& n : names) ctx.files.removeFromLibrary (n);
        ctx.nodes.markDirty();
    };
    syncButton.setColour (juce::TextButton::buttonColourId, kCyan.withAlpha (0.2f));
    syncButton.setTooltip ("Copie toute la bibliothèque de la session sur la carte SD de chaque oiseau en ligne, seulement les fichiers qui manquent ou ont changé (oiseaux au repos). Les fichiers des autres sessions restent sur la SD."_u8);
    cardButton.setTooltip ("Écrit sur une carte SD branchée au Mac la bibliothèque, les lecteurs et la partition de l’oiseau sélectionné"_u8);
    cardButton.onClick = [this] { exportCard(); };
    planButton.setTooltip ("Ajoute un rôle d’oiseau sans carte : on le place, on lui donne lecteurs et montage, puis on l’associe à une carte sur place (menu de l’oiseau)"_u8);
    planButton.onClick = [this] {
        int count = 1;
        for (const auto& n : ctx.nodes.snapshot()) count += n.isVirtual() ? 1 : 0;
        ctx.selectedMac = ctx.nodes.addVirtualRole ("Oiseau prévu "_u8 + juce::String (count));
    };
    syncButton.onClick = [this] { ctx.files.syncAll(); };
    cancelButton.onClick = [this] { ctx.files.cancelAll(); };
    detailsButton.setTooltip ("Afficher l’adresse, la qualité du lien et le matériel de chaque oiseau"_u8);
    detailsButton.onClick = [this] { showDetails (detailsButton.getToggleState()); };

    identifyButton.onClick = [this] { if (auto n = selected()) ctx.nodes.identify (n->mac, 3000); };
    renameButton.onClick = [this] { if (auto n = selected()) if (ctx.onRenameRequest) ctx.onRenameRequest (n->mac); };
    forgetButton.onClick = [this] { if (auto n = selected()) NodeMenu::handle (ctx, *n, NodeMenu::kForget, this); };
    identifyButton.setTooltip ("LED et arpège sur l’oiseau sélectionné"_u8);
    firmwareButton.setButtonText ("Mettre à jour le firmware…"_u8);
    firmwareButton.setTooltip ("Firmware intégré à l’app ou fichier .bin, envoyé en Wi-Fi ; les oiseaux redémarrent"_u8);
    firmwareButton.onClick = [this] { chooseFirmware(); };
    embeddedBin = FirmwareBundle::embeddedAppImage();
    embeddedFw = FirmwareBundle::readAppVersion (embeddedBin);
    if (embeddedFw.isEmpty()) embeddedBin = juce::File();
    wifiButton.setButtonText ("Réseau Wi-Fi…"_u8);
    wifiButton.setTooltip ("Change le réseau Wi-Fi d’un oiseau ou de tous les oiseaux en ligne"_u8);
    wifiButton.onClick = [this] { configureWifi(); };
    usbButton.setButtonText ("Flasher par USB…"_u8);
    usbButton.setTooltip ("Installe le firmware et règle le Wi-Fi d’un oiseau branché en USB"_u8);
    usbButton.onClick = [this] { flashUsb(); };
    for (auto* b : { &addButton, &removeButton, &syncButton, &cancelButton, &identifyButton, &renameButton, &forgetButton, &cardButton, &planButton, &firmwareButton, &wifiButton, &usbButton })
        addAndMakeVisible (b);
    addAndMakeVisible (detailsButton);

    hint.setText ("Glissez des WAV dans la bibliothèque : « Synchroniser les SD » les copie sur chaque oiseau, sans effacer les autres fichiers · double-clic sur un nom : renommer · sur l’état SD : synchroniser cet oiseau"_u8, juce::dontSendNotification);
    hint.setColour (juce::Label::textColourId, kHint);
    hint.setFont (juce::FontOptions (kFontSmall));
    addAndMakeVisible (hint);
    startTimerHz (4);
}

NodesView::~NodesView()
{
    table.setModel (nullptr);
    libTable.setModel (nullptr);
}

void NodesView::showDetails (bool show)
{
    for (int id : kDetailCols) table.getHeader().setColumnVisible (id, show);
    table.getHeader().setStretchToFitActive (! show); // sans détails, tout tient dans la largeur ; avec, défilement horizontal
    if (! show) table.getHeader().resizeAllColumnsToFit (table.getVisibleContentWidth());
}

std::optional<NodeInfo> NodesView::selected() const
{
    for (const auto& n : snap)
        if (n.mac == ctx.selectedMac)
            return n;
    return std::nullopt;
}

void NodesView::timerCallback()
{
    snap = ctx.nodes.snapshot();
    libModel->items = ctx.files.library();
    {
        // présence de chaque fichier de la bibliothèque sur les oiseaux en ligne (dernière liste SD)
        const double now = juce::Time::getMillisecondCounterHiRes();
        libModel->onBirds.clear();
        libModel->birdsKnown = 0;
        for (const auto& n : snap)
        {
            if (n.isVirtual() || ! n.isOnline (now, ctx.nodes.timeoutMs())) continue;
            const auto l = ctx.files.listing (n.mac);
            if (! l.ok) continue;
            ++libModel->birdsKnown;
            for (const auto& it : libModel->items)
                if (auto f = l.files.find (it.name); f != l.files.end() && f->second == it.size)
                    ++libModel->onBirds[it.name];
        }
    }
    table.updateContent();
    libTable.updateContent();
    for (int i = 0; i < (int) snap.size(); ++i)
        if (snap[(size_t) i].mac == ctx.selectedMac && ! table.isRowSelected (i))
            table.selectRow (i, false, true);
    const bool any = selected().has_value();
    for (auto* b : { &identifyButton, &renameButton, &forgetButton }) b->setEnabled (any);
    cancelButton.setEnabled (ctx.files.isBusy());
    {
        const int older = olderBirds().size();
        const auto text = older > 0 ? "Mettre à jour le firmware ("_u8 + juce::String (older) + ")…"_u8 : "Mettre à jour le firmware…"_u8;
        if (firmwareButton.getButtonText() != text)
        {
            firmwareButton.setButtonText (text);
            if (older > 0) firmwareButton.setColour (juce::TextButton::buttonColourId, kAmber.withAlpha (.25f));
            else firmwareButton.removeColour (juce::TextButton::buttonColourId);
            resized();
        }
    }
    table.repaint();
    libTable.repaint();
}

void NodesView::paint (juce::Graphics& g) { g.fillAll (kBg); }

void NodesView::paintOverChildren (juce::Graphics& g)
{
    if (snap.empty())
        EmptyState::draw (g, table.getBounds(), "Aucun oiseau connu"_u8,
                          "Allumez un oiseau déjà configuré sur le réseau Wi-Fi, ou branchez une carte en USB (Flasher par USB…)."_u8);
    if (libModel->items.empty())
        EmptyState::draw (g, libTable.getBounds(), "Bibliothèque vide"_u8, "Glissez des WAV ici ou cliquez sur Ajouter des fichiers…"_u8);
    if (dragOver)
    {
        g.setColour (kHandle.withAlpha (0.08f));
        g.fillRect (libTable.getBounds());
        g.setColour (kHandle);
        g.drawRect (libTable.getBounds(), 2);
    }
}

void NodesView::resized()
{
    auto textW = [] (const juce::Button& b, float extra) { return (int) std::ceil (juce::GlyphArrangement::getStringWidth (juce::FontOptions (kFontButton), b.getButtonText())) + (int) extra; };
    auto r = getLocalBounds().reduced (kPad);
    auto top = r.removeFromTop (kControlH + 4);
    for (auto* b : { &addButton, &removeButton }) { b->setBounds (top.removeFromLeft (textW (*b, 2 * kHPad + 4)).reduced (0, 2)); top.removeFromLeft (kGap); }
    top.removeFromLeft (16);
    for (auto* b : { &syncButton, &cancelButton }) { b->setBounds (top.removeFromLeft (textW (*b, 2 * kHPad + 4)).reduced (0, 2)); top.removeFromLeft (kGap); }
    detailsButton.setBounds (top.removeFromRight (textW (detailsButton, 34)));
    r.removeFromTop (kGap);

    auto bar = r.removeFromBottom (kControlH + 4);
    for (auto* b : { &identifyButton, &renameButton, &forgetButton, &cardButton, &planButton }) { b->setBounds (bar.removeFromLeft (textW (*b, 2 * kHPad + 4)).reduced (0, 2)); bar.removeFromLeft (kGap); }
    for (auto* b : { &firmwareButton, &wifiButton, &usbButton }) { b->setBounds (bar.removeFromRight (textW (*b, 2 * kHPad + 4)).reduced (0, 2)); bar.removeFromRight (kGap); }
    hint.setBounds (r.removeFromBottom (20));
    r.removeFromBottom (4);

    auto left = r.removeFromLeft (juce::jlimit (300, 400, r.getWidth() * 3 / 10));
    r.removeFromLeft (10);
    libTitle.setBounds (left.removeFromTop (22));
    libTable.setBounds (left);
    birdsTitle.setBounds (r.removeFromTop (22));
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
            g.setColour (n.colour.withAlpha (online ? 1.0f : 0.4f));
            g.fillEllipse (4.0f, (float) h / 2 - 5, 10, 10);
            s = n.displayName();
            break;
        case cMac: s = n.mac; break;
        case cIp: s = n.ip.isNotEmpty() ? n.ip + ":" + juce::String (n.port) : "-"; break;
        case cFw:
        {
            const auto t = ctx.files.otaTransfer (n.mac);
            using TS = FileSyncService::TransferState;
            const double sinceEnd = now - t.endMs;
            if (t.state == TS::Queued) { s = "mise à jour en attente"_u8; c = kCyan; }
            else if (t.state == TS::Running) { s = "mise à jour "_u8 + juce::String (t.total > 0 ? (int) (100 * t.sent / t.total) : 0) + " %"; c = kCyan; }
            else if (t.state == TS::Failed && sinceEnd < 60000) { s = "échec : "_u8 + t.message; c = kRed; }
            else if (t.state == TS::Done && sinceEnd < 20000) { s = "redémarrage…"_u8; c = kGreen; }
            else
            {
                s = n.fw;
                const auto v = UpdateLogic::leadingVersion (n.fw);
                if (embeddedFw.isNotEmpty() && UpdateLogic::isNewer (embeddedFw, v)) { s = n.fw + " → "_u8 + embeddedFw + " disponible"; c = kAmber; }
            }
            break;
        }
        case cState:
            s = online ? stateName (n.state) : "hors ligne";
            c = ! online ? kTextMuted : (n.state == 2 ? kGreen : (n.state == 3 ? kRed : kText));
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
        case cSd: s = n.everSeen ? (n.sdFreeMb >= 0 ? Format::megabytes (n.sdFreeMb) : juce::String ("pas de SD")) : "-"; c = kTextMuted; break;
        case cSeen: s = n.everSeen ? juce::String ((now - n.lastSeenMs) / 1000.0, 1) + " s" : "jamais"; break;
        case cOnSd:
        {
            const auto sd = ctx.files.sdSummary (n.mac);
            c = kTextMuted;
            if (n.isVirtual()) s = "-";
            else if (! online) s = "hors ligne";
            else if (! sd.known) s = "lecture de la SD…"_u8;
            else if (sd.total == 0) s = "bibliothèque vide"_u8;
            else if (sd.present == sd.total) { s = "complète ("_u8 + juce::String (sd.total) + "/" + juce::String (sd.total) + ")"; c = kText; }
            else
            {
                s = juce::String (sd.present) + "/" + juce::String (sd.total) + " · " + juce::String (sd.total - sd.present) + " à envoyer"_u8;
                c = kAmber;
                if (sd.roomShort()) { s = juce::String (sd.present) + "/" + juce::String (sd.total) + " · place insuffisante"_u8; c = kRed; }
            }
            break;
        }
        case cTransfer:
        {
            const auto t = ctx.files.transfer (n.mac);
            if (t.state == FS::TransferState::None) return;
            auto bar = juce::Rectangle<int> (0, 0, w, h).reduced (6, 0).withSizeKeepingCentre (w - 12, 14).toFloat();
            g.setColour (kSurface);
            g.fillRoundedRectangle (bar, 3.0f);
            const float frac = t.total > 0 ? (float) t.sent / (float) t.total : 0.0f;
            g.setColour ((t.state == FS::TransferState::Failed ? kRed : t.state == FS::TransferState::Done ? kGreen : kCyan).withAlpha (0.6f));
            g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * frac), 3.0f);
            juce::String label;
            switch (t.state)
            {
                case FS::TransferState::Queued: label = "en attente"; break;
                case FS::TransferState::Running:
                {
                    const double secs = (now - t.startMs) / 1000.0;
                    const double rate = secs > 0.5 ? (double) t.sent / 1.0e6 / secs : 0.0;
                    label = t.message;
                    if (t.sent > 0 && t.sent < t.total)
                        label = juce::String ((int) (frac * 100)) + " %" + (rate > 0 ? "  ·  "_u8 + juce::String (rate, 2) + " Mo/s"_u8 : juce::String());
                    break;
                }
                case FS::TransferState::Done: label = "OK  ·  "_u8 + t.message; break;
                case FS::TransferState::Failed: label = t.message; break;
                case FS::TransferState::None: break;
            }
            g.setColour (kText);
            g.setFont (juce::FontOptions (kFontSmall));
            g.drawText (label, bar.toNearestInt().reduced (4, 0), juce::Justification::centred, true);
            return;
        }
        default: return;
    }
    g.setColour (c);
    g.setFont (col == cMac || col == cIp ? monoFont (kFontMono) : juce::FontOptions (kFontLabel));
    g.drawText (s, col == cName ? 20 : 4, 0, w - (col == cName ? 24 : 8), h, juce::Justification::centredLeft, true);
}

juce::String NodesView::getCellTooltip (int row, int col)
{
    if (row < 0 || row >= (int) snap.size() || col != cOnSd) return {};
    const auto sd = ctx.files.sdSummary (snap[(size_t) row].mac);
    if (! sd.known) return {};
    juce::String t = juce::String (sd.present) + " fichier(s) de la bibliothèque sur "_u8 + juce::String (sd.total)
                     + " présents à la bonne taille ; le contenu est vérifié à la synchronisation."_u8;
    if (sd.missingBytes > 0) t << "\nÀ envoyer : "_u8 << Format::bytes (sd.missingBytes)
                               << (sd.freeMb >= 0 ? ", libre sur la SD : "_u8 + Format::megabytes (sd.freeMb) : juce::String()) << ".";
    if (sd.others > 0) t << "\n" << sd.others << " autre(s) WAV sur la SD (autres sessions), conservés."_u8;
    t << "\nDouble-clic : synchroniser cet oiseau."_u8;
    return t;
}

void NodesView::cellClicked (int row, int, const juce::MouseEvent& e)
{
    if (row < 0 || row >= (int) snap.size())
        return;
    ctx.selectedMac = snap[(size_t) row].mac;
    if (e.mods.isPopupMenu())
        NodeMenu::show (ctx, snap[(size_t) row], this);
}

void NodesView::cellDoubleClicked (int row, int col, const juce::MouseEvent&)
{
    if (row < 0 || row >= (int) snap.size()) return;
    if (col == cOnSd || col == cTransfer) ctx.files.syncNode (snap[(size_t) row].mac);
    else if (ctx.onRenameRequest) ctx.onRenameRequest (snap[(size_t) row].mac);
}

void NodesView::selectedRowsChanged (int lastRow)
{
    if (lastRow >= 0 && lastRow < (int) snap.size())
        ctx.selectedMac = snap[(size_t) lastRow].mac;
}

void NodesView::chooseFiles()
{
    chooser = std::make_unique<juce::FileChooser> ("Ajouter des fichiers WAV", juce::File(), "*.wav;*.WAV");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectMultipleItems,
                          [this] (const juce::FileChooser& fc) { addFiles (fc.getResults()); });
}

void NodesView::addFiles (const juce::Array<juce::File>& files)
{
    if (files.isEmpty()) return;
    for (auto& e : ctx.files.addFiles (files))
        ctx.nodes.log ("Fichiers : "_u8 + e);
    ctx.nodes.markDirty();
    timerCallback();
}

bool NodesView::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (auto& f : files)
        if (f.endsWithIgnoreCase (".wav")) return true;
    return false;
}

void NodesView::filesDropped (const juce::StringArray& files, int, int)
{
    dragOver = false;
    juce::Array<juce::File> list;
    for (auto& f : files)
        if (f.endsWithIgnoreCase (".wav")) list.add (juce::File (f));
    addFiles (list);
    repaint();
}

void NodesView::configureWifi()
{
    const auto now = juce::Time::getMillisecondCounterHiRes();
    std::vector<NodeInfo> online;
    for (auto& n : snap)
        if (n.isOnline (now, ctx.nodes.timeoutMs()) && n.ip.isNotEmpty() && n.ip != "127.0.0.1")
            online.push_back (n);
    if (online.empty())
    {
        MapaDialog::info (this, "Réseau Wi-Fi"_u8,
                          "Aucun oiseau réel en ligne.\n\nUn oiseau qui ne trouve pas son réseau ouvre après 30 s le point d’accès « MAPA-xxxx » "
                          "(mot de passe « acousmonium », LED à 4 Hz). Connectez le Mac à ce réseau : l’oiseau apparaît ici."_u8);
        return;
    }
    auto label = [] (const NodeInfo& n) {
        return (n.name.isNotEmpty() ? n.name : n.nodeName.isNotEmpty() ? n.nodeName : n.mac) + " (" + n.ip + ")";
    };
    juce::StringArray targets;
    int selectedIndex = 0;
    for (auto& n : online)
    {
        if (n.mac == ctx.selectedMac)
            selectedIndex = targets.size();
        targets.add (label (n));
    }
    if (online.size() > 1)
        targets.add ("Tous les oiseaux en ligne ("_u8 + juce::String (online.size()) + ")");

    auto& d = MapaDialog::create (this, "Réseau Wi-Fi"_u8,
                                  "L’oiseau mémorise le réseau (mapa.cfg sur la SD, sinon sa mémoire interne) et redémarre. "
                                  "S’il ne le trouve pas en 30 s, il ouvre le point d’accès de secours « MAPA-xxxx »."_u8);
    d.addTextEditor ("ssid", {}, "Réseau (SSID)"_u8);
    d.addTextEditor ("password", {}, "Mot de passe (vide : réseau ouvert)"_u8, true);
    d.addComboBox ("target", targets, "Appliquer à"_u8, selectedIndex);
    d.addButton ("Appliquer", 1, true);
    d.addButton ("Annuler", 0);
    d.onResult = [this, online, label] (MapaDialog& dlg, int r) {
        if (r != 1) return;
        const auto ssid = dlg.textEditorContents ("ssid").trim();
        const auto pass = dlg.textEditorContents ("password");
        const int idx = dlg.comboSelectedIndex ("target");
        const auto ls = (int) ssid.getNumBytesAsUTF8(), lp = (int) pass.getNumBytesAsUTF8();
        if (ls < 1 || ls > 32 || (lp != 0 && (lp < 8 || lp > 63)))
        {
            MapaDialog::info (this, "Réseau Wi-Fi"_u8, "Le nom du réseau fait de 1 à 32 caractères ; le mot de passe est vide ou fait de 8 à 63 caractères."_u8);
            return;
        }
        std::vector<NodeInfo> chosen;
        if (idx >= 0 && idx < (int) online.size())
            chosen.push_back (online[(size_t) idx]);
        else
            chosen = online;
        const auto body = "ssid=" + juce::URL::addEscapeChars (ssid, true) + "&password=" + juce::URL::addEscapeChars (pass, true);
        auto& nodes = ctx.nodes; // vit aussi longtemps que l'app
        juce::Thread::launch ([&nodes, chosen, label, body, ssid] {
            for (auto& n : chosen)
            {
                juce::MemoryInputStream in (body.toRawUTF8(), body.getNumBytesAsUTF8(), false);
                const auto resp = HttpClient::request (n.ip, 80, "POST", "/wifi", &in, (juce::int64) body.getNumBytesAsUTF8(), {}, 6000);
                nodes.log ("Wi-Fi « "_u8 + ssid + " » → " + label (n) + " : "
                           + (resp.ok() ? resp.body.trim()
                                        : resp.error.isNotEmpty() ? resp.error : "HTTP " + juce::String (resp.status) + " " + resp.body.trim()));
            }
        });
    };
    d.show();
}

void NodesView::flashUsb()
{
    if (usbDialog) { usbDialog->toFront (true); return; }
    juce::Component::SafePointer<NodesView> safe (this);
    auto panel = std::make_unique<UsbPanel> (repoBuildDir());
    panel->onLog = [safe] (const juce::String& message) { if (safe) safe->ctx.nodes.log (message); };
    juce::DialogWindow::LaunchOptions options;
    options.dialogTitle = "Flasher par USB"_u8;
    options.dialogBackgroundColour = MapaTheme::kBg;
    options.content.setOwned (panel.release());
    options.componentToCentreAround = this;
    options.useNativeTitleBar = true;
    options.resizable = false;
    options.escapeKeyTriggersCloseButton = true;
    usbDialog.reset (options.create());
    usbDialog->setLookAndFeel (&getLookAndFeel());
    usbDialog->enterModalState (true, juce::ModalCallbackFunction::create ([safe] (int) {
        if (safe) safe->usbDialog.reset();
    }), false);
}

juce::StringArray NodesView::olderBirds() const
{
    juce::StringArray macs;
    if (embeddedFw.isEmpty()) return macs;
    const double now = juce::Time::getMillisecondCounterHiRes();
    for (const auto& n : snap)
        if (n.isOnline (now, ctx.nodes.timeoutMs()) && ! n.isVirtual() && UpdateLogic::isNewer (embeddedFw, UpdateLogic::leadingVersion (n.fw)))
            macs.add (n.mac);
    return macs;
}

void NodesView::sendFirmware (const juce::File& bin, const juce::StringArray& macs, const juce::String& what)
{
    if (ctx.nodes.isPlaying())
    {
        MapaDialog::info (this, "Lecture en cours", "Arrêtez la lecture avant de mettre à jour le firmware : chaque oiseau redémarre."_u8);
        return;
    }
    const double now = juce::Time::getMillisecondCounterHiRes();
    juce::StringArray names;
    for (const auto& n : snap)
        if (n.isOnline (now, ctx.nodes.timeoutMs()) && (macs.isEmpty() || macs.contains (n.mac))) names.add (n.displayName());
    if (names.isEmpty()) { MapaDialog::info (this, "Mettre à jour le firmware"_u8, "Aucun oiseau en ligne à mettre à jour."_u8); return; }
    MapaDialog::confirm (this, "Mettre à jour le firmware"_u8,
                         what + "\n\nEnvoyer à "_u8 + names.joinIntoString (", ") + " ? "
                             + "Chaque oiseau redémarre ; ne le débranchez pas pendant l’envoi. Rien n’est envoyé pendant une lecture."_u8,
                         "Mettre à jour"_u8, [this, bin, macs] (bool ok) { if (ok) ctx.files.updateFirmware (bin, macs); });
}

void NodesView::chooseFirmware()
{
    if (embeddedBin == juce::File()) { chooseFirmwareFile(); return; }
    const auto older = olderBirds();
    juce::PopupMenu m;
    m.addSectionHeader ("Firmware intégré à MAPA Master : "_u8 + embeddedFw);
    m.addItem (1, older.isEmpty() ? "Aucun oiseau en ligne plus ancien"_u8
                                  : "Mettre à jour les oiseaux plus anciens ("_u8 + juce::String (older.size()) + ")…"_u8,
               ! older.isEmpty());
    m.addItem (2, "Réinstaller sur tous les oiseaux en ligne…"_u8);
    m.addSeparator();
    m.addItem (3, "Choisir un fichier .bin…"_u8);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&firmwareButton),
                     [safe = juce::Component::SafePointer<NodesView> (this), older] (int choice) {
                         if (! safe) return;
                         const auto what = "Firmware intégré "_u8 + safe->embeddedFw;
                         if (choice == 1) safe->sendFirmware (safe->embeddedBin, older, what);
                         if (choice == 2) safe->sendFirmware (safe->embeddedBin, {}, what);
                         if (choice == 3) safe->chooseFirmwareFile();
                     });
}

void NodesView::chooseFirmwareFile()
{
    const auto buildDir = repoBuildDir();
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
                                  MapaDialog::info (this, "Firmware", err);
                                  return;
                              }
                              int online = 0;
                              for (auto& n : snap)
                                  if (n.isOnline (juce::Time::getMillisecondCounterHiRes(), ctx.nodes.timeoutMs()))
                                      ++online;
                              MapaDialog::confirm (this, "Mettre à jour le firmware"_u8,
                                                   bin.getFileName() + " (" + Format::bytes (bin.getSize()) + ", "
                                                       + bin.getLastModificationTime().toString (true, true, false) + ")\n\n"
                                                       + "Envoyer à "_u8 + juce::String (online) + (online > 1 ? " oiseaux en ligne ?" : " oiseau en ligne ?")
                                                       + " La lecture s’arrête et chaque oiseau redémarre."_u8,
                                                   "Mettre à jour"_u8, [this, bin] (bool ok) { if (ok) ctx.files.updateFirmware (bin); });
                          });
}

void NodesView::exportCard()
{
    const auto mac = ctx.selectedMac;
    juce::String name;
    for (const auto& n : ctx.nodes.snapshot())
        if (n.mac == mac) name = n.displayName();
    if (name.isEmpty())
    {
        ctx.nodes.log ("Carte SD : sélectionnez d’abord un oiseau"_u8);
        return;
    }
    chooser = std::make_unique<juce::FileChooser> ("Racine de la carte SD de « "_u8 + name + " »"_u8,
                                                   juce::File ("/Volumes"), juce::String(), true);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                          [this, mac] (const juce::FileChooser& fc) {
                              const auto dir = fc.getResult();
                              if (dir.isDirectory() && ctx.files.exportCard (mac, dir))
                                  ctx.nodes.log ("Carte SD : écriture en cours dans "_u8 + dir.getFullPathName());
                          });
}
