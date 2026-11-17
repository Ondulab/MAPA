#pragma once
#include "midi/MidiLearn.h"
#include "midi/MidiScope.h"
#include "ui/MapaTheme.h"
#include "core/Text.h"

// Même geste que Sp3ctra : clic droit sur le contrôle, learn / affectation CC /
// suppression ; point ambre persistant. Le clic droit ne change jamais la valeur.
// Portée « oiseau sélectionné » : la cible sans mac vaut pour l'oiseau sélectionné ; le point ambre
// et le mode Map tiennent compte des deux portées.
template<class Base> class MidiControl : public Base
{
public:
    using Base::Base;
    void bind(MidiLearn& engine, MidiLearn::Target t, juce::String name={}) { midi=&engine; target=std::move(t); scopeName=std::move(name); }
    void setScopeName(const juce::String& name) { scopeName=name; }
    void mouseDown(const juce::MouseEvent& e) override
    {
        if(e.mods.isPopupMenu() && midi) { midi->showMenu(target,this,scopeName); return; }
        if(midi && midi->mapMode()) { // mode Map : un clic arme le learn au lieu d'agir
            const auto eff=midi->effectiveTarget(target);
            if(midi->learningTarget() && *midi->learningTarget()==eff) midi->cancelLearn(); else midi->startLearn(eff);
            return;
        }
        Base::mouseDown(e);
    }
    void mouseUp(const juce::MouseEvent& e) override
    {
        if(e.mods.isPopupMenu() || (midi && midi->mapMode())) return;
        Base::mouseUp(e);
    }
    void paintOverChildren(juce::Graphics& g) override
    {
        if(!midi) return;
        MidiLearn::Target selectedScope=target;if(MidiScope::isScoped(target.kind))selectedScope.mac.clear();
        const auto learning=midi->learningTarget();
        const bool armed=learning && (*learning==target || *learning==selectedScope);
        const auto own=midi->describe(target), sel=target.mac.isNotEmpty()?midi->describe(selectedScope):juce::String();
        if(midi->mapMode()) {
            g.setColour(MapaTheme::kMidi.withAlpha(armed?.30f:.10f));g.fillRoundedRectangle(this->getLocalBounds().toFloat().reduced(1),4);
            g.setColour(MapaTheme::kMidi);g.drawRoundedRectangle(this->getLocalBounds().toFloat().reduced(1),4,armed?2.0f:1.0f);
            juce::String text=sel.isNotEmpty()?sel+" sél."_u8:own.isNotEmpty()?own:juce::String("—"_u8);
            g.setFont(juce::FontOptions(MapaTheme::kFontSmall,juce::Font::bold));g.setColour(MapaTheme::kMidi);
            g.drawFittedText(text,this->getLocalBounds().reduced(4,2),juce::Justification::topLeft,1);
            return;
        }
        if(armed || own.isNotEmpty() || sel.isNotEmpty()) {
            g.setColour(MapaTheme::kMidi);
            if(armed) g.drawRoundedRectangle(this->getLocalBounds().toFloat().reduced(1),4,1.5f);
            else if(sel.isNotEmpty()) g.fillEllipse((float)this->getWidth()-10,2,7,7); // plein : portée oiseau sélectionné
            else g.drawEllipse((float)this->getWidth()-9.5f,2.5f,6,6,1.5f);          // creux : cet oiseau seulement
        }
    }
private:
    MidiLearn* midi=nullptr;
    MidiLearn::Target target;
    juce::String scopeName;
};
using MidiSlider=MidiControl<juce::Slider>;
using MidiButton=MidiControl<juce::TextButton>;
using MidiToggle=MidiControl<juce::ToggleButton>;
