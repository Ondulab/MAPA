#pragma once

#include <JuceHeader.h>
#include "ui/MapaTheme.h"
#include "core/Text.h"

/**
 * Boîte de dialogue MAPA : un calque sombre sur toute la fenêtre et un panneau centré, même idiome
 * que les boîtes de Sp3ctra. Titre, message, champs de saisie, listes, liens et boutons ; Échap
 * annule, Entrée valide le bouton principal ; la boîte se détruit à la fermeture. Remplace
 * juce::AlertWindow et les boîtes natives.
 *
 *   MapaDialog::info (this, "Titre", "Message");
 *   MapaDialog::confirm (this, "Oublier « Merle » ?", "…", "Oublier", [] (bool ok) { … });
 *   MapaDialog::input (this, "Renommer", {}, "Nom", "Merle", "Renommer", [] (const juce::String& s) { … });
 *   auto& d = MapaDialog::create (this, "Réseau Wi-Fi", "…");
 *   d.addTextEditor ("ssid", {}, "Réseau"); d.addButton ("Appliquer", 1, true); d.addButton ("Annuler", 0);
 *   d.onResult = [] (MapaDialog& d, int r) { … d.textEditorContents ("ssid") … }; d.show();
 */
class MapaDialog : public juce::Component
{
public:
    static MapaDialog& create (juce::Component* parent, const juce::String& title, const juce::String& message = {})
    {
        auto* d = new MapaDialog (title, message);
        d->host = parent != nullptr ? parent->getTopLevelComponent() : nullptr;
        return *d;
    }

    static void info (juce::Component* parent, const juce::String& title, const juce::String& message)
    {
        auto& d = create (parent, title, message);
        d.addButton ("Fermer", 0, true);
        d.show();
    }

    static void confirm (juce::Component* parent, const juce::String& title, const juce::String& message,
                         const juce::String& okText, std::function<void (bool)> callback)
    {
        auto& d = create (parent, title, message);
        d.addButton (okText, 1, true);
        d.addButton ("Annuler", 0);
        d.onResult = [callback] (MapaDialog&, int r) { if (callback) callback (r == 1); };
        d.show();
    }

    static void input (juce::Component* parent, const juce::String& title, const juce::String& message,
                       const juce::String& label, const juce::String& initial, const juce::String& okText,
                       std::function<void (const juce::String&)> callback)
    {
        auto& d = create (parent, title, message);
        d.addTextEditor ("value", initial, label);
        d.addButton (okText, 1, true);
        d.addButton ("Annuler", 0);
        d.onResult = [callback] (MapaDialog& dlg, int r) {
            if (r == 1 && callback) callback (dlg.textEditorContents ("value").trim());
        };
        d.show();
    }

    void addTextEditor (const juce::String& name, const juce::String& initial, const juce::String& label, bool password = false)
    {
        auto f = std::make_unique<Field>();
        f->name = name;
        f->label = label;
        auto* e = new juce::TextEditor (name, password ? (juce::juce_wchar) 0x2022 : 0);
        e->setFont (juce::FontOptions (MapaTheme::kFontLabel));
        e->setText (initial, false);
        e->setSelectAllWhenFocused (true);
        e->onReturnKey = [this] { if (primaryResult.has_value()) finish (*primaryResult); };
        e->onEscapeKey = [this] { finish (cancelResult); };
        f->editor.reset (e);
        addAndMakeVisible (*e);
        fields.push_back (std::move (f));
    }

    void addComboBox (const juce::String& name, const juce::StringArray& items, const juce::String& label, int selectedIndex = 0)
    {
        auto f = std::make_unique<Field>();
        f->name = name;
        f->label = label;
        auto* c = new juce::ComboBox (name);
        for (int i = 0; i < items.size(); ++i) c->addItem (items[i], i + 1);
        c->setSelectedItemIndex (juce::jlimit (0, juce::jmax (0, items.size() - 1), selectedIndex), juce::dontSendNotification);
        f->combo.reset (c);
        addAndMakeVisible (*c);
        fields.push_back (std::move (f));
    }

    void addLink (const juce::String& text, const juce::String& url)
    {
        auto* l = links.add (new juce::HyperlinkButton (text, juce::URL (url)));
        styleLink (*l);
    }

    /** Lien local : ferme la boîte puis exécute l'action avec la fenêtre hôte (par exemple ouvrir une autre boîte). */
    void addAction (const juce::String& text, std::function<void (juce::Component*)> action)
    {
        auto* l = links.add (new juce::HyperlinkButton (text, juce::URL()));
        styleLink (*l);
        l->onClick = [this, action] { auto* h = host; finish (cancelResult); if (action) action (h); };
    }

