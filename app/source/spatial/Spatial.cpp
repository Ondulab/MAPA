#include "spatial/Spatial.h"

juce::Point<float> SpatialSource::positionAt (juce::int64 relUs) const
{
    if (path.empty())
        return { x, y };
    if (relUs <= path.front().us)
        return { path.front().x, path.front().y };
    for (size_t k = 1; k < path.size(); ++k)
        if (relUs <= path[k].us)
        {
            const auto& a = path[k - 1];
            const auto& b = path[k];
            const float t = b.us > a.us ? (float) (relUs - a.us) / (float) (b.us - a.us) : 1.0f;
            return { a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t };
        }
    return { path.back().x, path.back().y };
}

juce::var SpatialSource::toVar() const
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("id", (juce::int64) id);
    o->setProperty ("name", name);
    o->setProperty ("mode", mode);
    o->setProperty ("file", file);
    o->setProperty ("inputChannel", inputChannel);
    o->setProperty ("matrixChannel", matrixChannel);
    o->setProperty ("startUs", startUs);
    o->setProperty ("x", x);
    o->setProperty ("y", y);
    o->setProperty ("rolloffDb", rolloffDb);
    o->setProperty ("blurM", blurM);
    o->setProperty ("gainDb", gainDb);
    juce::Array<juce::var> keys;
    for (const auto& k : path)
        keys.add (juce::Array<juce::var> { k.us, k.x, k.y });
    o->setProperty ("path", keys);
    return juce::var (o);
}

SpatialSource SpatialSource::fromVar (const juce::var& v)
{
    SpatialSource s;
    s.id = (uint32_t) (juce::int64) v.getProperty ("id", 0);
    s.name = v.getProperty ("name", "").toString();
    s.mode = juce::jlimit (0, 2, (int) v.getProperty ("mode", 0));
    s.file = v.getProperty ("file", "").toString();
    s.inputChannel = juce::jlimit (0, 63, (int) v.getProperty ("inputChannel", 0));
    s.matrixChannel = juce::jlimit (0, 3, (int) v.getProperty ("matrixChannel", 0));
    s.startUs = juce::jmax<juce::int64> (0, (juce::int64) v.getProperty ("startUs", 0));
    s.x = (float) v.getProperty ("x", 10.0f);
    s.y = (float) v.getProperty ("y", 7.0f);
    s.rolloffDb = juce::jlimit (1.0f, 24.0f, (float) v.getProperty ("rolloffDb", 6.0f));
    s.blurM = juce::jlimit (0.0f, 10.0f, (float) v.getProperty ("blurM", 0.5f));
    s.gainDb = juce::jlimit (-60.0f, 12.0f, (float) v.getProperty ("gainDb", 0.0f));
    if (auto* keys = v.getProperty ("path", {}).getArray())
        for (const auto& k : *keys)
            if (k.isArray() && k.size() == 3)
                s.path.push_back ({ juce::jmax<juce::int64> (0, (juce::int64) k[0]), (float) k[1], (float) k[2] });
    std::sort (s.path.begin(), s.path.end(), [] (const SpatialKey& a, const SpatialKey& b) { return a.us < b.us; });
    for (auto* f : { &s.x, &s.y, &s.rolloffDb, &s.blurM, &s.gainDb })
        if (! std::isfinite (*f)) *f = 0.0f;
    return s;
}

namespace Dbap
{
std::vector<float> gains (juce::Point<float> src, const std::vector<juce::Point<float>>& speakers, float rolloffDb, float blurM)
{
    std::vector<float> g (speakers.size(), 0.0f);
    if (speakers.empty())
        return g;
    // a = R / (20 log10 2) : exposant de distance ; d = distance « floutée »
    const double a = juce::jmax (0.1, (double) rolloffDb) / (20.0 * std::log10 (2.0));
    const double blur2 = (double) blurM * (double) blurM;
    double sum = 0.0;
    std::vector<double> inv (speakers.size());
    for (size_t i = 0; i < speakers.size(); ++i)
    {
        const double dx = src.x - speakers[i].x, dy = src.y - speakers[i].y;
        const double d = std::sqrt (dx * dx + dy * dy + blur2 + 1e-9);
        inv[i] = 1.0 / std::pow (d, a);
        sum += inv[i] * inv[i];
    }
    const double k = 1.0 / std::sqrt (sum);
    for (size_t i = 0; i < speakers.size(); ++i)
        g[i] = (float) (k * inv[i]);
    return g;
}
} // namespace Dbap

SpatialSource* SpatialScene::find (uint32_t id)
{
    for (auto& s : sources)
        if (s.id == id) return &s;
    return nullptr;
}

std::vector<const SpatialSource*> SpatialScene::liveSources() const
{
    std::vector<const SpatialSource*> out;
    for (const auto& s : sources)
        if (s.mode == SpatialSource::Live && out.size() < 8) out.push_back (&s);
    return out;
}

SpatialSource& SpatialScene::add (const juce::String& name, int mode)
{
    SpatialSource s;
    s.id = nextId++;
    s.name = name;
    s.mode = mode;
    sources.push_back (s);
    changed();
    return sources.back();
}

void SpatialScene::remove (uint32_t id)
{
    sources.erase (std::remove_if (sources.begin(), sources.end(), [id] (const SpatialSource& s) { return s.id == id; }), sources.end());
    changed();
}

juce::var SpatialScene::toVar() const
{
    juce::Array<juce::var> arr;
    for (const auto& s : sources)
        arr.add (s.toVar());
    auto* o = new juce::DynamicObject();
    o->setProperty ("sources", arr);
    o->setProperty ("nextId", (juce::int64) nextId);
    o->setProperty ("monitor", monitor);
    o->setProperty ("monitorExtraMs", monitorExtraMs);
    return juce::var (o);
}

void SpatialScene::fromVar (const juce::var& v)
{
    sources.clear();
    uint32_t maxId = 0;
    if (auto* arr = v.getProperty ("sources", {}).getArray())
        for (const auto& s : *arr)
        {
            sources.push_back (SpatialSource::fromVar (s));
            maxId = juce::jmax (maxId, sources.back().id);
        }
    nextId = juce::jmax ((uint32_t) (juce::int64) v.getProperty ("nextId", 1), maxId + 1);
    monitor = (bool) v.getProperty ("monitor", false);
    monitorExtraMs = juce::jlimit (0, 500, (int) v.getProperty ("monitorExtraMs", 0));
    changed();
}
