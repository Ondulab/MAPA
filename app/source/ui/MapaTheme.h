#pragma once

#include <JuceHeader.h>

/**
 * Tokens graphiques MAPA — repris de la charte Sp3ctra
 * (Sp3ctra_VST/docs/CHARTE_GRAPHIQUE.md) et de la maquette
 * app/maquette/mapa_master.html. Aucun nombre magique de couleur ailleurs.
 */
namespace MapaTheme
{
inline const juce::Colour kBg        { 0xff1e1e1e };
inline const juce::Colour kPanel     { 0xff282828 };
inline const juce::Colour kFrame     { 0xff20202a };
inline const juce::Colour kSurface   { 0xff181820 };
inline const juce::Colour kBorder    { 0xff3a3a3a };
inline const juce::Colour kGrid      { 0xff2a2a34 };
inline const juce::Colour kText      { 0xffb8c4d0 };
inline const juce::Colour kTextMuted { 0xff888888 };
inline const juce::Colour kHint      { 0xff55606f };
inline const juce::Colour kHandle    { 0xffdcff3c }; // ce qu'on touche (lime)
inline const juce::Colour kHandleHot { 0xffffffff };
inline const juce::Colour kCyan      { 0xff00d9ff };
inline const juce::Colour kMagenta   { 0xffff2ed0 };
inline const juce::Colour kViolet    { 0xffb44dff };
inline const juce::Colour kAmber     { 0xffffb020 };
inline const juce::Colour kGreen     { 0xff45ff8c };
inline const juce::Colour kRed       { 0xffff4d4d };
inline const juce::Colour kMidi      { 0xffe0a24a }; // ambre MIDI (mappé / learn)

/** Échelle typographique unique de l'app (passe de cohérence du 15/11/2026) : tout texte passe par un de
 *  ces tokens, aucune taille littérale dans ui/. Lisible à 50 cm. */
constexpr float kFontTitle       = 22.0f; // logo
constexpr float kFontWindowTitle = 18.0f; // titres des boîtes (À propos, Crédits, Aide, confirmations)
constexpr float kFontClock       = 20.0f; // horloge (police mono)
constexpr float kFontSection     = 14.0f; // titres de section, en-têtes de tableau, onglets
constexpr float kFontLabel       = 13.0f; // texte courant : étiquettes, cellules, menus, valeurs, messages
constexpr float kFontButton      = 12.0f; // texte des boutons, quelle que soit leur hauteur
constexpr float kFontSmall       = 11.0f; // auxiliaire : ligne d'état, astuces, dB sous les faders, infobulles
constexpr float kFontMono        = 12.0f; // journal, MAC et IP (police mono)

/** Métriques communes : une seule hauteur de contrôle, un pas de ligne, des marges nommées. */
constexpr int kControlH = 26, kRowH = 28, kPad = 8, kGap = 6, kHPad = 10;
constexpr int kHeaderH = 64, kStatusH = 20, kTabH = 30, kMasterW = 90, kStripW = 68, kLogH = 96;
constexpr float kRadius = 4.0f, kRadiusLarge = 6.0f;

inline juce::FontOptions monoFont (float height) { return { juce::Font::getDefaultMonospacedFontName(), height, juce::Font::plain }; }

/** Palette d'identité des nœuds (oiseaux), même ordre que la maquette. */
inline juce::Colour nodePalette (int i)
{
    static const juce::uint32 pal[] = { 0xff00d9ff, 0xffff2ed0, 0xffb44dff, 0xffffb020,
                                        0xff45ff8c, 0xffff6b6b, 0xff5ad1c8, 0xfff07cff,
                                        0xff9fa8ff, 0xffffd56b, 0xff7dff6b, 0xffff9a4d };
    return juce::Colour (pal[(size_t) juce::jmax (0, i) % std::size (pal)]);
}

/** Fader : position normalisée 0..1 <-> dB (-60 = -inf .. +6), 0 dB vers 80 %. */
inline juce::NormalisableRange<double> faderRange()
{
    juce::NormalisableRange<double> r (-60.0, 6.0, 0.1);
    r.setSkewForCentre (-15.0);
    return r;
}

/** Master : -60 = -inf .. 0 dB. Au-delà de 0 dB, le numérique écrête (le gain d'une tranche suffit à remonter
 *  un fichier faible) ; le volume d'écoute se règle par le niveau de sortie analogique de chaque oiseau. */
constexpr float kMasterMaxDb = 0.0f;
inline juce::NormalisableRange<double> masterRange()
{
    juce::NormalisableRange<double> r (-60.0, kMasterMaxDb, 0.1);
    r.setSkewForCentre (-15.0);
    return r;
}

inline float dbToGain (float db) { return db <= -60.0f ? 0.0f : std::pow (10.0f, db / 20.0f); }

inline juce::String formatDb (float db)
{
    if (db <= -60.0f) return juce::String (juce::CharPointer_UTF8 ("-\xe2\x88\x9e"));
    return (db > 0 ? "+" : "") + juce::String (db, 1);
}

class LookAndFeel : public juce::LookAndFeel_V4
{
public:
    LookAndFeel()
    {
        auto scheme = juce::LookAndFeel_V4::getDarkColourScheme();
        scheme.setUIColour (ColourScheme::windowBackground, kBg);
        scheme.setUIColour (ColourScheme::widgetBackground, kPanel);
        scheme.setUIColour (ColourScheme::menuBackground, kPanel);
        scheme.setUIColour (ColourScheme::outline, kBorder);
        scheme.setUIColour (ColourScheme::defaultText, kText);
        scheme.setUIColour (ColourScheme::defaultFill, kHandle);
        scheme.setUIColour (ColourScheme::highlightedText, juce::Colours::black);
        scheme.setUIColour (ColourScheme::highlightedFill, kHandle);
        scheme.setUIColour (ColourScheme::menuText, kText);
        setColourScheme (scheme);

        setColour (juce::TextButton::buttonColourId, kPanel);
        setColour (juce::TextButton::buttonOnColourId, kHandle);
        setColour (juce::TextButton::textColourOffId, kText);
        setColour (juce::TextButton::textColourOnId, juce::Colours::black);
        setColour (juce::Slider::thumbColourId, kHandle);
        setColour (juce::Slider::trackColourId, kHandle.withAlpha (0.35f));
        setColour (juce::Slider::backgroundColourId, kSurface);
        setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        setColour (juce::Label::textColourId, kText);
        setColour (juce::TabbedButtonBar::tabTextColourId, kTextMuted);
        setColour (juce::TabbedButtonBar::frontTextColourId, kHandle);
        setColour (juce::TabbedComponent::outlineColourId, kBorder);
        setColour (juce::ListBox::backgroundColourId, kBg);
        setColour (juce::TableHeaderComponent::backgroundColourId, kPanel);
        setColour (juce::TableHeaderComponent::textColourId, kTextMuted);
        setColour (juce::TableHeaderComponent::outlineColourId, kBorder);
        setColour (juce::TextEditor::backgroundColourId, kSurface);
        setColour (juce::TextEditor::outlineColourId, kBorder);
        setColour (juce::TextEditor::textColourId, kText);
        setColour (juce::ToggleButton::tickColourId, kHandle);
    }

