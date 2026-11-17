#include "ui/CuesView.h"

#include "core/Text.h"
#include "cues/CueList.h"
#include "ui/EmptyState.h"
#include "ui/MapaDialog.h"
#include "ui/MapaTheme.h"

using namespace MapaTheme;

namespace
{
/** Label de cellule : un clic sélectionne la ligne, un double-clic édite. */
struct CellLabel : juce::Label
{
    std::function<void()> onClickSelect;
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (onClickSelect)
            onClickSelect();
        juce::Label::mouseDown (e);
    }
};
} // namespace

CuesView::CuesView (AppContext& c) : ctx (c)
{
    goButton.setButtonText ("GO");
    prevButton.setButtonText ("Précédente"_u8);
    resetButton.setButtonText ("Revenir au début"_u8);
    addButton.setButtonText ("Nouvelle cue");
    updateButton.setButtonText ("Mettre à jour la cue"_u8);
    deleteButton.setButtonText ("Supprimer…"_u8);
    upButton.setButtonText ("▲"_u8);
    downButton.setButtonText ("▼"_u8);

    goButton.setColour (juce::TextButton::buttonColourId, kHandle);
    goButton.setColour (juce::TextButton::textColourOffId, juce::Colours::black);
    goButton.setTooltip ("GO · Entrée"_u8);
    goButton.bind (ctx.midi, { MidiLearn::Target::Go, {} });
    goButton.onClick = [this] { ctx.cues.go(); table.updateContent(); };
    prevButton.setTooltip ("Revient à la cue précédente"_u8);
    resetButton.setTooltip ("Replace la cue suivante en tête de liste"_u8);
    addButton.setTooltip ("Mémorise les niveaux actuels dans une nouvelle cue"_u8);
    updateButton.setTooltip ("Remplace les niveaux de la cue sélectionnée par les niveaux actuels"_u8);
    upButton.setTooltip ("Monter la cue"_u8);
    downButton.setTooltip ("Descendre la cue"_u8);
    prevButton.onClick = [this] { ctx.cues.previous(); };
    resetButton.onClick = [this] { ctx.cues.reset(); };
    addButton.onClick = [this] {
        const int at = ctx.cues.addFromCurrentState (selectedRow() >= 0 ? selectedRow() : (int) ctx.cues.cues().size() - 1);
        table.updateContent();
        table.selectRow (at);
    };
    updateButton.onClick = [this] { ctx.cues.updateFromCurrentState (selectedRow()); };
    deleteButton.onClick = [this] { confirmDelete (selectedRow()); };
    upButton.onClick = [this] {
        const int r = selectedRow();
        ctx.cues.move (r, -1);
        table.updateContent();
        table.selectRow (juce::jmax (0, r - 1));
    };
    downButton.onClick = [this] {
        const int r = selectedRow();
        ctx.cues.move (r, +1);
        table.updateContent();
        table.selectRow (juce::jmin ((int) ctx.cues.cues().size() - 1, r + 1));
    };
    for (auto* b : std::initializer_list<juce::Button*> { &goButton, &prevButton, &resetButton, &addButton, &updateButton, &deleteButton, &upButton, &downButton })
        addAndMakeVisible (b);

    nextLabel.setFont (juce::FontOptions (kFontSection, juce::Font::bold));
    nextLabel.setColour (juce::Label::textColourId, kText);
    addAndMakeVisible (nextLabel);

    hint.setText ("Une cue mémorise les niveaux de tous les oiseaux : réglez le mixer puis cliquez sur Nouvelle cue. Clic droit sur une cue : la déclencher."_u8,
                  juce::dontSendNotification);
    hint.setColour (juce::Label::textColourId, kHint);
    hint.setFont (juce::FontOptions (kFontSmall));
    addAndMakeVisible (hint);

    table.setModel (this);
    table.setRowHeight (kRowH);
    auto& h = table.getHeader();
    h.addColumn ("#", cNum, 40);
    h.addColumn ("Nom", cName, 200);
    h.addColumn ("Fondu (s)", cFade, 80);
    h.addColumn ("Transport", cTransport, 100);
    h.addColumn ("Niveaux", cLevels, 420);
    h.addColumn ("Notes", cNotes, 260);
    addAndMakeVisible (table);
    startTimerHz (5);
}

CuesView::~CuesView()
{
    table.setModel (nullptr);
}

