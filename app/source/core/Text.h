#pragma once

#include <JuceHeader.h>

/**
 * Littéral UTF-8 → juce::String : "Nœuds"_u8.
 * juce::String (const char*) suppose de l'ASCII ; tout texte accentué de l'UI
 * doit passer par ce suffixe (ou juce::CharPointer_UTF8).
 */
inline juce::String operator""_u8 (const char* s, size_t n)
{
    return juce::String::fromUTF8 (s, (int) n);
}
