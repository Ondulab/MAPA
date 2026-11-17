#include "project/ProjectStore.h"

#include "cues/CueList.h"
#include "files/FileSyncService.h"
#include "midi/MidiLearn.h"
#include "nodes/NodeManager.h"
#include "nodes/FxSettings.h"
#include "montage/Montage.h"
#include "spatial/Spatial.h"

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
          const FileSyncService& files, const CueList& cues, const Montage* montage, const SpatialScene* spatial)
{
    auto* root = new juce::DynamicObject();
    root->setProperty ("format", "mapa-session");
    root->setProperty ("version", 1);
    root->setProperty ("roomW", room.widthM);
    root->setProperty ("roomH", room.heightM);
    root->setProperty ("masterDb", nodes.getMasterDb());
    { auto* fx = new juce::DynamicObject(); fx->setProperty ("column", room.fxColumn); fx->setProperty ("open", room.fxPanelOpen);
      root->setProperty ("fxPanel", juce::var (fx)); }
    root->setProperty ("fxPresets", FxSettings::presetsToVar (room.fxPresets));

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
        o->setProperty ("players", PlayerDoc::bankToVar (n.players));
        o->setProperty ("paOn", n.paOn);
        o->setProperty ("outRoute", n.outRoute);
        o->setProperty ("outVolDb", n.outVolDb);
        o->setProperty ("fx", FxSettings::toVar (n.fx));
        o->setProperty ("lastHpfHz", n.lastHpfHz);
        o->setProperty ("lastLpfHz", n.lastLpfHz);
        arr.add (juce::var (o));
    }
    root->setProperty ("nodes", arr);
    root->setProperty ("midi", midi.toVar());
    root->setProperty ("library", files.libraryToVar());
    root->setProperty ("cues", cues.toVar());
    if (montage != nullptr)
        root->setProperty ("montage", montage->toVar());
    if (spatial != nullptr)
        root->setProperty ("spatial", spatial->toVar());

    if (f.getParentDirectory().createDirectory().failed()) return false;
    juce::TemporaryFile temp (f);
    return temp.getFile().replaceWithText (juce::JSON::toString (juce::var (root))) && temp.overwriteTargetFileWithTemporary();
}

bool load (const juce::File& f, NodeManager& nodes, MidiLearn& midi, RoomSettings& room, FileSyncService& files,
           CueList& cues, Montage* montage, SpatialScene* spatial)
{
    if (! f.existsAsFile() || files.isBusy())
        return false;
    const auto v = juce::JSON::parse (f);
    if (v.getProperty ("format", "").toString() != "mapa-session" || (int)v.getProperty("version",0) != 1
        || !v.getProperty("nodes",{}).isArray())
        return false;

    const float width = (float)v.getProperty("roomW",20), height = (float)v.getProperty("roomH",14);
    const float master = (float)v.getProperty("masterDb",0);
    if (!std::isfinite(width) || !std::isfinite(height) || width <= 0 || height <= 0 || !std::isfinite(master)) return false;
    std::vector<NodeInfo> replacement;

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
            n.players = PlayerDoc::bankFromVar (e.getProperty ("players", {}));
            n.paOn = (bool) e.getProperty ("paOn", true);
            n.outRoute = (int) e.getProperty ("outRoute", 0);
            n.outVolDb = (int) e.getProperty ("outVolDb", 0);
            n.fx = FxSettings::fromVar (e.getProperty ("fx", {}));
            FxSettings::adoptModules (n.fx);
            n.lastHpfHz = (float) e.getProperty ("lastHpfHz", n.fx.hpf_hz >= 20 ? n.fx.hpf_hz : 80.0f);
            n.lastLpfHz = (float) e.getProperty ("lastLpfHz", n.fx.lpf_hz >= 20 ? n.fx.lpf_hz : 12000.0f);
            if (!std::isfinite(n.lastHpfHz) || !std::isfinite(n.lastLpfHz)) return false;
            if (!std::isfinite(n.x) || !std::isfinite(n.y) || !std::isfinite(n.gainDb)) return false;
            n.gainDb = juce::jlimit(-60.0f,6.0f,n.gainDb);
            replacement.push_back(n);
        }

    nodes.replaceSessionNodes(std::move(replacement));
    room.widthM=width; room.heightM=height;
    { const auto fx = v.getProperty ("fxPanel", {}); // « fxWindow » des sessions antérieures au 16/11/2026 ignoré (fenêtre Effets retirée)
      room.fxColumn = juce::jlimit (0, 3, (int) fx.getProperty ("column", 0));
      room.fxPanelOpen = (bool) fx.getProperty ("open", true); }
    room.fxPresets = FxSettings::presetsFromVar (v.getProperty ("fxPresets", {}));
    nodes.setMasterDb (master);
    midi.fromVar (v.getProperty ("midi", {}));
    files.libraryFromVar (v.getProperty ("library", {}));
    cues.fromVar (v.getProperty ("cues", {}));
    if (montage != nullptr)
        montage->fromVar (v.getProperty ("montage", {}));
    if (spatial != nullptr)
        spatial->fromVar (v.getProperty ("spatial", {}));
    nodes.consumeDirty();
    return true;
}
} // namespace ProjectStore
