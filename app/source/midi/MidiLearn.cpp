#include "midi/MidiLearn.h"
#include "midi/MidiScope.h"
#include "core/Text.h"

MidiLearn::MidiLearn (bool openDevices)
{
    if (openDevices) { rescanDevices(); startTimer (2000); }
}

MidiLearn::~MidiLearn()
{
    stopTimer();
    for (auto& in : inputs)
        in->stop();
}

void MidiLearn::timerCallback() { rescanDevices(); }

void MidiLearn::rescanDevices()
{
    const auto available = juce::MidiInput::getAvailableDevices();

    // ferme les entrées débranchées
    inputs.erase (std::remove_if (inputs.begin(), inputs.end(),
                                  [&] (const std::unique_ptr<juce::MidiInput>& in) {
                                      for (auto& d : available)
                                          if (d.identifier == in->getIdentifier())
                                              return false;
                                      in->stop();
                                      return true;
                                  }),
                  inputs.end());

    // ouvre les nouvelles
    for (auto& d : available)
    {
        const bool open = std::any_of (inputs.begin(), inputs.end(),
                                       [&] (auto& in) { return in->getIdentifier() == d.identifier; });
        if (! open)
            if (auto in = juce::MidiInput::openDevice (d.identifier, this))
            {
                in->start();
                inputs.push_back (std::move (in));
            }
    }
}

juce::StringArray MidiLearn::openDeviceNames() const
{
    juce::StringArray names;
    for (auto& in : inputs)
        names.add (in->getName());
    return names;
}

double MidiLearn::msSinceLastActivity() const
{
    return juce::Time::getMillisecondCounterHiRes() - lastActivityMs.load();
}

int MidiLearn::keyFor (const juce::MidiMessage& m)
{
    if (m.isController())
        return (0 << 16) | ((m.getChannel() - 1) << 8) | m.getControllerNumber();
    if (m.isNoteOnOrOff())
        return (1 << 16) | ((m.getChannel() - 1) << 8) | m.getNoteNumber();
    return -1;
}

juce::String MidiLearn::keyToString (int key)
{
    const int type = key >> 16, ch = ((key >> 8) & 0xff) + 1, num = key & 0xff;
    return (type == 0 ? "CC" + juce::String (num) : juce::MidiMessage::getMidiNoteName (num, true, true, 3))
           + " ch" + juce::String (ch);
}

void MidiLearn::handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& m)
{
    if (keyFor (m) < 0)
        return;
    lastActivityMs = juce::Time::getMillisecondCounterHiRes();
    juce::MessageManager::callAsync ([weak = juce::WeakReference<MidiLearn> (this), m] {
        if (weak != nullptr) weak->process (m);
    });
}

void MidiLearn::process (const juce::MidiMessage& m)
{
    const int key = keyFor (m);
    if (key < 0) return;
    const bool down = m.isController() ? m.getControllerValue() >= 64 : m.isNoteOn();
    const bool wasDown = pressed[key];
    const bool rising = down && ! wasDown;
    pressed[key] = down;
    if (learning)
    {
        if (m.isNoteOff()) return;
        if (ignoreLastLearned && key == lastLearnedKey) return;
        // une cible = un contrôle : on retire l'ancienne affectation de la cible
        const auto target = *learning;
        for (auto it = mapping.begin(); it != mapping.end();)
            it = (it->second == target) ? mapping.erase (it) : std::next (it);
        mapping.emplace (key, target);
        lastLearnedKey = key;
        learning.reset();
        removal = false;
        if (onMappingChanged)
            onMappingChanged();
        return;
    }
    if (! onControl) return;
    const auto range = mapping.equal_range (key);
    std::vector<Target> targets;
    for (auto it = range.first; it != range.second; ++it) targets.push_back (it->second);
    for (const auto& t : targets)
    {
        if (t.kind == Target::PlayerPad)
        {
            // pad : appui (vélocité, 1 en CC) et relâchement (0) ; les autres messages du même contrôle sont ignorés
            if (down == wasDown && ! m.isNoteOn()) continue;
            onControl (t, down ? (m.isController() ? 1.0f : juce::jmax (0.05f, m.getFloatVelocity())) : 0.0f);
            continue;
        }
        const bool action = t.kind == Target::Play || t.kind == Target::Stop || t.kind == Target::Go
                            || t.kind == Target::Pause || t.kind == Target::Rewind
                            || t.kind == Target::SelectNode || t.kind == Target::SelectPrev || t.kind == Target::SelectNext;
        const bool toggle = t.kind == Target::FxToggle || t.kind == Target::NodeMute || t.kind == Target::NodeSolo;
        if ((action || (toggle && ! m.isController())) && ! rising) continue;
        if (! action && ! toggle && m.isNoteOff()) continue;
        const float norm = toggle ? (m.isController() ? (down ? 1.0f : 0.0f) : -1.0f)
                                 : (m.isController() ? (float) m.getControllerValue() / 127.0f : m.getFloatVelocity());
        onControl (t, norm);
    }
}
void MidiLearn::processMessage (const juce::MidiMessage& m) { process (m); }

void MidiLearn::startLearn (const Target& t, bool ignoreLast) { learning = t; ignoreLastLearned = ignoreLast; }

void MidiLearn::cancelLearn() { learning.reset(); }

void MidiLearn::clear (const Target& t)
{
    for (auto it = mapping.begin(); it != mapping.end();)
        it = (it->second == t) ? mapping.erase (it) : std::next (it);
    removal = true;
    if (onMappingChanged) onMappingChanged();
}
void MidiLearn::assignCC (const Target& t, int channel, int controller)
{
    if (channel < 1 || channel > 16 || controller < 0 || controller > 127) return;
    for (auto it = mapping.begin(); it != mapping.end();)
        it = it->second == t ? mapping.erase (it) : std::next (it);
    mapping.emplace (((channel-1)<<8) | controller, t);
    removal = false;
    if (onMappingChanged) onMappingChanged();
}
MidiLearn::Target MidiLearn::effectiveTarget (const Target& t) const
{
    if (! preferSelected || ! MidiScope::isScoped (t.kind)) return t;
    Target s = t; s.mac.clear(); return s;
}

