#include "ui/FilesView.h"

#include "core/Text.h"
#include "ui/MapaTheme.h"

using namespace MapaTheme;
using FS = FileSyncService;

namespace
{
juce::String formatSize (juce::int64 b)
{
    return b >= 1000000 ? juce::String ((double) b / 1.0e6, 1) + " Mo"_u8 : juce::String ((double) b / 1000.0, 0) + " ko";
}
} // namespace

// ---------------------------------------------------------------------------
class FilesView::LibraryModel : public juce::TableListBoxModel
{
public:
    explicit LibraryModel (AppContext& c) : ctx (c) {}
    std::vector<FS::LibraryItem> items;

    int getNumRows() override { return (int) items.size(); }
    void paintRowBackground (juce::Graphics& g, int row, int, int, bool sel) override
    {
        g.fillAll (sel ? kHandle.withAlpha (0.12f) : (row % 2 ? kBg : kPanel.withAlpha (0.5f)));
    }
    void paintCell (juce::Graphics& g, int row, int col, int w, int h, bool) override
    {
        if (row >= (int) items.size())
            return;
        const auto& it = items[(size_t) row];
        g.setColour (it.file.existsAsFile() ? (it.valid ? kText : kAmber) : kRed);
        g.setFont (juce::FontOptions (12.0f));
        const juce::String s = col == 1 ? it.name : col == 2 ? it.format : formatSize (it.size);
        g.drawText (it.file.existsAsFile() || col != 1 ? s : s + " (introuvable)", 6, 0, w - 10, h,
                    juce::Justification::centredLeft, true);
    }
    juce::String getCellTooltip (int row, int) override
    {
        return row < (int) items.size() ? items[(size_t) row].file.getFullPathName() : juce::String();
    }
    void deleteKeyPressed (int row) override
    {
        if (row < (int) items.size())
            ctx.files.removeFromLibrary (items[(size_t) row].name);
    }

private:
    AppContext& ctx;
};

// ---------------------------------------------------------------------------
class FilesView::NodesModel : public juce::TableListBoxModel
{
public:
    enum Col { cNode = 1, cFile, cLoop, cStatus, cTransfer, cFree };

    NodesModel (AppContext& c) : ctx (c) {}
    std::vector<NodeInfo> nodes;
    std::vector<FS::LibraryItem> lib;

    int getNumRows() override { return (int) nodes.size(); }
    void paintRowBackground (juce::Graphics& g, int row, int, int, bool sel) override
    {
        g.fillAll (sel ? kHandle.withAlpha (0.12f) : (row % 2 ? kBg : kPanel.withAlpha (0.5f)));
    }

