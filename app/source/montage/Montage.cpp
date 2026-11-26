#include "montage/Montage.h"

#include <algorithm>
#include <set>

namespace
{
juce::var clipToVar (const MontageClip& c)
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("id", (juce::int64) c.id);
    o->setProperty ("file", c.file);
    o->setProperty ("startUs", c.startUs);
    o->setProperty ("in", c.in);
    o->setProperty ("len", c.len);
    o->setProperty ("speed", c.speed);
    o->setProperty ("gainDb", c.gainDb);
    o->setProperty ("fadeInMs", c.fadeInMs);
    o->setProperty ("fadeOutMs", c.fadeOutMs);
    o->setProperty ("curveIn", c.curveIn);
    o->setProperty ("curveOut", c.curveOut);
    o->setProperty ("mute", c.mute);
    o->setProperty ("matrix", c.matrix);
    return juce::var (o);
}

MontageClip clipFromVar (const juce::var& v)
{
    MontageClip c;
    c.id = (uint32_t) (juce::int64) v.getProperty ("id", 0);
    c.file = v.getProperty ("file", "").toString();
    c.startUs = juce::jmax<juce::int64> (0, (juce::int64) v.getProperty ("startUs", 0));
    c.in = juce::jmax<juce::int64> (0, (juce::int64) v.getProperty ("in", 0));
    c.len = juce::jmax<juce::int64> (0, (juce::int64) v.getProperty ("len", 0));
    c.speed = juce::jlimit (0.25f, 2.0f, (float) v.getProperty ("speed", 1.0f));
    c.gainDb = juce::jlimit (-80.0f, 12.0f, (float) v.getProperty ("gainDb", 0.0f));
    c.fadeInMs = juce::jlimit (0, 600000, (int) v.getProperty ("fadeInMs", 0));
    c.fadeOutMs = juce::jlimit (0, 600000, (int) v.getProperty ("fadeOutMs", 0));
    c.curveIn = juce::jlimit (0, 2, (int) v.getProperty ("curveIn", 0));
    c.curveOut = juce::jlimit (0, 2, (int) v.getProperty ("curveOut", 0));
    c.mute = (bool) v.getProperty ("mute", false);
    c.matrix = juce::jlimit (-1, PB_MATRIX - 1, (int) v.getProperty ("matrix", -1));
    if (! std::isfinite (c.speed)) c.speed = 1.0f;
    if (! std::isfinite (c.gainDb)) c.gainDb = 0.0f;
    c.clampFades(); // sessions antérieures : un fondu plus long que le clip
    return c;
}

juce::var marksToVar (const std::vector<MontageMark>& marks)
{
    juce::Array<juce::var> a;
    for (const auto& m : marks)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("us", m.us);
        o->setProperty ("name", m.name);
        a.add (juce::var (o));
    }
    return a;
}

std::vector<MontageMark> marksFromVar (const juce::var& v)
{
    std::vector<MontageMark> out;
    if (auto* a = v.getArray())
        for (const auto& m : *a)
            out.push_back ({ juce::jmax<juce::int64> (0, (juce::int64) m.getProperty ("us", 0)), m.getProperty ("name", "").toString() });
    std::sort (out.begin(), out.end(), [] (const MontageMark& a, const MontageMark& b) { return a.us < b.us; });
    return out;
}

const char* curveKey (int c) { return c == 1 ? "power" : c == 2 ? "s" : "lin"; }
} // namespace

// Annuler / rétablir : l'état entier avant et après (simple et sûr).
struct Montage::Snapshot : public juce::UndoableAction
{
    Snapshot (Montage& m, State b, State a) : owner (m), before (std::move (b)), after (std::move (a)) {}
    bool perform() override { owner.replace (after, true); return true; }
    bool undo() override { owner.replace (before, true); return true; }
    int getSizeInUnits() override { return 1; }
    Montage& owner;
    State before, after;
};

Montage::Montage() = default;

Montage::State Montage::state() const
{
    const juce::ScopedLock sl (lock);
    return current;
}

std::map<juce::String, Montage::Compiled> Montage::compiled() const
{
    const juce::ScopedLock sl (lock);
    return cache;
}

Montage::Compiled Montage::compiledFor (const juce::String& role) const
{
    const juce::ScopedLock sl (lock);
    auto it = cache.find (role);
    return it != cache.end() ? it->second : Compiled {};
}

