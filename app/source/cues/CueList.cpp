#include "cues/CueList.h"

#include "core/Text.h"
#include "nodes/NodeManager.h"
#include "ui/MapaTheme.h"

extern "C" {
#include "mapa_protocol.h"
}

CueList::CueList (NodeManager& n) : nodes (n) {}

void CueList::changed() { nodes.markDirty(); }

void CueList::go()
{
    if (const int n = nextIndex(); n >= 0)
        fire (n);
    else
        nodes.log ("GO : dernière cue atteinte"_u8);
}

void CueList::previous()
{
    if (current > 0)
        fire (current - 1);
}

void CueList::fire (int index)
{
    if (index < 0 || index >= (int) list.size())
        return;
    const auto& c = list[(size_t) index];
    const double fadeMs = c.fadeSec * 1000.0;
    for (auto& [mac, db] : c.levels)
        nodes.fadeTo (mac, db, fadeMs);
    juce::String action;
    switch (c.transport)
    {
        case Cue::Transport::Play: nodes.transportPlay (nodes.suggestedStartDelayMs()); action = ", lecture"; break;
        case Cue::Transport::Stop: nodes.stopAll ((int) juce::jmax (50.0, fadeMs), true); action = juce::String::fromUTF8 (", arrêt"); break;
        case Cue::Transport::Pause: nodes.transportPause (10); action = ", pause"; break;
        case Cue::Transport::PlayFrom:
        {
            bool found = false;
            if (markers)
                for (const auto& [name, us] : markers())
                    if (name == c.marker)
                    {
                        nodes.transportSeek (us, nodes.suggestedStartDelayMs());
                        nodes.transportPlay (nodes.suggestedStartDelayMs());
                        found = true;
                        break;
                    }
            action = found ? juce::String::fromUTF8 (", lecture depuis « ") + c.marker + juce::String::fromUTF8 (" »")
                           : juce::String::fromUTF8 (", marqueur « ") + c.marker + juce::String::fromUTF8 (" » introuvable");
            break;
        }
        case Cue::Transport::None: break;
    }
    current = index;
    nodes.log ("GO : cue "_u8 + juce::String (index + 1) + " « "_u8 + c.name + " », fondu "_u8 + juce::String (c.fadeSec, 1) + " s" + action);
}

int CueList::addFromCurrentState (int afterIndex)
{
    Cue c;
    c.name = "Cue " + juce::String ((int) list.size() + 1);
    for (auto& n : nodes.snapshot())
        c.levels[n.mac] = n.fading ? n.fadeToDb : n.gainDb;
    const int at = juce::jlimit (0, (int) list.size(), afterIndex + 1);
    list.insert (list.begin() + at, c);
    if (current >= at)
        ++current;
    changed();
    return at;
}

void CueList::updateFromCurrentState (int index)
{
    if (index < 0 || index >= (int) list.size())
        return;
    auto& c = list[(size_t) index];
    c.levels.clear();
    for (auto& n : nodes.snapshot())
        c.levels[n.mac] = n.fading ? n.fadeToDb : n.gainDb;
    changed();
}

void CueList::remove (int index)
{
    if (index < 0 || index >= (int) list.size())
        return;
    list.erase (list.begin() + index);
    if (current >= index)
        --current;
    changed();
}

void CueList::move (int index, int delta)
{
    const int to = index + delta;
    if (index < 0 || to < 0 || index >= (int) list.size() || to >= (int) list.size())
        return;
    std::swap (list[(size_t) index], list[(size_t) to]);
    if (current == index)
        current = to;
    else if (current == to)
        current = index;
    changed();
}

void CueList::setName (int i, const juce::String& s)
{
    if (i >= 0 && i < (int) list.size()) { list[(size_t) i].name = s; changed(); }
}

void CueList::setNotes (int i, const juce::String& s)
{
    if (i >= 0 && i < (int) list.size()) { list[(size_t) i].notes = s; changed(); }
}

void CueList::setFade (int i, double sec)
{
    if (i >= 0 && i < (int) list.size()) { list[(size_t) i].fadeSec = juce::jlimit (0.0, 600.0, sec); changed(); }
}

void CueList::setTransport (int i, Cue::Transport t, const juce::String& marker)
{
    if (i >= 0 && i < (int) list.size()) { list[(size_t) i].transport = t; list[(size_t) i].marker = marker; changed(); }
}

juce::String CueList::levelsSummary (int index) const
{
    if (index < 0 || index >= (int) list.size())
        return {};
    const auto snap = nodes.snapshot();
    juce::StringArray parts;
    for (auto& [mac, db] : list[(size_t) index].levels)
    {
        juce::String name = mac.getLastCharacters (5);
        for (auto& n : snap)
            if (n.mac == mac)
                name = n.displayName();
        parts.add (name + " " + MapaTheme::formatDb (db) + " dB");
    }
    return parts.joinIntoString (" · "_u8);
}

juce::var CueList::toVar() const
{
    juce::Array<juce::var> arr;
    for (auto& c : list)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("name", c.name);
        o->setProperty ("notes", c.notes);
        o->setProperty ("fade", c.fadeSec);
        o->setProperty ("transport", (int) c.transport);
        o->setProperty ("marker", c.marker);
        auto* lv = new juce::DynamicObject();
        for (auto& [mac, db] : c.levels)
            lv->setProperty (mac, db);
        o->setProperty ("levels", juce::var (lv));
        arr.add (juce::var (o));
    }
    return arr;
}

void CueList::fromVar (const juce::var& v)
{
    list.clear();
    current = -1;
    if (auto* arr = v.getArray())
        for (auto& e : *arr)
        {
            Cue c;
            c.name = e.getProperty ("name", "").toString();
            c.notes = e.getProperty ("notes", "").toString();
            c.fadeSec = (double) e.getProperty ("fade", 3.0);
            c.transport = (Cue::Transport) juce::jlimit (0, 4, (int) e.getProperty ("transport", 0));
            c.marker = e.getProperty ("marker", "").toString();
            if (auto* lv = e.getProperty ("levels", {}).getDynamicObject())
                for (auto& p : lv->getProperties())
                    c.levels[p.name.toString()] = (float) p.value;
            list.push_back (c);
        }
}

void CueList::rekey (const juce::String& from, const juce::String& to)
{
    for (auto& c : list)
        if (auto it = c.levels.find (from); it != c.levels.end())
        {
            const float db = it->second;
            c.levels.erase (it);
            c.levels[to] = db;
        }
    changed();
}
