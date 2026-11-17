#include "ui/EffectsPanel.h"
#include "ui/MapaTheme.h"
#include "core/Text.h"
#include "mapa_protocol.h"
#include "nodes/FxSummary.h"
#include "ui/EmptyState.h"
#include "ui/MapaDialog.h"
using namespace MapaTheme;
namespace
{
using namespace FxSummary;

// Préréglages intégrés de la réverbération (anciens « points de départ »), même mécanisme que les préréglages de session.
std::vector<FxSettings::Preset> builtInPresets()
{
    std::vector<FxSettings::Preset> v;
    auto make=[](const juce::String& n,float decay,float damping,float mix,float predelay){FxSettings::Preset p;p.name=n;p.module=3;p.fx=mapa_fx_defaults();p.fx.reverb=1;p.fx.reverb_decay=decay;p.fx.reverb_damping=damping;p.fx.reverb_mix=mix;p.fx.reverb_predelay=predelay;return p;};
    v.push_back(make("Petite pièce"_u8,.6f,.65f,.15f,5));v.push_back(make("Salle",1.8f,.45f,.2f,15));v.push_back(make("Longue",4,.55f,.3f,30));
    return v;
}
juce::String whatName(int module){ return module<0 ? "chaîne entière"_u8 : name(module).toLowerCase(); }

/** « Appliquer à… » : liste à cocher des oiseaux, raccourcis Tous / En ligne / Même couleur / Aucun, résumé, application atomique par oiseau. */
class ApplyToDialog : public juce::Component
{
public:
    ApplyToDialog(AppContext& c,const juce::String& sourceMac,int moduleIndex):ctx(c),module(moduleIndex)
    {
        const double now=juce::Time::getMillisecondCounterHiRes();
        for(const auto& n:ctx.nodes.snapshot()){
            if(n.mac==sourceMac){source=n.fx;sourceName=n.displayName();sourceColour=n.colour;continue;}
            birds.push_back(n);online.push_back(n.isOnline(now,ctx.nodes.timeoutMs()));
        }
        what.addItem("Module courant : "_u8+name(juce::jmax(0,module)),1);what.addItem("Chaîne entière"_u8,2);
        what.setSelectedId(module<0?2:1,juce::dontSendNotification);what.onChange=[this]{module=what.getSelectedId()==2?-1:what.getSelectedId()==1?moduleOfTitle():module;refresh();};
        addAndMakeVisible(what);
        for(size_t i=0;i<birds.size();++i){auto* t=toggles.add(new juce::ToggleButton(birds[i].displayName()+(online[i]?juce::String():" · hors ligne"_u8)));t->onClick=[this]{refresh();};list.addAndMakeVisible(t);}
        viewport.setViewedComponent(&list,false);viewport.setScrollBarsShown(true,false);addAndMakeVisible(viewport);
        all.onClick=[this]{select([this](size_t i){return eligible[i];});};onlineBtn.onClick=[this]{select([this](size_t i){return eligible[i]&&online[i];});};
        colour.onClick=[this]{select([this](size_t i){return eligible[i]&&birds[i].colour==sourceColour;});};none.onClick=[this]{select([](size_t){return false;});};
        cancel.onClick=[this]{close();};applyBtn.onClick=[this]{apply();};
        for(auto* b:{&all,&onlineBtn,&colour,&none,&cancel,&applyBtn})addAndMakeVisible(b);
        summary.setColour(juce::Label::textColourId,kTextMuted);summary.setFont(juce::FontOptions(kFontLabel));addAndMakeVisible(summary);
        title.setFont(juce::FontOptions(kFontSection,juce::Font::bold));addAndMakeVisible(title);
        setSize(460,juce::jmin(8,(int)birds.size())*28+210);
        titleModule=juce::jmax(0,module);refresh();
    }
    void resized() override
    {
        auto r=getLocalBounds().reduced(16);title.setBounds(r.removeFromTop(26));r.removeFromTop(6);what.setBounds(r.removeFromTop(28));r.removeFromTop(8);
        auto quick=r.removeFromTop(26);const int w=quick.getWidth()/4;for(auto* b:{&all,&onlineBtn,&colour,&none}){b->setBounds(quick.removeFromLeft(w).reduced(2,0));}
        r.removeFromTop(8);auto bottom=r.removeFromBottom(30);applyBtn.setBounds(bottom.removeFromRight(110));bottom.removeFromRight(8);cancel.setBounds(bottom.removeFromRight(90));
        r.removeFromBottom(6);summary.setBounds(r.removeFromBottom(22));r.removeFromBottom(6);
        viewport.setBounds(r);list.setSize(r.getWidth()-12,(int)toggles.size()*28);
        for(int i=0;i<toggles.size();++i)toggles[i]->setBounds(0,i*28,list.getWidth(),26);
    }
    void paint(juce::Graphics& g) override {g.fillAll(kBg);g.setColour(kSurface);g.fillRoundedRectangle(viewport.getBounds().expanded(4).toFloat(),6);}
private:
    int moduleOfTitle() const {return titleModule;}
    void select(std::function<bool(size_t)> pred){for(size_t i=0;i<birds.size();++i)toggles[(int)i]->setToggleState(pred(i),juce::dontSendNotification);refresh();}
    void refresh()
    {
        eligible.assign(birds.size(),true);
        if(module>=0)for(size_t i=0;i<birds.size();++i)eligible[i]=moduleAvailable(birds[i],online[i],module);
        int count=0;juce::StringArray skipped;
        for(size_t i=0;i<birds.size();++i){auto* t=toggles[(int)i];t->setEnabled(eligible[i]);t->setTooltip(eligible[i]?juce::String():name(module)+" indisponible sur cet oiseau"_u8);
            if(!eligible[i]){t->setToggleState(false,juce::dontSendNotification);skipped.add(birds[i].displayName());}
            else if(t->getToggleState())++count;}
        title.setText("Appliquer "_u8+(module<0?"la chaîne"_u8:"le module "+name(module).toLowerCase())+" de « "_u8+sourceName+" » à…"_u8,juce::dontSendNotification);
        juce::String text=count==0?"Aucun oiseau coché"_u8:juce::String(count)+(count>1?" oiseaux recevront ":" oiseau recevra ")+whatName(module);
        if(!skipped.isEmpty())text+=" · "_u8+skipped.joinIntoString(", ")+(skipped.size()>1?" ignorés (indisponible)"_u8:" ignoré (indisponible)"_u8);
        summary.setText(text,juce::dontSendNotification);applyBtn.setEnabled(count>0);
    }
    void apply()
    {
        int count=0;juce::StringArray forcedOff;
        for(size_t i=0;i<birds.size();++i){
            if(!eligible[i]||!toggles[(int)i]->getToggleState())continue;
            auto cfg=birds[i].fx;FxSettings::copyModule(cfg,source,module);
            if(module<0)for(int m=0;m<kModules;++m)if(!moduleAvailable(birds[i],online[i],m)&&moduleOn(cfg,m)){FxParameters::set(cfg,ids[m],0);forcedOff.add(birds[i].displayName()+" : "+name(m).toLowerCase());}
            ctx.nodes.setFx(birds[i].mac,cfg);++count;
        }
        ctx.nodes.log("Effets : "_u8+whatName(module)+" de « "_u8+sourceName+" » appliqué"_u8+(module<0?"e":"")+(count>1?" à "_u8+juce::String(count)+" oiseaux":" à 1 oiseau"_u8)+(forcedOff.isEmpty()?juce::String():" · laissé OFF car indisponible : "_u8+forcedOff.joinIntoString(", ")));
        close();
    }
    void close(){if(auto* w=findParentComponentOfClass<juce::DialogWindow>())w->exitModalState(0);}
    AppContext& ctx;int module,titleModule=0;mapa_fx_config_t source=mapa_fx_defaults();juce::String sourceName;juce::Colour sourceColour;
    std::vector<NodeInfo> birds;std::vector<bool> online,eligible;
    juce::ComboBox what;juce::TextButton all{"Tous"},onlineBtn{"En ligne"},colour{"Même couleur"_u8},none{"Aucun"},cancel{"Annuler"},applyBtn{"Appliquer"};
    juce::Label title,summary;juce::Viewport viewport;juce::Component list;juce::OwnedArray<juce::ToggleButton> toggles;
};
}

