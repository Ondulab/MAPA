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
};
} // namespace MapaTheme