void MidiLearn::showMenu (const Target& t, juce::Component* anchor, const juce::String& scopeName)
{
    juce::PopupMenu menu, assign, channels;
    const bool scoped = MidiScope::isScoped (t.kind) && t.mac.isNotEmpty();
    Target selectedScope = t; selectedScope.mac.clear();
    const Target eff = scoped ? effectiveTarget (t) : t;
    const juce::String name = scopeName.isNotEmpty() ? scopeName : juce::String ("cet oiseau");
    const bool armed = learning && (*learning == t || *learning == selectedScope);
    menu.addItem (1, armed ? "Annuler le MIDI learn"_u8 : "MIDI learn…"_u8);
    if (scoped)
    {
        menu.addItem (20, "Portée : oiseau sélectionné"_u8, true, preferSelected);
        menu.addItem (21, "Portée : « "_u8 + name + " » seulement"_u8, true, ! preferSelected);
    }
    const auto description = describe (eff);
    if (scoped)
    {
        if (describe (selectedScope).isNotEmpty()) menu.addSectionHeader ("Affecté : "_u8 + describe (selectedScope) + " → oiseau sélectionné"_u8);
        if (describe (t).isNotEmpty()) menu.addSectionHeader ("Affecté : "_u8 + describe (t) + " → « "_u8 + name + " »"_u8);
    }
    else if (description.isNotEmpty()) menu.addSectionHeader ("Affecté : "_u8 + description);
    for (int ch = 1; ch <= 16; ++ch) channels.addItem (200+ch, "Canal " + juce::String (ch), true, ch == menuChannel);
    assign.addSubMenu ("Canal " + juce::String (menuChannel), channels);
    for (int bank = 0; bank < 8; ++bank)
    {
        juce::PopupMenu controllers;
        for (int i = 0; i < 16; ++i) {
            const int cc = bank*16+i;
            const auto count = mapping.count (((menuChannel-1)<<8) | cc);
            controllers.addItem (1000+cc, "CC " + juce::String(cc) + (count ? " · "_u8 + juce::String((int)count) + " affectation(s)" : ""));
        }
        assign.addSubMenu ("CC " + juce::String(bank*16) + "–"_u8 + juce::String(bank*16+15), controllers);
    }
    menu.addSubMenu ("Affecter à un CC"_u8, assign);
    if (scoped)
    {
        menu.addItem (2, "Supprimer l’affectation MIDI"_u8, describe (selectedScope).isNotEmpty());
        menu.addItem (3, "Supprimer l’affectation MIDI de « "_u8 + name + " »"_u8, describe (t).isNotEmpty());
    }
    else menu.addItem (2, "Supprimer l’affectation MIDI"_u8, description.isNotEmpty());
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent(anchor),
        [weak = juce::WeakReference<MidiLearn>(this), safe = juce::Component::SafePointer<juce::Component>(anchor), t, eff, selectedScope, scoped, armed, scopeName](int choice) {
            if (weak == nullptr) return;
            if (choice == 1) { if (armed) weak->cancelLearn(); else weak->startLearn(eff); }
            if (choice == 2) weak->clear(scoped ? selectedScope : t);
            if (choice == 3) weak->clear(t);
            if (choice == 20 || choice == 21) { weak->setPreferSelectedScope(choice == 20); if(safe) weak->showMenu(t,safe,scopeName); }
            if (choice >= 201 && choice <= 216) { weak->menuChannel=choice-200; if(safe) weak->showMenu(t,safe,scopeName); }
            if (choice >= 1000 && choice <= 1127) weak->assignCC(eff,weak->menuChannel,choice-1000);
        });
}

juce::String MidiLearn::describe (const Target& t) const
{
    for (auto& [k, v] : mapping)
        if (v == t)
            return keyToString (k);
    return {};
}

juce::var MidiLearn::toVar() const
{
    juce::Array<juce::var> arr;
    for (auto& [k, v] : mapping)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("key", k);
        o->setProperty ("kind", (int) v.kind);
        o->setProperty ("mac", v.mac);
        o->setProperty ("parameter", v.parameter);
        arr.add (juce::var (o));
    }
    return arr;
}

void MidiLearn::fromVar (const juce::var& v)
{
    mapping.clear();
    pressed.clear(); learning.reset();
    if (auto* arr = v.getArray())
        for (auto& e : *arr)
        {
            Target t;
            t.kind = (Target::Kind) (int) e.getProperty ("kind", 0);
            t.mac = e.getProperty ("mac", "").toString();
            t.parameter = (int)e.getProperty ("parameter", 0);
            const int key = (int)e.getProperty ("key", -1);
            if (t.kind < Target::NodeGain || t.kind > Target::SelectNext || key < 0 || key > 0x10f7f
                || ((key >> 8) & 0xff) > 15 || (key & 0xff) > 127 || (key >> 16) > 1) continue;
            for (auto it=mapping.begin(); it!=mapping.end();) it=it->second==t ? mapping.erase(it) : std::next(it);
            mapping.emplace (key, t);
        }
}

void MidiLearn::rekey (const juce::String& from, const juce::String& to)
{
    bool any = false;
    for (auto& [key, t] : mapping)
        if (t.mac == from) { t.mac = to; any = true; }
    if (any && onMappingChanged)
        onMappingChanged();
}