// --- barres : dessin ---
void EffectsPanel::BarLookAndFeel::drawLinearSlider(juce::Graphics& g,int x,int y,int w,int h,float pos,float,float,juce::Slider::SliderStyle,juce::Slider& s)
{
    // trois états de la charte : repos (remplissage 30 %, liseré 35 %), survol (40 / 70), glisser (50 / 100, bord blanc)
    const auto r=juce::Rectangle<float>((float)x,(float)y,(float)w,(float)h);
    const bool enabled=s.isEnabled(),drag=s.isMouseButtonDown(),hot=drag||s.isMouseOverOrDragging();
    g.setColour(kSurface);g.fillRoundedRectangle(r,kRadius);
    const bool bipolar=s.getMinimum()<0&&s.getMaximum()>0;
    const float zero=bipolar?(float)x+(float)w*(float)s.valueToProportionOfLength(0):(float)x;
    const float a=juce::jmin(zero,pos),b=juce::jmax(zero,pos);
    const float fill=!enabled?.12f:drag?.50f:hot?.40f:.30f,edge=!enabled?.25f:drag?1.0f:hot?.70f:.35f;
    g.setColour(kHandle.withAlpha(fill));if(b-a>1)g.fillRoundedRectangle(a,r.getY()+1,b-a,r.getHeight()-2,kRadius-1);
    if(bipolar){g.setColour(kTextMuted.withAlpha(.5f));g.fillRect(zero-.5f,r.getY()+2,1.0f,r.getHeight()-4);}
    g.setColour(kHandle.withAlpha(edge));g.drawRoundedRectangle(r.reduced(.5f),kRadius,1.0f);
    g.setColour(drag?kHandleHot:enabled?kHandle:kTextMuted);g.fillRoundedRectangle(pos-1.5f,r.getY()+1,3.0f,r.getHeight()-2,1.5f);
}
juce::Slider::SliderLayout EffectsPanel::BarLookAndFeel::getSliderLayout(juce::Slider& s)
{
    // la boîte de valeur est hors de la piste : le remplissage ne passe jamais sous le texte
    juce::Slider::SliderLayout l;auto b=s.getLocalBounds();
    l.textBoxBounds=b.removeFromRight(juce::jmin(76,b.getWidth()*2/5));b.removeFromRight(kGap);
    l.sliderBounds=b;return l;
}
namespace
{
/** Boîte de valeur d'une barre : fond fixe, clic = saisie, clic droit (ou clic en mode Map) = menu MIDI de la barre. */
struct ValueLabel : juce::Label
{
    bool forwarded=false;
    juce::Slider* slider() const { return findParentComponentOfClass<juce::Slider>(); }
    bool shouldForward(const juce::MouseEvent& e) const
    {
        if(e.mods.isPopupMenu())return true;
        auto* panel=findParentComponentOfClass<EffectsPanel>();return panel!=nullptr&&panel->mapModeActive();
    }
    void mouseDown(const juce::MouseEvent& e) override
    {
        forwarded=shouldForward(e);
        if(forwarded){if(auto* s=slider())s->mouseDown(e.getEventRelativeTo(s));return;}
        juce::Label::mouseDown(e);
    }
    void mouseUp(const juce::MouseEvent& e) override
    {
        if(forwarded){forwarded=false;if(auto* s=slider())s->mouseUp(e.getEventRelativeTo(s));return;}
        juce::Label::mouseUp(e);
    }
    void mouseWheelMove(const juce::MouseEvent& e,const juce::MouseWheelDetails& wheel) override { if(auto* s=slider())s->mouseWheelMove(e.getEventRelativeTo(s),wheel); }
};
}
juce::Label* EffectsPanel::BarLookAndFeel::createSliderTextBox(juce::Slider& s)
{
    auto* l=new ValueLabel();
    l->setJustificationType(juce::Justification::centred);l->setKeyboardType(juce::TextInputTarget::decimalKeyboard);
    l->setColour(juce::Label::textColourId,s.findColour(juce::Slider::textBoxTextColourId));
    l->setColour(juce::Label::backgroundColourId,s.findColour(juce::Slider::textBoxBackgroundColourId));
    l->setColour(juce::Label::outlineColourId,s.findColour(juce::Slider::textBoxOutlineColourId));
    l->setColour(juce::TextEditor::textColourId,s.findColour(juce::Slider::textBoxTextColourId));
    l->setColour(juce::TextEditor::backgroundColourId,s.findColour(juce::Slider::textBoxBackgroundColourId));
    l->setColour(juce::TextEditor::outlineColourId,s.findColour(juce::Slider::textBoxOutlineColourId));
    l->setColour(juce::TextEditor::highlightColourId,s.findColour(juce::Slider::textBoxHighlightColourId));
    return l;
}
juce::Font EffectsPanel::BarLookAndFeel::getLabelFont(juce::Label&){return juce::FontOptions(kFontLabel,juce::Font::bold);}

