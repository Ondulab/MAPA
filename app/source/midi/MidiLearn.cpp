#include "midi/MidiLearn.h"

MidiLearn::MidiLearn()
{
    rescanDevices();
    startTimer (2000);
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
    if (m.isNoteOn())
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
    if (learning)
    {
        // une cible = un contrôle : on retire l'ancienne affectation de la cible
        clear (*learning);
        mapping[key] = *learning;
        learning.reset();
        if (onMappingChanged)
            onMappingChanged();
        return;
    }
    auto it = mapping.find (key);
    if (it == mapping.end() || ! onControl)
        return;
    const float norm = m.isController() ? (float) m.getControllerValue() / 127.0f : 1.0f;
    onControl (it->second, norm);
}

void MidiLearn::startLearn (const Target& t) { learning = t; }

void MidiLearn::cancelLearn() { learning.reset(); }

void MidiLearn::clear (const Target& t)
{
    for (auto it = mapping.begin(); it != mapping.end();)
        it = (it->second == t) ? mapping.erase (it) : std::next (it);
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
        arr.add (juce::var (o));
    }
    return arr;
}

void MidiLearn::fromVar (const juce::var& v)
{
    mapping.clear();
    if (auto* arr = v.getArray())
        for (auto& e : *arr)
        {
            Target t;
            t.kind = (Target::Kind) (int) e.getProperty ("kind", 0);
            t.mac = e.getProperty ("mac", "").toString();
            mapping[(int) e.getProperty ("key", -1)] = t;
        }
}
