#pragma once

#include <JuceHeader.h>

#include "core/AppContext.h"

/** Une tranche par nœud : fader (MIDI learn au clic droit), vumètre, mute/solo, identifier. */
class MixerStrip : public juce::Component
{
public:
    MixerStrip (AppContext& ctx, const juce::String& mac);
    ~MixerStrip() override;

    void update (const NodeInfo& n, bool online);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;

    const juce::String mac;

private:
    AppContext& ctx;
    juce::Slider fader { juce::Slider::LinearVertical, juce::Slider::NoTextBox };
    juce::TextButton muteButton { "M" }, soloButton { "S" }, identButton { "ID" };
    NodeInfo info;
    bool online = false;
    juce::String midiDesc;
    juce::Rectangle<int> meterArea, titleArea, dbArea, statusArea;
};

class MixerView : public juce::Component, private juce::Timer
{
public:
    explicit MixerView (AppContext& ctx);
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;

    AppContext& ctx;
    juce::Viewport viewport;
    juce::Component content;
    std::vector<std::unique_ptr<MixerStrip>> strips;
};