// --- barre : clavier et molette ---
void EffectsPanel::FxSlider::nudge(double proportion)
{
    // Filtres : la butée OFF occupe les premiers 6 % du trajet ; un pas vers la droite depuis OFF saute à 20 Hz.
    double p=juce::jlimit(0.0,1.0,valueToProportionOfLength(getValue())+proportion);
    if(getMinimum()<=0&&getMaximum()>=20000&&getValue()<20&&proportion>0)p=juce::jmax(p,FxParameters::kFilterOffZone+1e-4);
    setValue(proportionOfLengthToValue(p),juce::sendNotificationSync);
}
bool EffectsPanel::FxSlider::keyPressed(const juce::KeyPress& k)
{
    const double fine=k.getModifiers().isShiftDown()?.001:.01;
    if(k.isKeyCode(juce::KeyPress::rightKey)||k.isKeyCode(juce::KeyPress::upKey)){nudge(fine);return true;}
    if(k.isKeyCode(juce::KeyPress::leftKey)||k.isKeyCode(juce::KeyPress::downKey)){nudge(-fine);return true;}
    if(k==juce::KeyPress::returnKey){showTextBox();return true;}
    return MidiSlider::keyPressed(k);
}
void EffectsPanel::FxSlider::mouseWheelMove(const juce::MouseEvent& e,const juce::MouseWheelDetails& w)
{
    const float delta=std::abs(w.deltaX)>std::abs(w.deltaY)?-w.deltaX:w.deltaY;
    if(getMinimum()<=0&&getMaximum()>=20000&&getValue()<20&&delta>0){nudge(.01);return;} // sortir de la butée OFF
    if(!e.mods.isShiftDown()){MidiSlider::mouseWheelMove(e,w);return;}
    auto fine=w;fine.deltaX*=.1f;fine.deltaY*=.1f;MidiSlider::mouseWheelMove(e,fine);
}

// --- un paramètre : étiquette au-dessus, barre (valeur dans une boîte fixe, cliquable pour la saisie) ---
namespace
{
constexpr int kParamH = 36, kBarsH = 4 * kParamH, kColumnHeadH = 26;
int columnOfSpec (const FxParameters::Spec& s) { return s.module <= 2 ? 0 : s.module == 4 ? 1 : s.module == 8 ? 2 : 3; }
int bandOfSpec (const FxParameters::Spec& s) { return s.id >= FxParameters::EqFirst && s.id < FxParameters::EqFirst + 9 ? (s.id - FxParameters::EqFirst) / 3 : -1; }
int moduleMask (int module) { return module == 1 ? 3 : module == 0 ? 1 : 1 << module; }
} // namespace

EffectsPanel::Parameter::Parameter (AppContext& context, const FxParameters::Spec& s) : spec (s)
{
    static const char* bandParts[] { "Fréquence", "Gain", "Largeur Q" };
    shortName = bandOfSpec (s) >= 0 ? juce::String::fromUTF8 (bandParts[(s.id - FxParameters::EqFirst) % 3]) : s.name;
    label.setText (shortName, juce::dontSendNotification);
    label.setJustificationType (juce::Justification::centredLeft);
    label.setFont (juce::FontOptions (kFontSmall));
    label.setColour (juce::Label::textColourId, kTextMuted);
    label.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (label);
    bar.setName (s.name);
    bar.setSliderStyle (juce::Slider::LinearHorizontal);
    bar.setNormalisableRange (FxParameters::range (s));
    bar.setTextBoxStyle (juce::Slider::TextBoxRight, false, 80, 22);
    bar.setColour (juce::Slider::textBoxBackgroundColourId, kSurface.withAlpha (.88f));
    bar.setColour (juce::Slider::textBoxTextColourId, kText);
    bar.setColour (juce::Slider::textBoxHighlightColourId, kHandle.withAlpha (.4f));
    if (FxParameters::isFilter (s.id)) // butée gauche = OFF, puis 20 Hz → 20 kHz
    {
        bar.textFromValueFunction = [] (double v) { return v < 20 ? juce::String ("OFF") : juce::String ((int) std::round (v)) + " Hz"; };
        bar.valueFromTextFunction = [] (const juce::String& t) { const auto u = t.trim().toUpperCase(); if (u.isEmpty() || u.startsWith ("OFF") || u == "0") return 0.0; return u.retainCharacters ("0123456789.").getDoubleValue(); };
    }
    else
        bar.setTextValueSuffix (s.unit);
    bar.updateText();
    bar.setScrollWheelEnabled (true);
    bar.setWantsKeyboardFocus (true);
    bar.setSliderSnapsToMousePosition (false);
    bar.setDoubleClickReturnValue (true, FxParameters::get (mapa_fx_defaults(), s.id));
    bar.setTooltip (s.name + (FxParameters::isFilter (s.id) ? " · butée gauche : OFF"_u8 : " · double-clic : défaut"_u8) + " · clic droit : MIDI"_u8);
    bar.bind (context.midi, { MidiLearn::Target::FxParameter, {}, s.id });
    addAndMakeVisible (bar);
}
void EffectsPanel::Parameter::resized()
{
    auto r = getLocalBounds();
    label.setBounds (r.removeFromTop (14));
    bar.setBounds (r.reduced (0, 1));
}

