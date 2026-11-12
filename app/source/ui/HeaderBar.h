#pragma once

#include <JuceHeader.h>

#include "core/AppContext.h"

/** Bandeau supérieur : logo, mode, transport, horloge, état réseau/MIDI, fader maître. */
class HeaderBar : public juce::Component, private juce::Timer
{
public:
    explicit HeaderBar (AppContext& ctx);
    ~HeaderBar() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;

    std::function<void()> onPlay, onStop;

private:
    void timerCallback() override;
    void showMasterMidiMenu();

    AppContext& ctx;
    juce::TextButton playButton { juce::CharPointer_UTF8 ("\xe2\x96\xb6  PLAY") };
    juce::TextButton stopButton { juce::CharPointer_UTF8 ("\xe2\x96\xa0  STOP") };
    juce::Slider masterFader { juce::Slider::LinearHorizontal, juce::Slider::NoTextBox };
    juce::Label masterLabel;

    juce::String clockText, netText, midiText, cueText;
    bool midiActive = false;
    juce::Rectangle<int> textArea;
};
