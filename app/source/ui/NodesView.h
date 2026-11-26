#pragma once

#include <JuceHeader.h>
#include <optional>

#include "core/AppContext.h"
#include "core/Text.h"

/**
 * Onglet Oiseaux (fusion des anciens onglets Fichiers et Oiseaux, 16/11/2026) : à gauche la bibliothèque de la
 * session (glisser-déposer des WAV) et sa présence sur les oiseaux, à droite une ligne par oiseau : état, bibliothèque
 * sur la SD, transfert, firmware. « Synchroniser les SD » copie toute la bibliothèque sur chaque oiseau (26/11/2026,
 * plus de fichier affecté par oiseau) sans effacer les fichiers des autres sessions. Les colonnes techniques (IP, RSSI, RTT, décalage, codec, PSRAM, MAC) s'affichent avec
 * « Détails ». Gestion du parc en bas : identifier, renommer, oublier, USB, Wi-Fi, firmware.
 */
class NodesView : public juce::Component, public juce::FileDragAndDropTarget, private juce::TableListBoxModel, private juce::Timer
{
public:
    explicit NodesView (AppContext& ctx);
    ~NodesView() override;
    void resized() override;
    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;

    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;
    void fileDragEnter (const juce::StringArray&, int, int) override { dragOver = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override { dragOver = false; repaint(); }

private:
    class LibraryModel;

    int getNumRows() override;
    void paintRowBackground (juce::Graphics&, int row, int w, int h, bool selected) override;
    void paintCell (juce::Graphics&, int row, int col, int w, int h, bool selected) override;
    juce::String getCellTooltip (int row, int col) override;
    void cellClicked (int row, int col, const juce::MouseEvent&) override;
    void cellDoubleClicked (int row, int col, const juce::MouseEvent&) override;
    void selectedRowsChanged (int lastRow) override;
    void timerCallback() override;
    std::optional<NodeInfo> selected() const;
    void showDetails (bool);
    void addFiles (const juce::Array<juce::File>&);
    void chooseFiles();
    void chooseFirmware();
    void chooseFirmwareFile();
    void sendFirmware (const juce::File& bin, const juce::StringArray& macs, const juce::String& what);
    /** Oiseaux en ligne dont le firmware est plus ancien que celui intégré à l'app. */
    juce::StringArray olderBirds() const;
    void configureWifi();
    void flashUsb();

    AppContext& ctx;
    juce::TableListBox table;
    std::unique_ptr<LibraryModel> libModel;
    juce::TableListBox libTable;
    juce::Label libTitle, birdsTitle, hint;
    juce::TextButton addButton { "Ajouter des fichiers…"_u8 }, removeButton { "Retirer" };
    juce::TextButton syncButton { "Synchroniser les SD" }, cancelButton { "Annuler" };
    juce::ToggleButton detailsButton { "Détails techniques"_u8 };
    juce::TextButton identifyButton { "Identifier" }, renameButton { "Renommer…"_u8 }, forgetButton { "Oublier…"_u8 };
    juce::TextButton cardButton { "Carte SD…"_u8 }, planButton { "Prévoir un oiseau"_u8 };
    void exportCard();
    juce::TextButton firmwareButton, wifiButton, usbButton;
    std::unique_ptr<juce::FileChooser> chooser;
    std::unique_ptr<juce::DialogWindow> usbDialog;
    std::vector<NodeInfo> snap;
    juce::File embeddedBin;      // image d'application intégrée à l'app (OTA Wi-Fi), File() sinon
    juce::String embeddedFw;     // sa version x.y.z
    bool dragOver = false;
};