// --- un module ---
EffectsPanel::Column::Column (EffectsPanel& p, int i) : owner (p), index (i)
{
    setAccessible (true);
    setTitle ("Module " + name (columnModule[i]));
    setDescription ("Choisir le module "_u8 + name (columnModule[i]));
    onOff.setClickingTogglesState (true);
    onOff.setName ("Activer " + name (columnModule[i]));
    onOff.setTooltip (name (columnModule[i]) + " ON / OFF · B · clic droit : MIDI"_u8);
    onOff.setColour (juce::TextButton::textColourOffId, kTextMuted);
    onOff.onClick = [this] { owner.selectColumn (index); owner.edit (columnToggle[index], onOff.getToggleState()); };
    addAndMakeVisible (onOff);
    graph = FxGraph::create (owner, i);
    addAndMakeVisible (*graph);
    if (i == 0)
    {
        bandLabel.setText ("Bande", juce::dontSendNotification);
        bandLabel.setFont (juce::FontOptions (kFontSmall));
        bandLabel.setColour (juce::Label::textColourId, kTextMuted);
        addAndMakeVisible (bandLabel);
        for (int b = 0; b < 3; ++b)
        {
            bands[b].setButtonText (juce::String (b + 1));
            bands[b].setRadioGroupId (4201);
            bands[b].setClickingTogglesState (true);
            bands[b].setTooltip ("Bande "_u8 + juce::String (b + 1) + " dans les barres (ou cliquez sa poignée)"_u8);
            bands[b].onClick = [this, b] { owner.setBand (b); };
            addAndMakeVisible (bands[b]);
        }
    }
}
void EffectsPanel::Column::mouseDown (const juce::MouseEvent&) { owner.selectColumn (index); owner.grabKeyboardFocus(); }
void EffectsPanel::Column::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (.5f);
    g.setColour (kPanel);
    g.fillRoundedRectangle (r, 8);
    if (selected)
    {
        g.setColour (kHandle.withAlpha (.8f));
        g.drawRoundedRectangle (r.reduced (.5f), 8, 1.5f);
    }
    auto head = getLocalBounds().reduced (10, 8).removeFromTop (kColumnHeadH).withTrimmedRight (60);
    g.setColour (kTextMuted);
    g.setFont (juce::FontOptions (kFontSmall));
    g.drawText (juce::String (index + 1), head.removeFromLeft (14), juce::Justification::centredLeft);
    g.setColour (available && on ? kText : kTextMuted);
    g.setFont (juce::FontOptions (kFontSection, juce::Font::bold));
    g.drawFittedText (name (columnModule[index]), head, juce::Justification::centredLeft, 1);
}
void EffectsPanel::Column::resized()
{
    auto r = getLocalBounds().reduced (10, 8);
    auto head = r.removeFromTop (kColumnHeadH);
    onOff.setBounds (head.removeFromRight (52).reduced (0, 1));
    r.removeFromTop (6);
    auto bars = r.removeFromBottom (kBarsH);
    r.removeFromBottom (6);
    graph->setBounds (r);
    auto place = [] (Parameter* p, juce::Rectangle<int>& area) { p->setBounds (area.removeFromTop (kParamH)); };
    if (index != 0)
    {
        for (auto* p : params) if (p->isVisible()) place (p, bars);
        return;
    }
    // égaliseur : coupe-bas et coupe-haut à gauche, bande choisie à droite
    auto left = bars.removeFromLeft (bars.getWidth() / 2 - 6);
    bars.removeFromLeft (12);
    auto chips = bars.removeFromTop (22);
    bandLabel.setBounds (chips.removeFromLeft (44));
    for (auto& b : bands) { b.setBounds (chips.removeFromLeft (30).reduced (1, 0)); }
    bars.removeFromTop (4);
    for (auto* p : params)
        if (p->isVisible()) place (p, FxParameters::isFilter (p->spec.id) ? left : bars);
}