bool Montage::edit (const juce::String& description, std::function<void (State&)> f)
{
    auto before = state();
    auto after = before;
    f (after);
    for (auto& t : after.tracks)
        for (auto& c : t.clips) c.clampFades(); // rognage, vitesse ou saisie : les fondus suivent la durée
    // budget de voix : un oiseau qui tenait doit tenir encore
    std::set<juce::String> roles;
    for (const auto& t : after.tracks) roles.insert (t.role);
    for (const auto& r : roles)
    {
        const auto c = compileRole (after, r);
        if (c.overflowAtUs >= 0 && compileRole (before, r).overflowAtUs < 0)
        {
            const auto t = (double) c.overflowAtUs * 1e-6;
            refusal = juce::String::fromUTF8 ("Refusé : « ") + (roleName ? roleName (r) : r) + juce::String::fromUTF8 (" » aurait ")
                      + juce::String (c.peak) + juce::String::fromUTF8 (" sons à ") + juce::String::formatted ("%d:%04.1f", (int) t / 60, std::fmod (t, 60.0))
                      + juce::String::fromUTF8 (" (préparation comprise), au plus ") + juce::String (kVoices);
            return false;
        }
    }
    refusal.clear();
    undoManager.beginNewTransaction (description);
    undoManager.perform (new Snapshot (*this, std::move (before), std::move (after)));
    return true;
}

void Montage::replace (const State& next, bool notify)
{
    std::map<juce::String, Compiled> c;
    std::set<juce::String> roles;
    for (const auto& t : next.tracks)
        roles.insert (t.role);
    for (const auto& r : roles)
        c[r] = compileRole (next, r);
    {
        const juce::ScopedLock sl (lock);
        current = next;
        cache = std::move (c);
    }
    if (notify)
        sendChangeMessage();
}

MontageClip* Montage::findClip (State& s, uint32_t id, int* track)
{
    for (int t = 0; t < (int) s.tracks.size(); ++t)
        for (auto& c : s.tracks[(size_t) t].clips)
            if (c.id == id)
            {
                if (track) *track = t;
                return &c;
            }
    return nullptr;
}

uint32_t Montage::split (State& s, uint32_t id, juce::int64 t)
{
    int track = -1;
    auto* c = findClip (s, id, &track);
    if (c == nullptr || t <= c->startUs || t >= c->endUs())
        return 0;
    const auto firstLen = (juce::int64) ((double) (t - c->startUs) / 1e6 * 48000.0 * c->speed);
    MontageClip second = *c;
    second.id = s.nextId++;
    second.startUs = t;
    second.in = c->in + firstLen;
    second.len = c->len - firstLen;
    second.fadeInMs = 0;
    c->len = firstLen;
    c->fadeOutMs = 0;
    s.tracks[(size_t) track].clips.push_back (second);
    return second.id;
}

juce::int64 Montage::lengthUs (const State& s)
{
    juce::int64 end = 0;
    for (const auto& t : s.tracks)
        for (const auto& c : t.clips)
            end = juce::jmax (end, c.endUs());
    for (const auto& h : s.holds)
        end = juce::jmax (end, h.us);
    return end;
}

void Montage::rekey (const juce::String& from, const juce::String& to)
{
    auto s = state();
    bool any = false;
    for (auto& t : s.tracks)
        if (t.role == from) { t.role = to; any = true; }
    if (any)
        replace (s, true); // pas une édition de l'utilisateur : hors annulation
}

