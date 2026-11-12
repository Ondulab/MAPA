#pragma once

#include <JuceHeader.h>

#include "core/AppContext.h"

/**
 * Vue Fichiers : bibliothèque du projet (glisser-déposer des WAV), affectation
 * d'un fichier à chaque nœud, état sur la SD et synchronisation différentielle.
 */
class FilesView : public juce::Component, public juce::FileDragAndDropTarget, private juce::Timer
{
public:
    explicit FilesView (AppContext& ctx);
    ~FilesView() override;

    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;

    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;
    void fileDragEnter (const juce::StringArray&, int, int) override { dragOver = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override { dragOver = false; repaint(); }

private:
    class LibraryModel;
    class NodesModel;

    void timerCallback() override;
    void addFiles (const juce::Array<juce::File>& files);
    void chooseFiles();

    AppContext& ctx;
    juce::TextButton addButton { juce::CharPointer_UTF8 ("Ajouter des fichiers\xe2\x80\xa6") };
    juce::TextButton removeButton { "Retirer" };
    juce::TextButton syncButton { "Synchroniser tout" };
    juce::TextButton cancelButton { "Annuler" };
    juce::Label hint;
    juce::Label libTitle, nodesTitle;
    std::unique_ptr<LibraryModel> libModel;
    std::unique_ptr<NodesModel> nodesModel;
    juce::TableListBox libTable, nodesTable;
    std::unique_ptr<juce::FileChooser> chooser;
    bool dragOver = false;
};