// --- le panneau ---
EffectsPanel::EffectsPanel (AppContext& c) : ctx (c)
{
    setWantsKeyboardFocus (true);
    collapse.setButtonText ("▾"_u8);
    collapse.setTooltip ("Replier / déplier les effets"_u8);
    collapse.onClick = [this] { setExpanded (! expanded); };
    addAndMakeVisible (collapse);
    title.setFont (juce::FontOptions (kFontSection, juce::Font::bold));
    title.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (title);
    status.setFont (juce::FontOptions (kFontSmall));
    status.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (status);
    chain.setClickingTogglesState (true);
    chain.setTooltip ("Chaîne ON / OFF (tous les effets de l’oiseau) · ⌘B · clic droit : MIDI"_u8);
    chain.setColour (juce::TextButton::textColourOffId, kTextMuted);
    chain.onClick = [this] { edit (FxParameters::Enabled, chain.getToggleState()); };
    addAndMakeVisible (chain);
    copyButton.setButtonText ("Copier…"_u8);
    copyButton.setTooltip ("Copier le module courant ou la chaîne · ⌘C"_u8);
    copyButton.onClick = [this] {
        juce::PopupMenu m;
        m.addItem (1, "Module courant : "_u8 + name (selectedModule()));
        m.addItem (2, "Chaîne entière"_u8);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&copyButton), [safe = juce::Component::SafePointer<EffectsPanel> (this)] (int r) {
            if (safe && r == 1) safe->copyToClipboard (safe->selectedModule());
            if (safe && r == 2) safe->copyToClipboard (-1);
        });
    };
    pasteButton.setButtonText ("Coller");
    pasteButton.onClick = [this] { pasteFromClipboard(); };
    applyButton.setButtonText ("Appliquer à…"_u8);
    applyButton.setTooltip ("Appliquer le module courant ou la chaîne à d’autres oiseaux"_u8);
    applyButton.onClick = [this] { showApplyDialog(); };
    presetsButton.setButtonText ("Préréglages…"_u8);
    presetsButton.setTooltip ("Préréglages et réinitialisation du module courant"_u8);
    presetsButton.onClick = [this] { showPresetsMenu(); };
    for (auto* b : { &copyButton, &pasteButton, &applyButton, &presetsButton }) addAndMakeVisible (b);

    for (const auto& s : FxParameters::specs())
    {
        auto p = std::make_unique<Parameter> (ctx, s);
        auto* ptr = p.get();
        p->bar.setLookAndFeel (&barLnf);
        p->bar.onValueChange = [this, ptr] { selectColumn (columnOfSpec (ptr->spec)); edit (ptr->spec.id, ptr->bar.getValue()); };
        parameters.push_back (std::move (p));
    }
    for (int i = 0; i < kColumns; ++i)
    {
        columns[(size_t) i] = std::make_unique<Column> (*this, i);
        for (auto& p : parameters)
            if (columnOfSpec (p->spec) == i) { columns[(size_t) i]->params.push_back (p.get()); columns[(size_t) i]->addAndMakeVisible (*p); } // égaliseur : setBand() choisit
        addChildComponent (*columns[(size_t) i]);
    }
    setBand (0);
    selectColumn (0);
    timerCallback();
    startTimerHz (10);
}

EffectsPanel::~EffectsPanel()
{
    for (auto& p : parameters) p->bar.setLookAndFeel (nullptr);
    if (applyDialog) if (auto* w = applyDialog->findParentComponentOfClass<juce::DialogWindow>()) w->exitModalState (0);
}

void EffectsPanel::setExpanded (bool e)
{
    if (e == expanded) return;
    expanded = e;
    collapse.setButtonText (expanded ? "▾"_u8 : "▸"_u8);
    resized();
    if (onExpandedChange) onExpandedChange();
}

void EffectsPanel::selectColumn (int i)
{
    if (i < 0 || i >= kColumns) return;
    selected = i;
    for (int k = 0; k < kColumns; ++k) { columns[(size_t) k]->selected = k == i; columns[(size_t) k]->repaint(); }
}

void EffectsPanel::setBand (int b)
{
    band = juce::jlimit (0, 2, b);
    auto& eq = *columns[0];
    eq.bands[band].setToggleState (true, juce::dontSendNotification);
    for (auto* p : eq.params) p->setVisible (bandOfSpec (p->spec) < 0 || bandOfSpec (p->spec) == band);
    eq.resized();
}

void EffectsPanel::graphHandlePicked (int column, int handle)
{
    selectColumn (column);
    grabKeyboardFocus();
    if (column == 0 && handle < 3) setBand (handle);
}

void EffectsPanel::mouseDown (const juce::MouseEvent&) { grabKeyboardFocus(); }

void EffectsPanel::rebind()
{
    const auto n = currentName();
    if (mac == boundMac && n == boundName) return;
    boundMac = mac; boundName = n;
    chain.bind (ctx.midi, { MidiLearn::Target::FxToggle, mac, FxParameters::Enabled }, n);
    for (int i = 0; i < kColumns; ++i) columns[(size_t) i]->onOff.bind (ctx.midi, { MidiLearn::Target::FxToggle, mac, columnToggle[i] }, n);
    for (auto& p : parameters) p->bar.bind (ctx.midi, { MidiLearn::Target::FxParameter, mac, p->spec.id }, n);
}

void EffectsPanel::setNode (const juce::String& m)
{
    mac = m;
    updateState();
    rebind();
    refresh();
    resized();
    repaint();
}

mapa_fx_config_t EffectsPanel::config() const
{
    for (const auto& n : ctx.nodes.snapshot()) if (n.mac == mac) return n.fx;
    return mapa_fx_defaults();
}
bool EffectsPanel::columnAvailable (int column) const { return FxSummary::moduleAvailable (info, online, columnModule[column]); }

void EffectsPanel::send (mapa_fx_config_t cfg)
{
    if (! known) return;
    cfg.modules = MAPA_FX_ALL;
    ctx.nodes.setFx (mac, cfg);
    refresh();
}

void EffectsPanel::edit (int id, double value)
{
    auto cfg = config();
    if (const auto* spec = FxParameters::spec (id)) // régler un module l'active : on entend toujours ce qu'on règle
        FxParameters::set (cfg, columnToggle[columnOfSpec (*spec)], 1);
    FxParameters::set (cfg, id, value, info.lastHpfHz, info.lastLpfHz);
    send (cfg);
}

