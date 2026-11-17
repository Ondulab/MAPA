#pragma once

#include <JuceHeader.h>

#include "core/AppContext.h"
#include "ui/MidiControls.h"

/** Onglet Cues : liste éditable (nom, fondu, transport, notes), GO, capture de l'état courant. */
class CuesView : public juce::Component, private juce::TableListBoxModel, private juce::Timer
{
public:
    explicit CuesView (AppContext& ctx);
    ~CuesView() override;
    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;

private:
    enum Col { cNum = 1, cName, cFade, cTransport, cLevels, cNotes };

    int getNumRows() override;
    void paintRowBackground (juce::Graphics&, int row, int w, int h, bool selected) override;
    void paintCell (juce::Graphics&, int row, int col, int w, int h, bool selected) override;
    juce::Component* refreshComponentForCell (int row, int col, bool selected, juce::Component* existing) override;
    void cellClicked (int row, int col, const juce::MouseEvent&) override;
    void timerCallback() override;
    void confirmDelete (int row);
    int selectedRow() const { return table.getSelectedRow(); }

    AppContext& ctx;
    MidiButton goButton;
    juce::TextButton prevButton, resetButton, addButton, updateButton, deleteButton, upButton, downButton;
    juce::Label hint, nextLabel;
    juce::TableListBox table;
    int lastCount = -1;
};