    // --- polices : une seule échelle, quelle que soit la hauteur du contrôle (JUCE dérive sinon 14 à 18 px)
    juce::Font getTextButtonFont (juce::TextButton&, int) override { return juce::FontOptions (kFontButton); }
    juce::Font getPopupMenuFont() override { return juce::FontOptions (kFontLabel); }
    juce::Font getTabButtonFont (juce::TabBarButton&, float) override { return juce::FontOptions (kFontSection); }
    juce::Font getComboBoxFont (juce::ComboBox&) override { return juce::FontOptions (kFontLabel); }
    juce::Font getAlertWindowTitleFont() override { return juce::FontOptions (kFontWindowTitle, juce::Font::bold); }
    juce::Font getAlertWindowMessageFont() override { return juce::FontOptions (kFontLabel); }
    juce::Font getAlertWindowFont() override { return juce::FontOptions (kFontLabel); }
    juce::Font getSliderPopupFont (juce::Slider&) override { return juce::FontOptions (kFontLabel); }
    juce::Label* createSliderTextBox (juce::Slider& s) override
    {
        auto* l = juce::LookAndFeel_V4::createSliderTextBox (s);
        l->setFont (juce::FontOptions (kFontLabel));
        return l;
    }

    // --- boutons : rayon commun, fond adouci au survol, bordure de la charte
    void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& background, bool highlighted, bool down) override
    {
        const auto bounds = b.getLocalBounds().toFloat().reduced (0.5f);
        auto base = background.withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.5f);
        if (down || highlighted) base = base.contrasting (down ? 0.18f : 0.06f);
        g.setColour (base);
        g.fillRoundedRectangle (bounds, kRadius);
        g.setColour (kBorder.withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.5f));
        g.drawRoundedRectangle (bounds, kRadius, 1.0f);
    }

    // --- faders verticaux : même grammaire que les barres d'effets, sans poignée (piste, remplissage lime 30/40/50 %,
    //     liseré 35/70/100 %, bord de valeur lime puis blanc au glisser, repère discret à 0 dB)
    void drawLinearSlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float minPos, float maxPos,
                           juce::Slider::SliderStyle style, juce::Slider& s) override
    {
        if (style != juce::Slider::LinearVertical)
        {
            juce::LookAndFeel_V4::drawLinearSlider (g, x, y, w, h, pos, minPos, maxPos, style, s);
            return;
        }
        const auto r = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h);
        const bool enabled = s.isEnabled(), drag = s.isMouseButtonDown(), hot = drag || s.isMouseOverOrDragging();
        const auto accent = s.findColour (juce::Slider::thumbColourId);
        g.setColour (kSurface);
        g.fillRoundedRectangle (r, kRadius);
        const float fill = ! enabled ? .12f : drag ? .50f : hot ? .40f : .30f, edge = ! enabled ? .25f : drag ? 1.0f : hot ? .70f : .35f;
        g.setColour (accent.withAlpha (fill));
        if (r.getBottom() - pos > 1) g.fillRoundedRectangle (r.getX() + 1, pos, r.getWidth() - 2, r.getBottom() - pos - 1, kRadius - 1);
        if (s.getMinimum() < 0 && s.getMaximum() > 0)
        {
            const float zero = r.getY() + r.getHeight() * (1.0f - (float) s.valueToProportionOfLength (0.0));
            g.setColour (kTextMuted.withAlpha (.6f));
            g.fillRect (r.getX() + 2, zero - .5f, r.getWidth() - 4, 1.0f);
        }
        g.setColour (accent.withAlpha (edge));
        g.drawRoundedRectangle (r.reduced (.5f), kRadius, 1.0f);
        g.setColour (drag ? kHandleHot : enabled ? accent : kTextMuted);
        g.fillRoundedRectangle (r.getX() + 1, pos - 1.5f, r.getWidth() - 2, 3.0f, 1.5f);
    }
    int getSliderThumbRadius (juce::Slider& s) override
    {
        return s.getSliderStyle() == juce::Slider::LinearVertical ? 2 : juce::LookAndFeel_V4::getSliderThumbRadius (s);
    }
    juce::Slider::SliderLayout getSliderLayout (juce::Slider& s) override
    {
        auto layout = juce::LookAndFeel_V4::getSliderLayout (s);
        if (s.getSliderStyle() == juce::Slider::LinearVertical) // piste pleine hauteur : pas de marge réservée à une poignée
        {
            auto b = s.getLocalBounds();
            if (s.getTextBoxPosition() == juce::Slider::TextBoxBelow) layout.textBoxBounds = b.removeFromBottom (s.getTextBoxHeight());
            layout.sliderBounds = b;
        }
        return layout;
    }

    // --- en-têtes de tableau
    void drawTableHeaderColumn (juce::Graphics& g, juce::TableHeaderComponent& header, const juce::String& columnName,
                                int, int width, int height, bool isMouseOver, bool isMouseDown, int columnFlags) override
    {
        const auto highlight = header.findColour (juce::TableHeaderComponent::highlightColourId);
        if (isMouseDown) g.fillAll (highlight);
        else if (isMouseOver) g.fillAll (highlight.withMultipliedAlpha (0.625f));
        auto area = juce::Rectangle<int> (width, height).reduced (4, 0);
        if ((columnFlags & (juce::TableHeaderComponent::sortedForwards | juce::TableHeaderComponent::sortedBackwards)) != 0)
        {
            juce::Path arrow;
            arrow.addTriangle (0.0f, 0.0f, 0.5f, (columnFlags & juce::TableHeaderComponent::sortedForwards) != 0 ? -0.8f : 0.8f, 1.0f, 0.0f);
            g.setColour (kTextMuted);
            g.fillPath (arrow, arrow.getTransformToScaleToFit (area.removeFromRight (height / 2).reduced (2).toFloat(), true));
        }
        g.setColour (header.findColour (juce::TableHeaderComponent::textColourId));
        g.setFont (juce::FontOptions (kFontLabel, juce::Font::bold));
        g.drawFittedText (columnName, area, juce::Justification::centredLeft, 1);
    }

    // --- infobulles : texte courant, noir sur lime, largeur bornée
    static juce::TextLayout tooltipLayout (const juce::String& text)
    {
        juce::AttributedString s;
        s.setJustification (juce::Justification::centredLeft);
        s.append (text, juce::FontOptions (kFontLabel), juce::Colours::black);
        juce::TextLayout l;
        l.createLayout (s, 420.0f);
        return l;
    }
    juce::Rectangle<int> getTooltipBounds (const juce::String& tip, juce::Point<int> screenPos, juce::Rectangle<int> parentArea) override
    {
        const auto layout = tooltipLayout (tip);
        const int w = (int) std::ceil (layout.getWidth()) + 16, h = (int) std::ceil (layout.getHeight()) + 10;
        return juce::Rectangle<int> (screenPos.x > parentArea.getCentreX() ? screenPos.x - (w + 12) : screenPos.x + 24,
                                     screenPos.y > parentArea.getCentreY() ? screenPos.y - (h + 6) : screenPos.y + 6, w, h)
            .constrainedWithin (parentArea);
    }
    void drawTooltip (juce::Graphics& g, const juce::String& text, int width, int height) override
    {
        g.fillAll (kHandle);
        g.setColour (kBorder);
        g.drawRect (0, 0, width, height, 1);
        tooltipLayout (text).draw (g, juce::Rectangle<float> (8.0f, 5.0f, (float) width - 16.0f, (float) height - 10.0f));
    }
};
} // namespace MapaTheme