void EffectsPanel::copyToClipboard (int module)
{
    ctx.fxClipboard = { config(), module, currentName(), true };
    juce::SystemClipboard::copyTextToClipboard (juce::JSON::toString (FxSettings::toExchangeVar (ctx.fxClipboard.fx, module, currentName())));
    ctx.nodes.log ("Effets : "_u8 + whatName (module) + " de « "_u8 + currentName() + " » copié"_u8 + (module < 0 ? "e" : ""));
    refresh();
}
void EffectsPanel::pasteFromClipboard()
{
    if (! known) return;
    auto clip = ctx.fxClipboard;
    if (! clip.filled) // presse-papiers système (autre session, autre Mac)
    {
        mapa_fx_config_t c; int module = -1; juce::String source;
        if (! FxSettings::fromExchangeVar (juce::JSON::parse (juce::SystemClipboard::getTextFromClipboard()), c, module, source)) return;
        clip = { c, module, source, true };
        ctx.fxClipboard = clip;
    }
    auto cfg = config();
    FxSettings::copyModule (cfg, clip.fx, clip.module);
    send (cfg);
    for (int i = 0; i < kColumns; ++i) if (columnModule[i] == clip.module || (clip.module == 0 && i == 0)) selectColumn (i);
    ctx.nodes.log ("Effets : "_u8 + whatName (clip.module) + " de « "_u8 + clip.source + " » collé"_u8 + (clip.module < 0 ? "e" : "") + " sur « "_u8 + currentName() + " »"_u8);
}
void EffectsPanel::showApplyDialog()
{
    if (applyDialog || ! known) return;
    auto* content = new ApplyToDialog (ctx, mac, columnAvailable (selected) ? selectedModule() : -1);
    applyDialog = content;
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (content);
    o.dialogTitle = "Appliquer à…"_u8;
    o.dialogBackgroundColour = kBg;
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.componentToCentreAround = this;
    o.launchAsync();
}
void EffectsPanel::applyPreset (const FxSettings::Preset& p)
{
    auto cfg = config();
    FxSettings::copyModule (cfg, p.fx, p.module);
    send (cfg);
    ctx.nodes.log ("Effets : préréglage « "_u8 + p.name + " » ("_u8 + whatName (p.module) + ") appliqué à « "_u8 + currentName() + " »"_u8);
}
void EffectsPanel::resetModule (int module)
{
    auto cfg = config();
    const auto d = mapa_fx_defaults();
    for (const auto& s : FxParameters::specs())
        if (s.module & moduleMask (module)) FxParameters::set (cfg, s.id, FxParameters::get (d, s.id));
    send (cfg);
    ctx.nodes.log ("Effets : "_u8 + whatName (module) + " de « "_u8 + currentName() + " » réinitialisé"_u8);
}
void EffectsPanel::showPresetsMenu()
{
    if (! known) return;
    juce::PopupMenu m;
    auto& presets = ctx.room.fxPresets;
    const auto builtIn = builtInPresets();
    const int module = selectedModule();
    auto matches = [module] (int presetModule) { return presetModule == module || (module == 1 && presetModule == 0); };
    m.addItem (5, "Réinitialiser : "_u8 + name (module).toLowerCase());
    m.addSectionHeader (name (module) + " · session"_u8);
    bool any = false;
    for (size_t i = 0; i < presets.size(); ++i) if (matches (presets[i].module)) { m.addItem (100 + (int) i, presets[i].name); any = true; }
    if (! any) m.addItem (99, "Aucun préréglage"_u8, false);
    bool anyBuiltIn = false;
    for (const auto& p : builtIn) anyBuiltIn = anyBuiltIn || p.module == module;
    if (anyBuiltIn)
    {
        m.addSectionHeader (name (module) + " · intégrés"_u8);
        for (size_t i = 0; i < builtIn.size(); ++i) if (builtIn[i].module == module) m.addItem (200 + (int) i, builtIn[i].name);
    }
    m.addSectionHeader ("Chaîne entière"_u8);
    any = false;
    for (size_t i = 0; i < presets.size(); ++i) if (presets[i].module < 0) { m.addItem (300 + (int) i, presets[i].name); any = true; }
    if (! any) m.addItem (98, "Aucun préréglage"_u8, false);
    m.addSeparator();
    m.addItem (1, "Enregistrer le module courant…"_u8);
    m.addItem (2, "Enregistrer la chaîne entière…"_u8);
    juce::PopupMenu del;
    for (size_t i = 0; i < presets.size(); ++i) del.addItem (400 + (int) i, presets[i].name + " · "_u8 + whatName (presets[i].module));
    m.addSubMenu ("Supprimer", del, ! presets.empty());
    m.addItem (3, "Exporter les préréglages…"_u8, ! presets.empty());
    m.addItem (4, "Importer des préréglages…"_u8);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&presetsButton), [safe = juce::Component::SafePointer<EffectsPanel> (this), builtIn, module] (int r) {
        if (! safe) return;
        auto& list = safe->ctx.room.fxPresets;
        if (r == 1) safe->askPresetName (module);
        else if (r == 2) safe->askPresetName (-1);
        else if (r == 3) safe->exportPresets();
        else if (r == 4) safe->importPresets();
        else if (r == 5) safe->resetModule (module);
        else if (r >= 100 && r < 200 && r - 100 < (int) list.size()) safe->applyPreset (list[(size_t) (r - 100)]);
        else if (r >= 200 && r < 300 && r - 200 < (int) builtIn.size()) safe->applyPreset (builtIn[(size_t) (r - 200)]);
        else if (r >= 300 && r < 400 && r - 300 < (int) list.size()) safe->applyPreset (list[(size_t) (r - 300)]);
        else if (r >= 400 && r < 500 && r - 400 < (int) list.size())
        {
            safe->ctx.nodes.log ("Effets : préréglage « "_u8 + list[(size_t) (r - 400)].name + " » supprimé"_u8);
            list.erase (list.begin() + (r - 400));
            safe->ctx.nodes.markDirty();
        }
    });
}
void EffectsPanel::askPresetName (int module)
{
    int index = 1;
    for (const auto& p : ctx.room.fxPresets) if (p.module == module) ++index;
    MapaDialog::input (this, "Enregistrer le préréglage"_u8,
                       "Réglages "_u8 + (module < 0 ? "de la chaîne entière"_u8 : "du module "_u8 + name (module).toLowerCase()) + " de « "_u8 + currentName() + " », conservés dans la session."_u8,
                       "Nom", (module < 0 ? "Chaîne"_u8 : name (module)) + " " + juce::String (index), "Enregistrer",
                       [safe = juce::Component::SafePointer<EffectsPanel> (this), module] (const juce::String& raw) {
                           if (! safe) return;
                           const auto n = raw.substring (0, 40);
                           if (n.isEmpty()) return;
                           auto& list = safe->ctx.room.fxPresets;
                           list.erase (std::remove_if (list.begin(), list.end(), [&] (const FxSettings::Preset& p) { return p.module == module && p.name == n; }), list.end());
                           list.push_back ({ n, module, safe->config() });
                           safe->ctx.nodes.markDirty();
                           safe->ctx.nodes.log ("Effets : préréglage « "_u8 + n + " » enregistré ("_u8 + whatName (module) + ")");
                       });
}
void EffectsPanel::exportPresets()
{
    chooser = std::make_unique<juce::FileChooser> ("Exporter les préréglages"_u8, juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("prereglages_mapa.json"), "*.json");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
                          [safe = juce::Component::SafePointer<EffectsPanel> (this)] (const juce::FileChooser& fc) {
                              if (! safe) return;
                              auto f = fc.getResult();
                              if (f == juce::File()) return;
                              f = f.withFileExtension ("json");
                              const bool ok = f.replaceWithText (juce::JSON::toString (FxSettings::presetsToVar (safe->ctx.room.fxPresets)));
                              safe->ctx.nodes.log (ok ? "Effets : préréglages exportés dans "_u8 + f.getFullPathName() : "ERREUR : export des préréglages impossible"_u8);
                          });
}
void EffectsPanel::importPresets()
{
    chooser = std::make_unique<juce::FileChooser> ("Importer des préréglages"_u8, juce::File::getSpecialLocation (juce::File::userDocumentsDirectory), "*.json");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safe = juce::Component::SafePointer<EffectsPanel> (this)] (const juce::FileChooser& fc) {
                              if (! safe) return;
                              const auto f = fc.getResult();
                              if (f == juce::File()) return;
                              const auto incoming = FxSettings::presetsFromVar (juce::JSON::parse (f));
                              int added = 0;
                              auto& list = safe->ctx.room.fxPresets;
                              for (const auto& p : incoming)
                                  if (std::none_of (list.begin(), list.end(), [&] (const FxSettings::Preset& q) { return q.module == p.module && q.name == p.name; })) { list.push_back (p); ++added; }
                              if (added) safe->ctx.nodes.markDirty();
                              safe->ctx.nodes.log (incoming.empty() ? "Effets : aucun préréglage lisible dans "_u8 + f.getFileName()
                                                                    : "Effets : "_u8 + juce::String (added) + " préréglage(s) importé(s) depuis "_u8 + f.getFileName());
                          });
}