void CuesView::timerCallback()
{
    const int n = (int) ctx.cues.cues().size();
    if (n != lastCount)
    {
        table.updateContent();
        lastCount = n;
        repaint();
    }
    const int next = ctx.cues.nextIndex();
    nextLabel.setText (next >= 0 ? "Suivante : "_u8 + juce::String (next + 1) + ". " + ctx.cues.cues()[(size_t) next].name
                                 : juce::String (n == 0 ? "Aucune cue" : "Fin de la liste"),
                       juce::dontSendNotification);
    const int sel = selectedRow();
    updateButton.setEnabled (sel >= 0);
    deleteButton.setEnabled (sel >= 0);
    upButton.setEnabled (sel > 0);
    downButton.setEnabled (sel >= 0 && sel < n - 1);
    goButton.setEnabled (next >= 0);
    table.repaint();
}

void CuesView::paint (juce::Graphics& g) { g.fillAll (kBg); }

void CuesView::paintOverChildren (juce::Graphics& g)
{
    if (ctx.cues.cues().empty())
        EmptyState::draw (g, table.getBounds(), "Aucune cue", "Réglez le mixer puis cliquez sur Nouvelle cue."_u8);
}

void CuesView::resized()
{
    auto r = getLocalBounds().reduced (kPad);
    auto top = r.removeFromTop (2 * kControlH + 2);
    goButton.setBounds (top.removeFromLeft (120).reduced (2));
    top.removeFromLeft (kPad);
    auto col = top.removeFromLeft (280);
    nextLabel.setBounds (col.removeFromTop (kControlH));
    auto row = col;
    prevButton.setBounds (row.removeFromLeft (110).reduced (2));
    resetButton.setBounds (row.removeFromLeft (150).reduced (2));
    top.removeFromLeft (2 * kPad);
    auto edit = top.removeFromTop (kControlH + 2);
    addButton.setBounds (edit.removeFromLeft (130).reduced (2));
    updateButton.setBounds (edit.removeFromLeft (170).reduced (2));
    deleteButton.setBounds (edit.removeFromLeft (110).reduced (2));
    upButton.setBounds (edit.removeFromLeft (36).reduced (2));
    downButton.setBounds (edit.removeFromLeft (36).reduced (2));
    hint.setBounds (top);
    r.removeFromTop (kGap);
    table.setBounds (r);
}

int CuesView::getNumRows() { return (int) ctx.cues.cues().size(); }

void CuesView::paintRowBackground (juce::Graphics& g, int row, int w, int h, bool selected)
{
    g.fillAll (selected ? kHandle.withAlpha (0.12f) : (row % 2 ? kBg : kPanel.withAlpha (0.5f)));
    if (row == ctx.cues.currentIndex())
    {
        g.setColour (kGreen.withAlpha (0.18f));
        g.fillRect (0, 0, w, h);
        g.setColour (kGreen);
        g.fillRect (0, 0, 4, h);
    }
    else if (row == ctx.cues.nextIndex())
    {
        g.setColour (kHandle);
        g.fillRect (0, 0, 4, h);
    }
}

void CuesView::paintCell (juce::Graphics& g, int row, int col, int w, int h, bool)
{
    const auto& list = ctx.cues.cues();
    if (row >= (int) list.size())
        return;
    g.setFont (juce::FontOptions (kFontLabel));
    g.setColour (kText);
    if (col == cNum)
    {
        g.setColour (row == ctx.cues.currentIndex() ? kGreen : row == ctx.cues.nextIndex() ? kHandle : kTextMuted);
        g.drawText (juce::String (row + 1), 8, 0, w - 8, h, juce::Justification::centredLeft);
    }
    else if (col == cLevels)
    {
        g.setColour (kTextMuted);
        g.drawText (ctx.cues.levelsSummary (row), 6, 0, w - 10, h, juce::Justification::centredLeft, true);
    }
}

