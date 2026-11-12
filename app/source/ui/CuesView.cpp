#include "ui/CuesView.h"

#include "core/Text.h"
#include "cues/CueList.h"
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
    prevButton.setButtonText ("◂ Précédente"_u8);
    resetButton.setButtonText ("Revenir au début"_u8);
    addButton.setButtonText ("+ Nouvelle cue (état actuel)"_u8);
    updateButton.setButtonText ("Mettre à jour (état actuel)"_u8);
    deleteButton.setButtonText ("Supprimer");
    upButton.setButtonText ("▲"_u8);
    downButton.setButtonText ("▼"_u8);

    goButton.setColour (juce::TextButton::buttonColourId, kHandle);
    goButton.setColour (juce::TextButton::textColourOffId, juce::Colours::black);
    goButton.setTooltip ("Déclenche la cue suivante (touche Entrée, ou MIDI learn au clic droit)"_u8);
    goButton.onClick = [this] { ctx.cues.go(); table.updateContent(); };
    goButton.addMouseListener (this, false);
    prevButton.onClick = [this] { ctx.cues.previous(); };
    resetButton.onClick = [this] { ctx.cues.reset(); };
    addButton.onClick = [this] {
        const int at = ctx.cues.addFromCurrentState (selectedRow() >= 0 ? selectedRow() : (int) ctx.cues.cues().size() - 1);
        table.updateContent();
        table.selectRow (at);
    };
    updateButton.onClick = [this] { ctx.cues.updateFromCurrentState (selectedRow()); };
    deleteButton.onClick = [this] { ctx.cues.remove (selectedRow()); table.updateContent(); };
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
    for (auto* b : { &goButton, &prevButton, &resetButton, &addButton, &updateButton, &deleteButton, &upButton, &downButton })
        addAndMakeVisible (b);

    nextLabel.setFont (juce::FontOptions (15.0f, juce::Font::bold));
    nextLabel.setColour (juce::Label::textColourId, kText);
    addAndMakeVisible (nextLabel);

    hint.setText ("Une cue mémorise les niveaux de tous les nœuds. Réglez le mixer puis « Nouvelle cue ». Fondu linéaire en dB. "
                  "Double-clic sur une ligne : la déclencher. Double-clic sur un nom, un fondu ou des notes : les modifier."_u8,
                  juce::dontSendNotification);
    hint.setColour (juce::Label::textColourId, kHint);
    hint.setFont (juce::FontOptions (11.0f));
    addAndMakeVisible (hint);

    table.setModel (this);
    table.setRowHeight (28);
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
    goButton.removeMouseListener (this);
    table.setModel (nullptr);
}

void CuesView::timerCallback()
{
    const int n = (int) ctx.cues.cues().size();
    if (n != lastCount)
    {
        table.updateContent();
        lastCount = n;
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

void CuesView::resized()
{
    auto r = getLocalBounds().reduced (8);
    auto top = r.removeFromTop (54);
    goButton.setBounds (top.removeFromLeft (120).reduced (2));
    top.removeFromLeft (8);
    auto col = top.removeFromLeft (280);
    nextLabel.setBounds (col.removeFromTop (28));
    auto row = col;
    prevButton.setBounds (row.removeFromLeft (120).reduced (2));
    resetButton.setBounds (row.removeFromLeft (150).reduced (2));
    top.removeFromLeft (16);
    auto edit = top.removeFromTop (28);
    addButton.setBounds (edit.removeFromLeft (230).reduced (2));
    updateButton.setBounds (edit.removeFromLeft (220).reduced (2));
    deleteButton.setBounds (edit.removeFromLeft (100).reduced (2));
    upButton.setBounds (edit.removeFromLeft (36).reduced (2));
    downButton.setBounds (edit.removeFromLeft (36).reduced (2));
    hint.setBounds (top);
    r.removeFromTop (6);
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
    g.setFont (juce::FontOptions (12.0f));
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
            combo->addItem ("PLAY", 2);
            combo->addItem ("STOP", 3);
            combo->setColour (juce::ComboBox::backgroundColourId, kSurface);
            combo->setColour (juce::ComboBox::outlineColourId, kBorder);
            combo->setColour (juce::ComboBox::arrowColourId, kHandle);
        }
        combo->setSelectedId ((int) cue.transport + 1, juce::dontSendNotification);
        combo->onChange = [this, row, combo] { ctx.cues.setTransport (row, (Cue::Transport) (combo->getSelectedId() - 1)); };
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
        label->setFont (juce::FontOptions (col == cName ? 13.0f : 12.0f, col == cName ? juce::Font::bold : juce::Font::plain));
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

void CuesView::cellDoubleClicked (int row, int, const juce::MouseEvent&) { ctx.cues.fire (row); }

void CuesView::mouseDown (const juce::MouseEvent& e)
{
    if (e.eventComponent != &goButton || ! e.mods.isPopupMenu())
        return;
    const MidiLearn::Target t { MidiLearn::Target::Go, {} };
    const auto desc = ctx.midi.describe (t);
    juce::PopupMenu m;
    m.addItem (1, "MIDI learn : GO" + (desc.isNotEmpty() ? "  [" + desc + "]" : juce::String()));
    m.addItem (2, "Effacer le MIDI du GO", desc.isNotEmpty());
    m.showMenuAsync (juce::PopupMenu::Options(), [this, t] (int r) {
        if (r == 1) ctx.midi.startLearn (t);
        if (r == 2) ctx.midi.clear (t);
    });
}