bool EffectsPanel::keyPressed (const juce::KeyPress& k)
{
    const auto c = k.getTextCharacter();
    const bool cmd = k.getModifiers().isCommandDown();
    const int code = k.getKeyCode();
    static const juce::String azerty = juce::String::fromUTF8 ("&\xC3\xA9\"'"); // rangée des chiffres sans Maj sur clavier français
    if (! known) return false;
    if (! cmd && c >= '1' && c <= '4') { selectColumn (c - '1'); return true; }
    if (! cmd && ! k.getModifiers().isShiftDown() && azerty.indexOfChar (c) >= 0) { selectColumn (azerty.indexOfChar (c)); return true; }
    const bool keyB = c == 'b' || c == 'B' || code == 'B' || code == 'b';
    if (! cmd && keyB) { if (columnAvailable (selected)) edit (columnToggle[selected], columnOn (shown, selected) ? 0 : 1); return true; }
    if (cmd && keyB) { edit (FxParameters::Enabled, ! shown.enabled); return true; }
    if (cmd && (code == 'C' || code == 'c')) { copyToClipboard (selectedModule()); return true; }
    if (cmd && (code == 'V' || code == 'v')) { pasteFromClipboard(); return true; }
    return false;
}

void EffectsPanel::refresh()
{
    shown = config();
    for (int i = 0; i < kColumns; ++i)
    {
        auto& col = *columns[(size_t) i];
        const bool on = columnOn (shown, i), available = columnAvailable (i);
        if (col.on != on || col.available != available) { col.on = on; col.available = available; col.repaint(); }
        col.onOff.setEnabled (available);
        col.onOff.setToggleState (on, juce::dontSendNotification);
        col.onOff.setButtonText (on ? "ON" : "OFF");
        for (auto* p : col.params) p->bar.setEnabled (available);
        col.graph->repaint();
    }
    auto* focus = juce::Component::getCurrentlyFocusedComponent();
    for (auto& p : parameters)
    {
        const bool editing = dynamic_cast<juce::TextEditor*> (focus) != nullptr && p->bar.isParentOf (focus);
        if (! p->bar.isMouseButtonDown() && ! editing) p->bar.setValue (FxParameters::get (shown, p->spec.id), juce::dontSendNotification);
        const auto it = ctx.fxCatchup.find (p->spec.id);
        const juce::String text = (it != ctx.fxCatchup.end() && ctx.fxCatchupMac == mac) ? "rattraper : "_u8 + juce::String ((int) std::round (it->second * 100)) + " %" : juce::String();
        if (text != p->catchup)
        {
            p->catchup = text;
            p->label.setText (text.isEmpty() ? p->shortName : p->shortName + "  " + text, juce::dontSendNotification);
            p->label.setColour (juce::Label::textColourId, text.isEmpty() ? kTextMuted : kAmber);
        }
    }
    for (juce::Component* c : { (juce::Component*) &chain, (juce::Component*) &copyButton, (juce::Component*) &pasteButton,
                                (juce::Component*) &applyButton, (juce::Component*) &presetsButton, (juce::Component*) &status })
        c->setVisible (known);
    chain.setToggleState (shown.enabled != 0, juce::dontSendNotification);
    chain.setButtonText (shown.enabled ? "Chaîne ON"_u8 : "Chaîne OFF"_u8);
    for (auto* b : { &copyButton, &applyButton, &presetsButton }) b->setEnabled (known);
    const auto& clip = ctx.fxClipboard;
    pasteButton.setEnabled (known && (clip.filled || juce::SystemClipboard::getTextFromClipboard().contains ("mapa-fx")));
    pasteButton.setTooltip (clip.filled ? "Coller : "_u8 + whatName (clip.module) + " de « "_u8 + clip.source + " » · ⌘V"_u8 : "Coller · ⌘V"_u8);
}

