#pragma once
#include "core/AppContext.h"
#include "ui/MidiControls.h"
class MasterStrip : public juce::Component, private juce::Timer
{
public:
    explicit MasterStrip(AppContext& c):ctx(c)
    {
        fader.setSliderStyle(juce::Slider::LinearVertical);fader.setTextBoxStyle(juce::Slider::TextBoxBelow,false,72,24);
        fader.setNormalisableRange(MapaTheme::masterRange());fader.setValue(ctx.nodes.getMasterDb(),juce::dontSendNotification);
        fader.setTextValueSuffix(" dB");fader.setDoubleClickReturnValue(true,0);fader.setScrollWheelEnabled(true);
        fader.setName("Volume master");fader.setTooltip("Volume master, 0 dB au plus · pour plus de volume : niveau de sortie de chaque oiseau (clic droit → Sortie audio) · double-clic : 0 dB"_u8);
        fader.bind(ctx.midi,{MidiLearn::Target::MasterGain,{}});fader.onValueChange=[this]{ctx.nodes.setMasterDb((float)fader.getValue());};
        addAndMakeVisible(fader);startTimerHz(10);
    }
    void resized() override {fader.setBounds(getLocalBounds().reduced(5,12).withTrimmedTop(30).withTrimmedBottom(18));}
    void paint(juce::Graphics& g) override {
        g.fillAll(MapaTheme::kPanel);g.setColour(MapaTheme::kBorder);g.drawVerticalLine(0,0,(float)getHeight());
        g.setColour(MapaTheme::kTextMuted);g.setFont(juce::FontOptions(MapaTheme::kFontSmall));g.drawText("Master",getLocalBounds().removeFromTop(35),juce::Justification::centred);
    }
private:
    void timerCallback() override {
        const auto* focus=juce::Component::getCurrentlyFocusedComponent();const bool editing=dynamic_cast<const juce::TextEditor*>(focus)&&fader.isParentOf(focus);
        if(!fader.isMouseButtonDown()&&!editing)fader.setValue(ctx.nodes.getMasterDb(),juce::dontSendNotification);repaint();
    }
    AppContext& ctx;MidiSlider fader;
};