    void addButton (const juce::String& text, int result, bool primary = false)
    {
        auto* b = buttons.add (new juce::TextButton (text));
        b->onClick = [this, result] { finish (result); };
        if (primary)
        {
            primaryResult = result;
            b->setColour (juce::TextButton::buttonColourId, MapaTheme::kHandle);
            b->setColour (juce::TextButton::textColourOffId, juce::Colours::black);
        }
        addAndMakeVisible (b);
    }

    void setCancelResult (int r) { cancelResult = r; }
    void setWidth (int w) { width = w; }

    /** Paragraphe titré (boîtes d'aide) : titre en gras, corps en texte atténué. */
    void addParagraph (const juce::String& heading, const juce::String& body) { paragraphs.push_back ({ heading, body, {} }); }

    /** Contenu vivant (état qui change pendant que la boîte est ouverte, ex. mise à jour), sous les paragraphes,
     *  sur toute la largeur intérieure. La boîte en devient propriétaire ; un clic hors du panneau ne la ferme plus. */
    void addContent (std::unique_ptr<juce::Component> c, int height)
    {
        addAndMakeVisible (*c);
        contents.push_back ({ std::move (c), height });
    }

    juce::String textEditorContents (const juce::String& name) const
    {
        for (auto& f : fields) if (f->name == name && f->editor != nullptr) return f->editor->getText();
        return {};
    }

    int comboSelectedIndex (const juce::String& name) const
    {
        for (auto& f : fields) if (f->name == name && f->combo != nullptr) return f->combo->getSelectedItemIndex();
        return -1;
    }

    /** Appelé une fois, avant la destruction ; la boîte est encore lisible. */
    std::function<void (MapaDialog&, int)> onResult;

    void show()
    {
        if (host == nullptr) { delete this; return; }
        host->addAndMakeVisible (this);
        setBounds (host->getLocalBounds());
        setWantsKeyboardFocus (true);
        layout();
        toFront (true);
        if (! fields.empty() && fields.front()->editor != nullptr) fields.front()->editor->grabKeyboardFocus();
        else grabKeyboardFocus();
    }

    void paint (juce::Graphics& g) override
    {
        using namespace MapaTheme;
        g.fillAll (juce::Colours::black.withAlpha (0.45f));
        const auto p = panelBounds.toFloat();
        g.setColour (kPanel);
        g.fillRoundedRectangle (p, kRadiusLarge);
        g.setColour (kBorder);
        g.drawRoundedRectangle (p.reduced (0.5f), kRadiusLarge, 1.0f);

        g.setColour (kText);
        g.setFont (juce::FontOptions (kFontWindowTitle, juce::Font::bold));
        g.drawText (title, titleArea, juce::Justification::centredLeft);
        if (message.isNotEmpty())
        {
            g.setColour (kTextMuted);
            messageLayout().draw (g, messageArea.toFloat());
        }
        for (auto& para : paragraphs)
        {
            auto a = para.area;
            g.setColour (kText);
            g.setFont (juce::FontOptions (kFontLabel, juce::Font::bold));
            g.drawText (para.heading, a.removeFromTop (kParagraphTitleH), juce::Justification::centredLeft);
            layoutFor (para.body).draw (g, a.toFloat());
        }
        g.setColour (kTextMuted);
        g.setFont (juce::FontOptions (kFontSmall));
        for (auto& f : fields) g.drawText (f->label, f->labelArea, juce::Justification::centredLeft);
    }

    void resized() override { layout(); }
    void parentSizeChanged() override { if (host != nullptr) setBounds (host->getLocalBounds()); }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! panelBounds.contains (e.getPosition()) && fields.empty() && contents.empty()) finish (cancelResult);
    }

    bool keyPressed (const juce::KeyPress& k) override
    {
        if (k == juce::KeyPress::escapeKey) { finish (cancelResult); return true; }
        if (k == juce::KeyPress::returnKey && primaryResult.has_value()) { finish (*primaryResult); return true; }
        return true; // rien ne traverse la boîte (Espace = PLAY dans la fenêtre principale)
    }