juce::Component* CuesView::refreshComponentForCell (int row, int col, bool, juce::Component* existing)
{
    const auto& list = ctx.cues.cues();
    if (row >= (int) list.size() || col == cNum || col == cLevels)
    {
        delete existing;
        return nullptr;
    }
    const auto& cue = list[(size_t) row];

    if (col == cTransport)
    {
        auto* combo = dynamic_cast<juce::ComboBox*> (existing);
        if (combo == nullptr)
        {
            delete existing;
            combo = new juce::ComboBox();
            combo->addItem ("-", 1);
            combo->addItem ("LECTURE", 2);
            combo->addItem ("ARRÊT"_u8, 3);
            combo->addItem ("PAUSE", 4);
            combo->setColour (juce::ComboBox::backgroundColourId, kSurface);
            combo->setColour (juce::ComboBox::outlineColourId, kBorder);
            combo->setColour (juce::ComboBox::arrowColourId, kHandle);
        }
        // lecture depuis un marqueur du montage : un article par marqueur (ids 100+)
        const auto marks = ctx.cues.markers ? ctx.cues.markers() : std::vector<std::pair<juce::String, juce::int64>> {};
        combo->clear (juce::dontSendNotification);
        combo->addItem ("-", 1);
        combo->addItem ("LECTURE", 2);
        combo->addItem ("ARRÊT"_u8, 3);
        combo->addItem ("PAUSE", 4);
        int selected = cue.transport == Cue::Transport::PlayFrom ? 0 : (int) cue.transport + 1;
        for (int k = 0; k < (int) marks.size(); ++k)
        {
            combo->addItem ("DEPUIS « "_u8 + marks[(size_t) k].first + " »"_u8, 100 + k);
            if (cue.transport == Cue::Transport::PlayFrom && marks[(size_t) k].first == cue.marker) selected = 100 + k;
        }
        if (cue.transport == Cue::Transport::PlayFrom && selected == 0)
        {
            combo->addItem ("DEPUIS « "_u8 + cue.marker + " » (absent)"_u8, 99);
            selected = 99;
        }
        combo->setSelectedId (selected, juce::dontSendNotification);
        combo->onChange = [this, row, combo, marks] {
            const int id = combo->getSelectedId();
            if (id >= 100 && id - 100 < (int) marks.size())
                ctx.cues.setTransport (row, Cue::Transport::PlayFrom, marks[(size_t) (id - 100)].first);
            else if (id >= 1 && id <= 4)
                ctx.cues.setTransport (row, (Cue::Transport) (id - 1));
        };
        return combo;
    }

    auto* label = dynamic_cast<CellLabel*> (existing);
    if (label == nullptr)
    {
        delete existing;
        label = new CellLabel();
        label->setEditable (false, true, false);
        label->setColour (juce::Label::textColourId, kText);
        label->setColour (juce::Label::textWhenEditingColourId, kText);
        label->setColour (juce::Label::backgroundWhenEditingColourId, kSurface);
        label->setFont (juce::FontOptions (kFontLabel, col == cName ? juce::Font::bold : juce::Font::plain));
        label->setInterceptsMouseClicks (true, false);
    }
    if (! label->isBeingEdited())
        label->setText (col == cName ? cue.name : col == cFade ? juce::String (cue.fadeSec, 1) : cue.notes,
                        juce::dontSendNotification);
    label->onTextChange = [this, row, col, label] {
        const auto t = label->getText();
        if (col == cName) ctx.cues.setName (row, t);
        else if (col == cFade) ctx.cues.setFade (row, t.replaceCharacter (',', '.').getDoubleValue());
        else ctx.cues.setNotes (row, t);
    };
    label->onClickSelect = [this, row] { table.selectRow (row); };
    return label;
}

/** Clic droit sur une cue : la déclencher, la mettre à jour ou la supprimer. Le double-clic ne fait qu'éditer. */
void CuesView::cellClicked (int row, int, const juce::MouseEvent& e)
{
    if (row < 0 || row >= (int) ctx.cues.cues().size())
        return;
    table.selectRow (row);
    if (! e.mods.isPopupMenu())
        return;
    juce::PopupMenu m;
    m.addItem (1, "Déclencher cette cue"_u8);
    m.addItem (2, "Mettre à jour la cue"_u8);
    m.addSeparator();
    m.addItem (3, "Supprimer…"_u8);
    m.showMenuAsync (juce::PopupMenu::Options(), [this, row] (int r) {
        if (r == 1) ctx.cues.fire (row);
        if (r == 2) ctx.cues.updateFromCurrentState (row);
        if (r == 3) confirmDelete (row);
    });
}

void CuesView::confirmDelete (int row)
{
    const auto& list = ctx.cues.cues();
    if (row < 0 || row >= (int) list.size())
        return;
    MapaDialog::confirm (this, "Supprimer la cue « "_u8 + list[(size_t) row].name + " » ?"_u8, {}, "Supprimer", [this, row] (bool ok) {
        if (! ok) return;
        ctx.cues.remove (row);
        table.updateContent();
    });
}