void EffectsPanel::updateState()
{
    const auto now = juce::Time::getMillisecondCounterHiRes();
    known = false;
    if (mac.isNotEmpty())
        for (const auto& n : ctx.nodes.snapshot()) if (n.mac == mac) { info = n; known = true; break; }
    online = known && info.isOnline (now, ctx.nodes.timeoutMs());
    state = known ? FxStatus::of (info, now, ctx.nodes.timeoutMs()) : FxStatus::State {};
    reductionPeakDb = reductionPeak.update (state.kind == FxStatus::Confirmed ? state.reductionDb : 0.0f, now);
    juce::String text;
    juce::Colour colour = kAmber;
    banner = {};
    if (known)
    {
        text = FxStatus::text (state);
        switch (state.kind)
        {
            case FxStatus::Confirmed: colour = kGreen; break;
            case FxStatus::NoResponse: colour = kRed; break;
            case FxStatus::Offline: text = "Hors ligne : réglages conservés, envoyés au retour"_u8; break;
            case FxStatus::OldFirmware:
            case FxStatus::Sending: break;
        }
        if (! info.fx.enabled) banner = "chaîne contournée : aucun effet n’est entendu"_u8;
    }
    if (ctx.midi.learningTarget()) { text = ctx.guidedLearnText.isNotEmpty() ? ctx.guidedLearnText : "MIDI learn : actionnez un contrôle (Échap pour annuler)"_u8; colour = kMidi; }
    else if (ctx.midi.mapMode()) { text = "Mode Map : cliquez un contrôle pour l’affecter (M pour quitter)"_u8; colour = kMidi; }
    if (banner.isNotEmpty() && ! ctx.midi.learningTarget() && ! ctx.midi.mapMode()) { text = text + " · " + banner; colour = kAmber; }
    status.setText (text, juce::dontSendNotification);
    status.setColour (juce::Label::textColourId, colour);
    title.setText (known ? "Effets · "_u8 + info.displayName() : "Effets"_u8, juce::dontSendNotification);
    title.setColour (juce::Label::textColourId, known ? kText : kTextMuted);
    rebind();
}

void EffectsPanel::timerCallback()
{
    if (ctx.selectedMac != mac) setNode (ctx.selectedMac);
    const bool wasKnown = known;
    updateState();
    refresh();
    if (wasKnown != known) resized();
    repaint (headerArea);
}

void EffectsPanel::resized()
{
    auto textW = [] (const juce::String& t) { return (int) std::ceil (juce::GlyphArrangement::getStringWidth (juce::FontOptions (kFontButton), t)) + 2 * kHPad + 4; };
    auto r = getLocalBounds().reduced (kPad);
    headerArea = r.removeFromTop (kHeaderRowH);
    auto top = headerArea;
    collapse.setBounds (top.removeFromLeft (28).reduced (0, 2));
    top.removeFromLeft (8);
    swatchArea = top.removeFromLeft (8).reduced (0, 6);
    top.removeFromLeft (6);
    title.setBounds (top.removeFromLeft (juce::jmin (240, (int) std::ceil (juce::GlyphArrangement::getStringWidth (juce::FontOptions (kFontSection, juce::Font::bold), title.getText())) + 12)));
    top.removeFromLeft (8);
    chain.setBounds (top.removeFromLeft (textW ("Chaîne OFF"_u8)).reduced (0, 2));
    top.removeFromLeft (12);
    for (auto* b : { &presetsButton, &applyButton, &pasteButton, &copyButton }) { b->setBounds (top.removeFromRight (textW (b->getButtonText())).reduced (0, 2)); top.removeFromRight (kGap); }
    status.setBounds (top);
    r.removeFromTop (8);
    bodyArea = r;
    const bool show = expanded && known;
    for (auto& c : columns) c->setVisible (show);
    if (! show) return;
    const int gap = 8, eqW = juce::jmax (360, (r.getWidth() - 3 * gap) * 36 / 100);
    const int otherW = (r.getWidth() - 3 * gap - eqW) / 3;
    columns[0]->setBounds (r.removeFromLeft (eqW));
    for (int i = 1; i < kColumns; ++i) { r.removeFromLeft (gap); columns[(size_t) i]->setBounds (i == kColumns - 1 ? r : r.removeFromLeft (otherW)); }
}

void EffectsPanel::paint (juce::Graphics& g)
{
    g.fillAll (kBg);
    g.setColour (kBorder);
    g.drawHorizontalLine (0, 0.0f, (float) getWidth());
    if (known)
    {
        g.setColour (info.colour.withAlpha (online ? 1.0f : .35f));
        g.fillRoundedRectangle (swatchArea.toFloat(), 3);
    }
    if (expanded && ! known)
        EmptyState::draw (g, bodyArea, "Aucun oiseau sélectionné"_u8, "Cliquez une tranche du mixer, ou un oiseau du plan, pour régler ses effets."_u8);
}

void EffectsPanel::paintOverChildren (juce::Graphics& g)
{
    // anneau de focus clavier (le LookAndFeel n'en dessine aucun)
    auto* focus = juce::Component::getCurrentlyFocusedComponent();
    if (focus == nullptr || focus == this || ! isParentOf (focus) || dynamic_cast<juce::TextEditor*> (focus) != nullptr) return;
    const auto area = getLocalArea (focus, focus->getLocalBounds()).toFloat().expanded (2);
    g.setColour (kHandle.withAlpha (.9f));
    g.drawRoundedRectangle (area, kRadius + 2, 2.0f);
}
