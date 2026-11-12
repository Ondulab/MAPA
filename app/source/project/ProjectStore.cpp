#include "project/ProjectStore.h"

#include "cues/CueList.h"
#include "files/FileSyncService.h"
#include "midi/MidiLearn.h"
#include "nodes/NodeManager.h"

namespace ProjectStore
{
juce::File defaultFile()
{
   #if JUCE_MAC
    // userApplicationDataDirectory = ~/Library sur macOS
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
        .getChildFile ("Application Support/MAPA")
        .getChildFile ("session.json");
   #else
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
        .getChildFile ("MAPA")
        .getChildFile ("session.json");
   #endif
}

bool save (const juce::File& f, NodeManager& nodes, const MidiLearn& midi, const RoomSettings& room,
          const FileSyncService& files, const CueList& cues)
{
    auto* root = new juce::DynamicObject();
    root->setProperty ("format", "mapa-session");
    root->setProperty ("version", 1);
    root->setProperty ("roomW", room.widthM);
    root->setProperty ("roomH", room.heightM);
    root->setProperty ("masterDb", nodes.getMasterDb());

    juce::Array<juce::var> arr;
    for (const auto& n : nodes.snapshot())
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("mac", n.mac);
        o->setProperty ("name", n.name);
        o->setProperty ("colour", n.colour.toString());
        o->setProperty ("x", n.x);
        o->setProperty ("y", n.y);
        o->setProperty ("placed", n.placed);
        o->setProperty ("gainDb", n.gainDb);
        o->setProperty ("mute", n.mute);
        o->setProperty ("file", n.file);
        o->setProperty ("loop", n.loop);
        o->setProperty ("paOn", n.paOn);
        o->setProperty ("outRoute", n.outRoute);
        o->setProperty ("outVolDb", n.outVolDb);
        arr.add (juce::var (o));
    }
    root->setProperty ("nodes", arr);
    root->setProperty ("midi", midi.toVar());
    root->setProperty ("library", files.libraryToVar());
    root->setProperty ("cues", cues.toVar());

    f.getParentDirectory().createDirectory();
    return f.replaceWithText (juce::JSON::toString (juce::var (root)));
}

bool load (const juce::File& f, NodeManager& nodes, MidiLearn& midi, RoomSettings& room, FileSyncService& files,
           CueList& cues)
{
    if (! f.existsAsFile())
        return false;
    const auto v = juce::JSON::parse (f);
    if (v.getProperty ("format", "").toString() != "mapa-session")
        return false;

    room.widthM = (float) v.getProperty ("roomW", room.widthM);
    room.heightM = (float) v.getProperty ("roomH", room.heightM);

    if (auto* arr = v.getProperty ("nodes", {}).getArray())
        for (auto& e : *arr)
        {
            NodeInfo n;
            n.mac = e.getProperty ("mac", "").toString();
            if (n.mac.isEmpty())
                continue;
            n.name = e.getProperty ("name", "").toString();
            n.colour = juce::Colour::fromString (e.getProperty ("colour", "ff00d9ff").toString());
            n.x = (float) e.getProperty ("x", 10.0f);
            n.y = (float) e.getProperty ("y", 7.0f);
            n.placed = (bool) e.getProperty ("placed", false);
            n.gainDb = (float) e.getProperty ("gainDb", -6.0f);
            n.mute = (bool) e.getProperty ("mute", false);
            n.file = e.getProperty ("file", "").toString();
            n.loop = (bool) e.getProperty ("loop", false);
            n.paOn = (bool) e.getProperty ("paOn", true);
            n.outRoute = (int) e.getProperty ("outRoute", 0);
            n.outVolDb = (int) e.getProperty ("outVolDb", 0);
            nodes.addKnownNode (n);
        }

    nodes.setMasterDb ((float) v.getProperty ("masterDb", 0.0f));
    midi.fromVar (v.getProperty ("midi", {}));
    files.libraryFromVar (v.getProperty ("library", {}));
    cues.fromVar (v.getProperty ("cues", {}));
    nodes.consumeDirty();
    return true;
}
} // namespace ProjectStore