private:
    MapaDialog (const juce::String& t, const juce::String& m) : title (t), message (m) { setInterceptsMouseClicks (true, true); }

    struct Field
    {
        juce::String name, label;
        std::unique_ptr<juce::TextEditor> editor;
        std::unique_ptr<juce::ComboBox> combo;
        juce::Rectangle<int> labelArea;
    };

    void styleLink (juce::HyperlinkButton& l)
    {
        l.setFont (juce::FontOptions (MapaTheme::kFontLabel), false, juce::Justification::centredLeft);
        l.setColour (juce::HyperlinkButton::textColourId, MapaTheme::kCyan);
        addAndMakeVisible (l);
    }

    juce::TextLayout layoutFor (const juce::String& text) const
    {
        juce::AttributedString s;
        s.setJustification (juce::Justification::topLeft);
        s.append (text, juce::FontOptions (MapaTheme::kFontLabel), MapaTheme::kTextMuted);
        juce::TextLayout l;
        l.createLayout (s, (float) juce::jmax (40, panelWidth() - 2 * kPadding));
        return l;
    }
    juce::TextLayout messageLayout() const { return layoutFor (message); }

    int panelWidth() const { return width > 0 ? width : (fields.empty() ? 440 : 480); }

    void layout()
    {
        using namespace MapaTheme;
        const int w = panelWidth();
        const int inner = w - 2 * kPadding;
        int h = kPadding + 26;
        const int messageH = message.isNotEmpty() ? (int) std::ceil (messageLayout().getHeight()) + 12 : 0;
        h += 6 + messageH;
        for (auto& p : paragraphs) h += kParagraphTitleH + (int) std::ceil (layoutFor (p.body).getHeight()) + 12;
        for (auto& c : contents) h += c.height + kGap;
        for (auto& f : fields) { juce::ignoreUnused (f); h += 18 + kControlH + kGap; }
        if (! fields.empty()) h += 4;
        h += links.size() * 24;
        if (! links.isEmpty()) h += 6;
        if (! buttons.isEmpty()) h += 12 + kControlH + 4;
        h += kPadding;

        auto area = getLocalBounds();
        panelBounds = juce::Rectangle<int> (w, h).withCentre (area.getCentre());
        panelBounds.setPosition (juce::jmax (0, panelBounds.getX()), juce::jmax (0, panelBounds.getY()));

        auto r = panelBounds.reduced (kPadding);
        titleArea = r.removeFromTop (26);
        r.removeFromTop (6);
        messageArea = r.removeFromTop (messageH);
        for (auto& p : paragraphs) { p.area = r.removeFromTop (kParagraphTitleH + (int) std::ceil (layoutFor (p.body).getHeight())); r.removeFromTop (12); }
        for (auto& c : contents) { c.component->setBounds (r.removeFromTop (c.height)); r.removeFromTop (kGap); }
        for (auto& f : fields)
        {
            f->labelArea = r.removeFromTop (18);
            auto c = r.removeFromTop (kControlH);
            if (f->editor != nullptr) f->editor->setBounds (c);
            if (f->combo != nullptr) f->combo->setBounds (c);
            r.removeFromTop (kGap);
        }
        if (! fields.empty()) r.removeFromTop (4);
        for (auto* l : links) l->setBounds (r.removeFromTop (24).withWidth (inner));
        if (! links.isEmpty()) r.removeFromTop (6);
        if (! buttons.isEmpty())
        {
            auto row = r.removeFromBottom (kControlH + 4);
            for (int i = 0; i < buttons.size(); ++i) // le principal (premier ajouté) à droite
            {
                auto* b = buttons[i];
                const int bw = juce::jmax (90, (int) std::ceil (juce::GlyphArrangement::getStringWidth (b->getLookAndFeel().getTextButtonFont (*b, kControlH), b->getButtonText())) + 2 * 14);
                b->setBounds (row.removeFromRight (bw).reduced (0, 2));
                row.removeFromRight (kGap);
            }
        }
    }

    void finish (int result)
    {
        if (finished) return;
        finished = true;
        if (onResult) onResult (*this, result);
        juce::MessageManager::callAsync ([sp = juce::Component::SafePointer<MapaDialog> (this)] {
            if (sp == nullptr) return;
            if (auto* p = sp->getParentComponent()) p->removeChildComponent (sp.getComponent());
            delete sp.getComponent();
        });
    }

    struct Paragraph { juce::String heading, body; juce::Rectangle<int> area; };
    struct Content { std::unique_ptr<juce::Component> component; int height = 0; };
    static constexpr int kPadding = 20, kParagraphTitleH = 20;
    juce::Component* host = nullptr;
    juce::String title, message;
    std::vector<Paragraph> paragraphs;
    std::vector<Content> contents;
    int width = 0;
    std::vector<std::unique_ptr<Field>> fields;
    juce::OwnedArray<juce::HyperlinkButton> links;
    juce::OwnedArray<juce::TextButton> buttons;
    std::optional<int> primaryResult;
    int cancelResult = 0;
    bool finished = false;
    juce::Rectangle<int> panelBounds, titleArea, messageArea;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MapaDialog)
};