    void paintCell (juce::Graphics& g, int row, int col, int w, int h, bool) override
    {
        if (row >= (int) nodes.size())
            return;
        const auto& n = nodes[(size_t) row];
        const bool online = n.isOnline (juce::Time::getMillisecondCounterHiRes(), ctx.nodes.timeoutMs());
        g.setFont (juce::FontOptions (12.0f));
        auto area = juce::Rectangle<int> (0, 0, w, h).reduced (6, 0);

        if (col == cNode)
        {
            g.setColour (n.colour);
            g.fillEllipse (area.removeFromLeft (10).withSizeKeepingCentre (10, 10).toFloat());
            area.removeFromLeft (6);
            g.setColour (online ? kText : kTextMuted);
            g.drawText (n.displayName(), area, juce::Justification::centredLeft, true);
        }
        else if (col == cStatus)
        {
            juce::String s;
            juce::Colour c = kText;
            switch (ctx.files.status (n.mac, n.file))
            {
                case FS::FileStatus::NoAssignment:
                    s = n.defaultFile.isNotEmpty() ? "défaut : "_u8 + n.defaultFile : juce::String ("-");
                    c = kTextMuted;
                    break;
                case FS::FileStatus::Unknown: s = online ? "lecture de la SD…"_u8 : "hors ligne"; c = kTextMuted; break;
                case FS::FileStatus::Present: s = "présent"_u8; c = kGreen; break;
                case FS::FileStatus::Missing: s = "manquant"; c = kAmber; break;
                case FS::FileStatus::Different: s = "différent (taille)"_u8; c = kAmber; break;
            }
            g.setColour (c);
            g.drawText (s, area, juce::Justification::centredLeft, true);
        }
        else if (col == cTransfer)
        {
            const auto t = ctx.files.transfer (n.mac);
            if (t.state == FS::TransferState::None)
                return;
            auto bar = area.withSizeKeepingCentre (area.getWidth(), 14).toFloat();
            g.setColour (kSurface);
            g.fillRoundedRectangle (bar, 3.0f);
            const float frac = t.total > 0 ? (float) t.sent / (float) t.total : 0.0f;
            const auto col2 = t.state == FS::TransferState::Failed ? kRed
                              : t.state == FS::TransferState::Done ? kGreen
                                                                   : kCyan;
            g.setColour (col2.withAlpha (0.6f));
            g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * frac), 3.0f);
            g.setColour (kText);
            g.setFont (juce::FontOptions (11.0f));
            juce::String label;
            switch (t.state)
            {
                case FS::TransferState::Queued: label = "en attente"; break;
                case FS::TransferState::Running:
                {
                    const double secs = (juce::Time::getMillisecondCounterHiRes() - t.startMs) / 1000.0;
                    const double rate = secs > 0.5 ? (double) t.sent / 1.0e6 / secs : 0.0;
                    label = juce::String ((int) (frac * 100)) + " %"
                            + (rate > 0 ? "  ·  "_u8 + juce::String (rate, 2) + " Mo/s"_u8 : juce::String());
                    break;
                }
                case FS::TransferState::Done: label = "OK  ·  "_u8 + t.message; break;
                case FS::TransferState::Failed: label = t.message; break;
                case FS::TransferState::None: break;
            }
            g.drawText (label, bar.toNearestInt().reduced (4, 0), juce::Justification::centred, true);
        }
        else if (col == cFree)
        {
            const auto l = ctx.files.listing (n.mac);
            g.setColour (kTextMuted);
            g.drawText (l.ok ? (l.freeMb >= 0 ? juce::String (l.freeMb) + " Mo"_u8 : juce::String ("pas de SD")) : "-",
                        area, juce::Justification::centredLeft);
        }
    }

    juce::Component* refreshComponentForCell (int row, int col, bool, juce::Component* existing) override
    {
        if (col == cLoop && row < (int) nodes.size())
        {
            auto* tb = dynamic_cast<juce::ToggleButton*> (existing);
            if (tb == nullptr)
            {
                delete existing;
                tb = new juce::ToggleButton();
                tb->setTooltip ("Lecture en boucle du fichier affecté"_u8);
            }
            const auto mac = nodes[(size_t) row].mac;
            tb->setToggleState (nodes[(size_t) row].loop, juce::dontSendNotification);
            tb->onClick = [this, tb, mac] { ctx.nodes.setLoop (mac, tb->getToggleState()); };
            return tb;
        }
        if (col != cFile || row >= (int) nodes.size())
        {
            delete existing;
            return nullptr;
        }
        auto* combo = dynamic_cast<juce::ComboBox*> (existing);
        if (combo == nullptr)
        {
            delete existing;
            combo = new juce::ComboBox();
            combo->setColour (juce::ComboBox::backgroundColourId, kSurface);
            combo->setColour (juce::ComboBox::outlineColourId, kBorder);
            combo->setColour (juce::ComboBox::textColourId, kText);
            combo->setColour (juce::ComboBox::arrowColourId, kHandle);
        }
        const auto mac = nodes[(size_t) row].mac;
        const auto current = nodes[(size_t) row].file;

        // reconstruit la liste seulement si elle a changé (sinon le menu ouvert se fermerait)
        juce::StringArray wanted { "(fichier par défaut du nœud)"_u8 };
        for (auto& it : lib)
            wanted.add (it.name);
        // + les WAV déjà présents sur la SD du nœud (même absents de la bibliothèque)
        for (auto& [name, size] : ctx.files.listing (mac).files)
            if (name.endsWithIgnoreCase (".wav") && ! wanted.contains (name))
                wanted.add (name);
        if (current.isNotEmpty() && ! wanted.contains (current))
            wanted.add (current);
        juce::StringArray have;
        for (int i = 0; i < combo->getNumItems(); ++i)
            have.add (combo->getItemText (i));
        if (have != wanted)
        {
            combo->clear (juce::dontSendNotification);
            for (int i = 0; i < wanted.size(); ++i)
                combo->addItem (wanted[i], i + 1);
        }
        const int idx = current.isEmpty() ? 0 : wanted.indexOf (current);
        combo->setSelectedItemIndex (juce::jmax (0, idx), juce::dontSendNotification);
        combo->onChange = [this, combo, mac] {
            const int i = combo->getSelectedItemIndex();
            ctx.nodes.setFile (mac, i <= 0 ? juce::String() : combo->getItemText (i));
            ctx.files.refreshNow();
        };
        return combo;
    }

    void cellDoubleClicked (int row, int, const juce::MouseEvent&) override
    {
        if (row < (int) nodes.size())
            ctx.files.syncNode (nodes[(size_t) row].mac);
    }

private:
    AppContext& ctx;
};