Montage::Compiled Montage::compileRole (const State& s, const juce::String& role)
{
    Compiled out;
    for (const auto& h : s.holds)
        out.holds.push_back (h.us);
    struct Edge { juce::int64 t; int d; };
    std::vector<Edge> edges;
    juce::Array<juce::var> clipsJson;
    for (const auto& t : s.tracks)
    {
        if (t.role != role || t.mute) continue;
        for (const auto& c : t.clips)
        {
            if (c.mute || c.file.isEmpty() || c.len <= 0) continue;
            pb_clip_t pc {};
            pc.id = c.id;
            std::snprintf (pc.file, PB_NAME, "%s", c.file.toRawUTF8());
            pc.at_us = c.startUs;
            pc.in = (uint32_t) c.in;
            pc.len = (uint32_t) c.len;
            pc.speed = c.speed;
            pc.gain = juce::Decibels::decibelsToGain (c.gainDb, -80.0f);
            pc.fade_in_ms = (uint32_t) c.fadeInMs;
            pc.fade_out_ms = (uint32_t) c.fadeOutMs;
            pc.curve_in = (uint8_t) c.curveIn;
            pc.curve_out = (uint8_t) c.curveOut;
            pc.matrix = (int8_t) c.matrix; // -1 par défaut : un clip ordinaire n'est jamais modulé
            out.clips.push_back (pc);
            out.files.addIfNotAlreadyThere (c.file);
            // la voix est occupée de la préparation à la fin du clip
            edges.push_back ({ juce::jmax<juce::int64> (0, c.startUs - kPrepareUs), +1 });
            edges.push_back ({ c.endUs(), -1 });

            auto* o = new juce::DynamicObject();
            o->setProperty ("id", (juce::int64) c.id);
            o->setProperty ("file", c.file);
            o->setProperty ("at_us", c.startUs);
            o->setProperty ("in", c.in);
            o->setProperty ("len", c.len);
            o->setProperty ("speed", c.speed);
            o->setProperty ("gain_db", c.gainDb);
            o->setProperty ("fade_in_ms", c.fadeInMs);
            o->setProperty ("fade_out_ms", c.fadeOutMs);
            o->setProperty ("curve_in", curveKey (c.curveIn));
            o->setProperty ("curve_out", curveKey (c.curveOut));
            if (c.matrix >= 0) o->setProperty ("matrix", c.matrix);
            clipsJson.add (juce::var (o));
        }
    }
    // pic de voix : balayage des bords (une fin avant un début au même instant)
    std::sort (edges.begin(), edges.end(), [] (const Edge& a, const Edge& b) { return a.t != b.t ? a.t < b.t : a.d < b.d; });
    int n = 0;
    for (const auto& e : edges)
    {
        n += e.d;
        if (n > out.peak) out.peak = n;
        if (n > kVoices && out.overflowAtUs < 0) out.overflowAtUs = e.t + kPrepareUs;
    }
    if (clipsJson.isEmpty())
        return out;
    auto* root = new juce::DynamicObject();
    root->setProperty ("format", "mapa-score");
    root->setProperty ("version", 1);
    root->setProperty ("role", role);
    root->setProperty ("voices_reserved", juce::jmin (out.peak, kVoices));
    root->setProperty ("clips", clipsJson);
    juce::Array<juce::var> holds;
    for (const auto& h : s.holds)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("at_us", h.us);
        o->setProperty ("name", h.name);
        holds.add (juce::var (o));
    }
    root->setProperty ("holds", holds);
    root->setProperty ("end_us", lengthUs (s));
    out.json = juce::JSON::toString (juce::var (root), true);
    return out;
}

juce::var Montage::toVar() const
{
    const auto s = state();
    auto* root = new juce::DynamicObject();
    juce::Array<juce::var> tracks;
    for (const auto& t : s.tracks)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("role", t.role);
        o->setProperty ("name", t.name);
        o->setProperty ("mute", t.mute);
        juce::Array<juce::var> clips;
        for (const auto& c : t.clips)
            clips.add (clipToVar (c));
        o->setProperty ("clips", clips);
        tracks.add (juce::var (o));
    }
    root->setProperty ("tracks", tracks);
    root->setProperty ("markers", marksToVar (s.markers));
    root->setProperty ("holds", marksToVar (s.holds));
    root->setProperty ("nextId", (juce::int64) s.nextId);
    return juce::var (root);
}

void Montage::fromVar (const juce::var& v)
{
    State s;
    if (auto* tracks = v.getProperty ("tracks", {}).getArray())
        for (const auto& tv : *tracks)
        {
            MontageTrack t;
            t.role = tv.getProperty ("role", "").toString();
            t.name = tv.getProperty ("name", "").toString();
            t.mute = (bool) tv.getProperty ("mute", false);
            if (auto* clips = tv.getProperty ("clips", {}).getArray())
                for (const auto& cv : *clips)
                    t.clips.push_back (clipFromVar (cv));
            if (t.role.isNotEmpty())
                s.tracks.push_back (std::move (t));
        }
    s.markers = marksFromVar (v.getProperty ("markers", {}));
    s.holds = marksFromVar (v.getProperty ("holds", {}));
    uint32_t maxId = 0;
    for (const auto& t : s.tracks)
        for (const auto& c : t.clips)
            maxId = juce::jmax (maxId, c.id);
    s.nextId = juce::jmax ((uint32_t) (juce::int64) v.getProperty ("nextId", 1), maxId + 1);
    undoManager.clearUndoHistory();
    replace (s, true);
}
