#pragma once

#include <JuceHeader.h>
#include "core/Text.h"

/** Formats communs des nombres affichés : une seule écriture pour les tailles, les durées et les décibels. */
namespace Format
{
/** 327 ko · 60.0 Mo · 28.0 Go (point décimal, comme sur les appareils audio). */
inline juce::String bytes (juce::int64 b)
{
    if (b >= 1000000000) return juce::String ((double) b / 1.0e9, 1) + " Go";
    if (b >= 1000000)    return juce::String ((double) b / 1.0e6, 1) + " Mo";
    return juce::String ((double) b / 1.0e3, 0) + " ko";
}

inline juce::String megabytes (juce::int64 mb) { return bytes (mb * 1000000); }

/** 3:46 · 0:02 · 1:02:10 */
inline juce::String duration (double seconds)
{
    const int total = (int) std::round (juce::jmax (0.0, seconds));
    const int h = total / 3600, m = (total / 60) % 60, s = total % 60;
    return (h > 0 ? juce::String (h) + ":" + juce::String (m).paddedLeft ('0', 2) : juce::String (m)) + ":" + juce::String (s).paddedLeft ('0', 2);
}
} // namespace Format