// ---------------------------------------------------------------------------
FilesView::FilesView (AppContext& c) : ctx (c)
{
    libModel = std::make_unique<LibraryModel> (ctx);
    nodesModel = std::make_unique<NodesModel> (ctx);

    libTable.setModel (libModel.get());
    libTable.setRowHeight (24);
    libTable.getHeader().addColumn ("Fichier", 1, 220);
    libTable.getHeader().addColumn ("Format", 2, 200);
    libTable.getHeader().addColumn ("Taille", 3, 70);
    libTable.setMultipleSelectionEnabled (true);

    nodesTable.setModel (nodesModel.get());
    nodesTable.setRowHeight (28);
    auto& h = nodesTable.getHeader();
    h.addColumn ("Nœud"_u8, NodesModel::cNode, 130);
    h.addColumn ("Fichier affecté"_u8, NodesModel::cFile, 220);
    h.addColumn ("Sur la SD", NodesModel::cStatus, 170);
    h.addColumn ("Transfert", NodesModel::cTransfer, 190);
    h.addColumn ("Libre", NodesModel::cFree, 80);
    h.addColumn ("Boucle", NodesModel::cLoop, 60, 60, 60);
    h.moveColumn (NodesModel::cLoop, 2);

    for (auto* l : { &libTitle, &nodesTitle })
    {
        l->setFont (juce::FontOptions (13.0f, juce::Font::bold));
        l->setColour (juce::Label::textColourId, kText);
        addAndMakeVisible (l);
    }
    libTitle.setText ("BIBLIOTHÈQUE DU PROJET"_u8, juce::dontSendNotification);
    nodesTitle.setText ("AFFECTATION PAR NŒUD"_u8, juce::dontSendNotification);

    addButton.onClick = [this] { chooseFiles(); };
    removeButton.onClick = [this] {
        const auto rows = libTable.getSelectedRows();
        juce::StringArray names;
        for (int i = 0; i < rows.size(); ++i)
            if (rows[i] < (int) libModel->items.size())
                names.add (libModel->items[(size_t) rows[i]].name);
        for (auto& n : names)
            ctx.files.removeFromLibrary (n);
        ctx.nodes.markDirty();
    };
    syncButton.setColour (juce::TextButton::buttonColourId, kCyan.withAlpha (0.2f));
    syncButton.onClick = [this] { ctx.files.syncAll(); };
    cancelButton.onClick = [this] { ctx.files.cancelAll(); };
    for (auto* b : { &addButton, &removeButton, &syncButton, &cancelButton })
        addAndMakeVisible (b);

    hint.setText ("Glissez des WAV ici (48 kHz, 16 ou 24 bits). Le nom du fichier est son nom sur la SD. "
                  "« Synchroniser » n'envoie que ce qui manque ou a changé. Double-clic sur un nœud : l'envoyer."_u8,
                  juce::dontSendNotification);
    hint.setColour (juce::Label::textColourId, kHint);
    hint.setFont (juce::FontOptions (11.0f));
    hint.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (hint);

    addAndMakeVisible (libTable);
    addAndMakeVisible (nodesTable);
    startTimerHz (4);
}

FilesView::~FilesView()
{
    libTable.setModel (nullptr);
    nodesTable.setModel (nullptr);
}

void FilesView::timerCallback()
{
    libModel->items = ctx.files.library();
    nodesModel->lib = libModel->items;
    nodesModel->nodes = ctx.nodes.snapshot();
    libTable.updateContent();
    nodesTable.updateContent();
    libTable.repaint();
    nodesTable.repaint();
    cancelButton.setEnabled (ctx.files.isBusy());
}

void FilesView::chooseFiles()
{
    chooser = std::make_unique<juce::FileChooser> ("Ajouter des fichiers WAV", juce::File(), "*.wav;*.WAV");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::canSelectMultipleItems,
                          [this] (const juce::FileChooser& fc) { addFiles (fc.getResults()); });
}

void FilesView::addFiles (const juce::Array<juce::File>& files)
{
    if (files.isEmpty())
        return;
    const auto errors = ctx.files.addFiles (files);
    for (auto& e : errors)
        ctx.nodes.log ("Fichiers : "_u8 + e);
    ctx.nodes.markDirty();
    timerCallback();
}

bool FilesView::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (auto& f : files)
        if (f.endsWithIgnoreCase (".wav"))
            return true;
    return false;
}

void FilesView::filesDropped (const juce::StringArray& files, int, int)
{
    dragOver = false;
    juce::Array<juce::File> list;
    for (auto& f : files)
        if (f.endsWithIgnoreCase (".wav"))
            list.add (juce::File (f));
    addFiles (list);
    repaint();
}

void FilesView::paint (juce::Graphics& g) { g.fillAll (kBg); }

void FilesView::paintOverChildren (juce::Graphics& g)
{
    if (! dragOver)
        return;
    g.setColour (kHandle.withAlpha (0.08f));
    g.fillRect (libTable.getBounds());
    g.setColour (kHandle);
    g.drawRect (libTable.getBounds(), 2);
}

void FilesView::resized()
{
    auto r = getLocalBounds().reduced (8);
    auto bar = r.removeFromTop (30);
    addButton.setBounds (bar.removeFromLeft (170).reduced (2));
    removeButton.setBounds (bar.removeFromLeft (90).reduced (2));
    bar.removeFromLeft (16);
    syncButton.setBounds (bar.removeFromLeft (160).reduced (2));
    cancelButton.setBounds (bar.removeFromLeft (90).reduced (2));
    hint.setBounds (bar.reduced (8, 0));
    r.removeFromTop (6);

    auto left = r.removeFromLeft (juce::jmax (360, r.getWidth() * 2 / 5));
    r.removeFromLeft (10);
    libTitle.setBounds (left.removeFromTop (22));
    libTable.setBounds (left);
    nodesTitle.setBounds (r.removeFromTop (22));
    nodesTable.setBounds (r);
}
