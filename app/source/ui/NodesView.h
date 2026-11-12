#pragma once

#include <JuceHeader.h>

#include "core/AppContext.h"

/** Tableau de diagnostic des nœuds : réseau, synchro, matériel, fichiers. */
class NodesView : public juce::Component, private juce::TableListBoxModel, private juce::Timer
{
public:
    explicit NodesView (AppContext& ctx);
    void resized() override;
    void paint (juce::Graphics&) override;

    std::function<void (const juce::String& mac)> onRenameRequest;

private:
    int getNumRows() override;
    void paintRowBackground (juce::Graphics&, int row, int w, int h, bool selected) override;
    void paintCell (juce::Graphics&, int row, int col, int w, int h, bool selected) override;
    void cellClicked (int row, int col, const juce::MouseEvent&) override;
    void cellDoubleClicked (int row, int col, const juce::MouseEvent&) override;
    void selectedRowsChanged (int lastRow) override;
    void timerCallback() override;

    AppContext& ctx;
    juce::TableListBox table;
    juce::TextButton identifyButton { "Identifier" }, renameButton { "Renommer" }, forgetButton { "Oublier" };
    juce::TextButton firmwareButton;
    std::unique_ptr<juce::FileChooser> chooser;
    void chooseFirmware();
    juce::Label hint;
    std::vector<NodeInfo> snap;
};
