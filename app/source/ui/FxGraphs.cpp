#include "ui/FxGraphs.h"
#include "ui/MapaTheme.h"
#include "core/Text.h"
#include "nodes/FxParameters.h"
#include "nodes/FxResponse.h"
#include "nodes/FxSummary.h"

using namespace MapaTheme;
using K = MidiLearn::Target;

namespace
{
constexpr float kDim = .45f;
juce::String ms (float v) { return juce::String ((int) std::round (v)) + " ms"; }
juce::String pct (float v) { return juce::String ((int) std::round (100 * v)) + " %"; }
void label (juce::Graphics& g, const juce::String& t, float cx, float y, float w = 44)
{
    g.drawText (t, juce::Rectangle<float> (w, 12).withCentre ({ cx, y + 6 }), juce::Justification::centred);
}
} // namespace

// --- base -------------------------------------------------------------------
juce::Rectangle<float> FxGraph::plot() const { return getLocalBounds().toFloat().withTrimmedLeft (12).withTrimmedRight (12).withTrimmedTop (18).withTrimmedBottom (16); }
bool FxGraph::on() const { return config().enabled && FxSummary::columnOn (config(), column); }
void FxGraph::beforeEdit (mapa_fx_config_t& c) { FxParameters::set (c, FxSummary::columnToggle[column], 1); }

int FxGraph::handleAt (juce::Point<float> pt) const
{
    int best = -1;
    float bestDist = 14;
    for (int h = numHandles(); --h >= 0;)
    {
        const float d = handle (h).pos.getDistanceFrom (pt);
        if (d < bestDist) { bestDist = d; best = h; }
    }
    return best;
}

void FxGraph::apply (const std::function<void (mapa_fx_config_t&)>& change)
{
    auto c = config();
    const auto before = c;
    beforeEdit (c);
    change (c);
    if (std::memcmp (&before, &c, sizeof c) != 0) host.graphEdit (c);
}

void FxGraph::mouseMove (const juce::MouseEvent& e)
{
    const int h = handleAt (e.position);
    if (h != hover) { hover = h; repaint(); }
}
void FxGraph::mouseExit (const juce::MouseEvent&) { if (hover >= 0) { hover = -1; repaint(); } }

void FxGraph::mouseDown (const juce::MouseEvent& e)
{
    if (! host.graphAvailable (column)) return;
    const int h = handleAt (e.position);
    if (e.mods.isPopupMenu()) { if (h >= 0) showMidiMenu (h); return; }
    if (host.graphMidi().mapMode())
    {
        if (h >= 0)
        {
            const auto c = controls (h).front();
            auto& midi = host.graphMidi();
            midi.startLearn (midi.effectiveTarget ({ c.kind, host.graphMac(), c.id }));
        }
        return;
    }
    dragging = h;
    if (h >= 0) host.graphHandlePicked (column, h);
}

void FxGraph::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging < 0) return;
    const int h = dragging;
    const auto p = e.position;
    apply ([this, h, p] (mapa_fx_config_t& c) { drag (h, p, c); });
}

void FxGraph::mouseUp (const juce::MouseEvent&) { dragging = -1; repaint(); }

void FxGraph::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! host.graphAvailable (column) || host.graphMidi().mapMode()) return;
    const int h = handleAt (e.position);
    if (h >= 0) apply ([this, h] (mapa_fx_config_t& c) { reset (h, c); });
}

void FxGraph::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (! host.graphAvailable (column)) return;
    const float delta = std::abs (w.deltaX) > std::abs (w.deltaY) ? -w.deltaX : w.deltaY;
    if (juce::approximatelyEqual (delta, 0.0f)) return;
    const float steps = (delta > 0 ? 1.0f : -1.0f) * (e.mods.isShiftDown() ? .2f : 1.0f);
    const int h = handleAt (e.position);
    auto c = config();
    beforeEdit (c);
    if (wheel (h, steps, c)) host.graphEdit (c);
}

void FxGraph::showMidiMenu (int h)
{
    juce::PopupMenu m;
    const auto list = controls (h);
    m.addSectionHeader (describe (h));
    for (size_t i = 0; i < list.size(); ++i)
    {
        const auto d = host.graphMidi().describe ({ list[i].kind, host.graphMac(), list[i].id });
        m.addItem ((int) i + 1, list[i].label + " : MIDI…"_u8 + (d.isNotEmpty() ? "  [" + d + "]" : juce::String()));
    }
    m.showMenuAsync (juce::PopupMenu::Options(), [safe = juce::Component::SafePointer<FxGraph> (this), list] (int r) {
        if (! safe || r <= 0 || r > (int) list.size()) return;
        const auto& c = list[(size_t) r - 1];
        safe->host.graphMidi().showMenu ({ c.kind, safe->host.graphMac(), c.id }, safe, safe->host.graphBirdName());
    });
}

void FxGraph::paint (juce::Graphics& g)
{
    const bool available = host.graphAvailable (column);
    const bool dim = host.graphDimmed() || ! available;
    g.setColour (kSurface);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), kRadiusLarge);
    {
        juce::Graphics::ScopedSaveState s (g);
        if (dim) g.setOpacity (kDim);
        paintGraph (g, plot(), on());
    }
    if (! available)
    {
        g.setColour (kHint);
        g.setFont (juce::FontOptions (kFontLabel));
        g.drawFittedText ("indisponible sur cet oiseau"_u8, getLocalBounds().reduced (8), juce::Justification::centred, 2);
        return;
    }
    const bool map = host.graphMidi().mapMode();
    for (int h = 0; h < numHandles(); ++h)
    {
        const auto hd = handle (h);
        const bool hot = h == hover || h == dragging;
        if (map)
        {
            g.setColour (kMidi);
            g.drawEllipse (juce::Rectangle<float> (22, 22).withCentre (hd.pos), 1.5f);
        }
        g.setColour ((dragging == h ? kHandleHot : on() ? kHandle : kTextMuted).withAlpha (dim ? kDim : 1.0f));
        const float r = hot ? 8.0f : 6.0f;
        if (hd.shape == 1)
        {
            juce::Path tri;
            tri.addTriangle (hd.pos.x - r, hd.pos.y - r * .8f, hd.pos.x + r, hd.pos.y - r * .8f, hd.pos.x, hd.pos.y + r * .8f);
            g.fillPath (tri);
        }
        else if (hd.shape == 2)
        {
            juce::Path d;
            d.addQuadrilateral (hd.pos.x, hd.pos.y - r, hd.pos.x + r, hd.pos.y, hd.pos.x, hd.pos.y + r, hd.pos.x - r, hd.pos.y);
            g.fillPath (d);
        }
        else
            g.fillEllipse (juce::Rectangle<float> (2 * r, 2 * r).withCentre (hd.pos));
        if (hd.label.isNotEmpty())
        {
            g.setColour (juce::Colours::black.withAlpha (.8f));
            g.setFont (juce::FontOptions (kFontSmall, juce::Font::bold));
            g.drawText (hd.label, juce::Rectangle<float> (16, 16).withCentre (hd.pos), juce::Justification::centred);
        }
    }
    const int shown = dragging >= 0 ? dragging : hover;
    if (shown >= 0)
    {
        g.setColour (kText);
        g.setFont (juce::FontOptions (kFontSmall));
        g.drawText (describe (shown), getLocalBounds().removeFromTop (16).reduced (6, 0), juce::Justification::centred);
    }
}

// --- égaliseur : coupe-bas, coupe-haut et trois bandes sur une seule courbe ----------------------
namespace
{
constexpr float kCurveDb = 18.0f; // ±18 dB affichés

class EqGraph : public FxGraph
{
public:
    EqGraph (FxGraphHost& h) : FxGraph (h, 0)
    {
        setTooltip ("Glisser une poignée : fréquence et gain · triangles : coupe-bas et coupe-haut, "
                    "hors du cadre = OFF · molette : largeur Q · double-clic : neutre · clic droit : MIDI"_u8);
    }

protected:
    juce::Rectangle<float> plot() const override { return getLocalBounds().toFloat().withTrimmedLeft (30).withTrimmedRight (16).withTrimmedTop (22).withTrimmedBottom (16); }
    float xOf (double hz) const { const auto p = plot(); return p.getX() + (float) FxResponse::hzToNorm (hz) * p.getWidth(); }
    double hzAt (float x) const { const auto p = plot(); return FxResponse::normToHz ((x - p.getX()) / p.getWidth()); }
    float yOf (double db) const { const auto p = plot(); return p.getCentreY() - (float) (db / kCurveDb) * p.getHeight() * .5f; }
    double dbAt (float y) const { const auto p = plot(); return juce::jlimit (-12.0, 12.0, (double) ((p.getCentreY() - y) / (p.getHeight() * .5f)) * kCurveDb); }

    int numHandles() const override { return 5; }
    Handle handle (int h) const override
    {
        const auto& c = config();
        if (h < 3) return { { xOf (c.eq[h].hz), yOf (c.eq[h].db) }, 0, juce::String (h + 1) };
        const float hz = h == 3 ? c.hpf_hz : c.lpf_hz;
        const auto p = plot();
        return { { hz < 20 ? (h == 3 ? p.getX() - 16 : p.getRight() + 9) : xOf (hz), p.getY() - 9 }, 1, {} };
    }
    void drag (int h, juce::Point<float> pt, mapa_fx_config_t& c) override
    {
        const auto p = plot();
        if (h < 3)
        {
            c.eq[h].hz = (float) std::round (hzAt (juce::jlimit (p.getX(), p.getRight(), pt.x)));
            c.eq[h].db = (float) (std::round (dbAt (pt.y) * 10) / 10);
            return;
        }
        const bool off = h == 3 ? pt.x < p.getX() - 6 : pt.x > p.getRight() + 4;
        const float hz = off ? 0.0f : (float) std::round (hzAt (juce::jlimit (p.getX(), p.getRight(), pt.x)));
        (h == 3 ? c.hpf_hz : c.lpf_hz) = hz;
    }
    bool wheel (int h, float steps, mapa_fx_config_t& c) override
    {
        if (h < 0 || h > 2) return false;
        c.eq[h].q = (float) juce::jlimit (.25, 8.0, std::round (c.eq[h].q * std::pow (1.06, (double) steps) * 100) / 100);
        return true;
    }
    void reset (int h, mapa_fx_config_t& c) override
    {
        const auto d = mapa_fx_defaults();
        if (h < 3) c.eq[h] = d.eq[h];
        else (h == 3 ? c.hpf_hz : c.lpf_hz) = 0;
    }
    std::vector<Control> controls (int h) const override
    {
        if (h < 3) return { { K::FxParameter, FxParameters::EqFirst + 3 * h, "Fréquence"_u8 }, { K::FxParameter, FxParameters::EqFirst + 3 * h + 1, "Gain" },
                            { K::FxParameter, FxParameters::EqFirst + 3 * h + 2, "Largeur Q" } };
        return { { K::FxParameter, h == 3 ? FxParameters::Hpf : FxParameters::Lpf, "Fréquence"_u8 },
                 { K::FxToggle, h == 3 ? FxParameters::HpfOn : FxParameters::LpfOn, "ON / OFF" } };
    }
    juce::String describe (int h) const override
    {
        const auto& c = config();
        if (h < 3) return "Bande "_u8 + juce::String (h + 1) + " · " + FxSummary::hzText (c.eq[h].hz) + " · "_u8 + FxSummary::dbText (c.eq[h].db) + " · Q " + juce::String (c.eq[h].q, 2);
        return (h == 3 ? "Coupe-bas "_u8 : "Coupe-haut "_u8) + FxSummary::filterText (h == 3 ? c.hpf_hz : c.lpf_hz);
    }
    void paintGraph (juce::Graphics& g, juce::Rectangle<float> p, bool isOn) override
    {
        g.setColour (kGrid);
        for (int db : { -12, -6, 0, 6, 12 }) g.drawHorizontalLine ((int) yOf (db), p.getX(), p.getRight());
        for (double hz : { 100.0, 1000.0, 10000.0 }) g.drawVerticalLine ((int) xOf (hz), p.getY(), p.getBottom());
        g.setColour (kTextMuted);
        g.setFont (juce::FontOptions (kFontSmall));
        for (int db : { -12, 0, 12 }) g.drawText ((db > 0 ? "+" : "") + juce::String (db), 2, (int) yOf (db) - 6, 26, 12, juce::Justification::centredRight);
        for (const auto& [hz, text] : std::initializer_list<std::pair<double, const char*>> { { 20, "20" }, { 100, "100" }, { 1000, "1 k" }, { 10000, "10 k" }, { 20000, "20 k" } })
            label (g, text, xOf (hz), p.getBottom() + 2, 32);
        // ce qu'on entendrait si l'égaliseur était actif : en pointillé gris quand il est OFF
        auto ghost = config();
        ghost.enabled = 1; ghost.filters_on = ghost.eq_on = 1; ghost.modules = MAPA_FX_ALL;
        juce::Path curve;
        for (int i = 0; i <= (int) p.getWidth(); ++i)
        {
            const double hz = FxResponse::normToHz (i / (double) p.getWidth());
            const float y = juce::jlimit (p.getY(), p.getBottom(), yOf (FxResponse::totalDb (ghost, hz)));
            if (i == 0) curve.startNewSubPath (p.getX(), y); else curve.lineTo (p.getX() + (float) i, y);
        }
        if (isOn)
        {
            juce::Path fill (curve);
            fill.lineTo (p.getRight(), yOf (0)); fill.lineTo (p.getX(), yOf (0)); fill.closeSubPath();
            g.setColour (kViolet.withAlpha (.12f)); g.fillPath (fill);
            g.setColour (kViolet); g.strokePath (curve, juce::PathStrokeType (2.0f));
        }
        else
        {
            const float dashes[] { 4, 4 };
            juce::Path dashed;
            juce::PathStrokeType (1.5f).createDashedStroke (dashed, curve, dashes, 2);
            g.setColour (kTextMuted); g.fillPath (dashed);
        }
    }
};

// --- écho : les répétitions sur une ligne de temps ------------------------------------------
class EchoGraph : public FxGraph
{
public:
    EchoGraph (FxGraphHost& h) : FxGraph (h, 1)
    {
        setTooltip ("Première répétition : glisser = temps (horizontal) et dosage (vertical) · deuxième : répétitions · "
                    "molette : répétitions · double-clic : défaut · clic droit : MIDI"_u8);
    }

protected:
    float xOf (float msv) const { const auto p = plot(); return p.getX() + juce::jlimit (0.0f, 1.0f, msv / 1000.0f) * p.getWidth(); }
    float level() const { return config().mix / .6f; }
    float yOf (float a) const { const auto p = plot(); return p.getBottom() - juce::jlimit (0.0f, 1.0f, a) * p.getHeight(); }
    int numHandles() const override { return 2; }
    Handle handle (int h) const override
    {
        const auto& c = config();
        if (h == 0) return { { xOf (c.delay_ms), yOf (level()) }, 0, {} };
        return { { xOf (juce::jmin (1000.0f, 2 * c.delay_ms)), yOf (level() * c.feedback) }, 2, {} };
    }
    void drag (int h, juce::Point<float> pt, mapa_fx_config_t& c) override
    {
        const auto p = plot();
        const float a = juce::jlimit (0.0f, 1.0f, (p.getBottom() - pt.y) / p.getHeight());
        if (h == 0)
        {
            c.delay_ms = (float) juce::jlimit (20, 1000, (int) std::round ((pt.x - p.getX()) / p.getWidth() * 1000));
            c.mix = std::round (a * 60) / 100;
            return;
        }
        const float fb = level() > .03f ? a / level() : a;
        c.feedback = std::round (juce::jlimit (0.0f, .85f, fb) * 100) / 100;
    }
    bool wheel (int, float steps, mapa_fx_config_t& c) override
    {
        c.feedback = juce::jlimit (0.0f, .85f, std::round ((c.feedback + steps * .01f) * 100) / 100);
        return true;
    }
    void reset (int h, mapa_fx_config_t& c) override
    {
        const auto d = mapa_fx_defaults();
        if (h == 0) { c.delay_ms = d.delay_ms; c.mix = d.mix; }
        else c.feedback = d.feedback;
    }
    std::vector<Control> controls (int h) const override
    {
        if (h == 0) return { { K::FxParameter, FxParameters::DelayTime, "Temps" }, { K::FxParameter, FxParameters::Mix, "Dosage" } };
        return { { K::FxParameter, FxParameters::Feedback, "Répétitions"_u8 } };
    }
    juce::String describe (int h) const override
    {
        const auto& c = config();
        if (h == 0) return "Temps "_u8 + ms (c.delay_ms) + " · dosage "_u8 + pct (c.mix);
        return "Répétitions "_u8 + pct (c.feedback);
    }
    void paintGraph (juce::Graphics& g, juce::Rectangle<float> p, bool isOn) override
    {
        const auto& c = config();
        g.setColour (kGrid);
        for (int t : { 250, 500, 750 }) g.drawVerticalLine ((int) xOf ((float) t), p.getY(), p.getBottom());
        g.drawHorizontalLine ((int) p.getBottom(), p.getX(), p.getRight());
        g.setColour (kTextMuted);
        g.setFont (juce::FontOptions (kFontSmall));
        for (const auto& [t, text] : std::initializer_list<std::pair<float, const char*>> { { 0, "0" }, { 250, "250 ms" }, { 500, "500" }, { 750, "750" }, { 1000, "1 s" } })
            label (g, text, juce::jlimit (p.getX() + 12, p.getRight() - 12, xOf (t)), p.getBottom() + 2);
        // son direct (gris), puis les répétitions dont la hauteur décroît selon « Répétitions »
        g.setColour (kTextMuted.withAlpha (.6f));
        g.fillRect (juce::Rectangle<float> (p.getX(), p.getY(), 3, p.getHeight()));
        const auto colour = isOn ? kViolet : kTextMuted;
        juce::Path envelope;
        float a = level();
        for (int k = 1; k <= 40 && (float) k * c.delay_ms <= 1000.0f; ++k)
        {
            const float x = xOf ((float) k * c.delay_ms), y = yOf (a);
            g.setColour (colour.withAlpha (isOn ? .85f : .5f));
            g.fillRect (juce::Rectangle<float> (x - 2, y, 4, p.getBottom() - y));
            if (k == 1) envelope.startNewSubPath (x, y); else envelope.lineTo (x, y);
            a *= c.feedback;
            if (a < .01f) break;
        }
        const float dashes[] { 3, 3 };
        juce::Path dashed;
        juce::PathStrokeType (1.0f).createDashedStroke (dashed, envelope, dashes, 2);
        g.setColour (colour.withAlpha (.6f));
        g.fillPath (dashed);
    }
};

// --- réverbération : enveloppe de décroissance (pré-délai, durée, aigus) -----------------------------
class ReverbGraph : public FxGraph
{
public:
    ReverbGraph (FxGraphHost& h) : FxGraph (h, 2)
    {
        setTooltip ("Début de la traîne : pré-délai (horizontal) et dosage (vertical) · fin : durée · losange : absorption des aigus · "
                    "molette : absorption · double-clic : défaut · clic droit : MIDI"_u8);
    }

protected:
    static constexpr float kMaxS = 8.4f; // échelle en racine : les traînes courtes restent lisibles
    float xOf (float s) const { const auto p = plot(); return p.getX() + std::sqrt (juce::jlimit (0.0f, 1.0f, s / kMaxS)) * p.getWidth(); }
    float sAt (float x) const { const auto p = plot(); const float u = juce::jlimit (0.0f, 1.0f, (x - p.getX()) / p.getWidth()); return u * u * kMaxS; }
    float yOf (float a) const { const auto p = plot(); return p.getBottom() - juce::jlimit (0.0f, 1.0f, a) * p.getHeight(); }
    float start() const { return config().reverb_predelay / 1000.0f; }
    float level() const { return config().reverb_mix / .6f; }
    float hfDecay() const { return config().reverb_decay * (1.0f - .75f * config().reverb_damping); } // aigus absorbés : traîne plus courte
    int numHandles() const override { return 3; }
    Handle handle (int h) const override
    {
        const auto p = plot();
        if (h == 0) return { { xOf (start()), yOf (level()) }, 0, {} };
        if (h == 1) return { { xOf (start() + config().reverb_decay), p.getBottom() }, 0, {} };
        return { { xOf (start() + hfDecay()), p.getBottom() - 16 }, 2, {} };
    }
    void drag (int h, juce::Point<float> pt, mapa_fx_config_t& c) override
    {
        const auto p = plot();
        if (h == 0)
        {
            c.reverb_predelay = (float) juce::jlimit (0, 100, (int) std::round (sAt (pt.x) * 1000));
            c.reverb_mix = std::round (juce::jlimit (0.0f, 1.0f, (p.getBottom() - pt.y) / p.getHeight()) * 60) / 100;
        }
        else if (h == 1)
            c.reverb_decay = juce::jlimit (.2f, 8.0f, std::round ((sAt (pt.x) - start()) * 100) / 100);
        else
        {
            const float ratio = (sAt (pt.x) - start()) / juce::jmax (.01f, c.reverb_decay);
            c.reverb_damping = std::round (juce::jlimit (0.0f, 1.0f, (1.0f - ratio) / .75f) * 100) / 100;
        }
    }
    bool wheel (int, float steps, mapa_fx_config_t& c) override
    {
        c.reverb_damping = juce::jlimit (0.0f, 1.0f, std::round ((c.reverb_damping + steps * .02f) * 100) / 100);
        return true;
    }
    void reset (int h, mapa_fx_config_t& c) override
    {
        const auto d = mapa_fx_defaults();
        if (h == 0) { c.reverb_predelay = d.reverb_predelay; c.reverb_mix = d.reverb_mix; }
        else if (h == 1) c.reverb_decay = d.reverb_decay;
        else c.reverb_damping = d.reverb_damping;
    }
    std::vector<Control> controls (int h) const override
    {
        if (h == 0) return { { K::FxParameter, FxParameters::ReverbMix, "Dosage" }, { K::FxParameter, FxParameters::Predelay, "Pré-délai"_u8 } };
        if (h == 1) return { { K::FxParameter, FxParameters::Decay, "Durée"_u8 } };
        return { { K::FxParameter, FxParameters::Damping, "Absorption des aigus" } };
    }
    juce::String describe (int h) const override
    {
        const auto& c = config();
        if (h == 0) return "Pré-délai "_u8 + ms (c.reverb_predelay) + " · dosage "_u8 + pct (c.reverb_mix);
        if (h == 1) return "Durée "_u8 + juce::String (c.reverb_decay, 1) + " s";
        return "Absorption des aigus "_u8 + pct (c.reverb_damping);
    }
    void paintGraph (juce::Graphics& g, juce::Rectangle<float> p, bool isOn) override
    {
        g.setColour (kGrid);
        for (float s : { .1f, .5f, 1.0f, 2.0f, 4.0f }) g.drawVerticalLine ((int) xOf (s), p.getY(), p.getBottom());
        g.drawHorizontalLine ((int) p.getBottom(), p.getX(), p.getRight());
        g.setColour (kTextMuted);
        g.setFont (juce::FontOptions (kFontSmall));
        for (const auto& [s, text] : std::initializer_list<std::pair<float, const char*>> { { .1f, "0,1" }, { .5f, "0,5" }, { 1, "1 s" }, { 2, "2" }, { 4, "4" }, { 8, "8 s" } })
            label (g, juce::String::fromUTF8 (text), juce::jmin (p.getRight() - 12, xOf (s)), p.getBottom() + 2);
        // traîne (graves) en violet, aigus en lime : la décroissance est linéaire en dB jusqu'à -60 dB
        auto tail = [&] (float duration) {
            juce::Path path;
            const float t0 = start(), a = level();
            path.startNewSubPath (xOf (t0), p.getBottom());
            for (int i = 0; i <= 48; ++i)
            {
                const float t = t0 + duration * (float) i / 48.0f;
                path.lineTo (xOf (t), yOf (a * (1.0f - (float) i / 48.0f)));
            }
            return path;
        };
        auto body = tail (config().reverb_decay);
        body.closeSubPath();
        const auto colour = isOn ? kViolet : kTextMuted;
        g.setColour (colour.withAlpha (isOn ? .25f : .12f));
        g.fillPath (body);
        g.setColour (colour.withAlpha (isOn ? 1.0f : .6f));
        g.strokePath (body, juce::PathStrokeType (1.5f));
        g.setColour ((isOn ? kHandle : kTextMuted).withAlpha (.7f));
        g.strokePath (tail (hfDecay()), juce::PathStrokeType (1.0f));
        g.setColour (kTextMuted);
        const float ax = xOf (start() + hfDecay()) + 10;
        if (ax + 34 < p.getRight()) g.drawText ("aigus", juce::Rectangle<float> (ax, p.getBottom() - 22, 34, 12), juce::Justification::centredLeft);
    }
};

// --- limiteur : courbe entrée → sortie, plafond déplaçable, réduction en direct -------------------
class LimiterGraph : public FxGraph
{
public:
    LimiterGraph (FxGraphHost& h) : FxGraph (h, 3)
    {
        setTooltip ("Glisser le coude : plafond · molette : relâchement · double-clic : défaut · "
                    "barre de droite : réduction en direct (trait = maximum sur 2 s) · clic droit : MIDI"_u8);
    }

protected:
    static constexpr float kLow = -24, kHigh = 6;
    juce::Rectangle<float> plot() const override { return getLocalBounds().toFloat().withTrimmedLeft (30).withTrimmedRight (40).withTrimmedTop (18).withTrimmedBottom (16); }
    juce::Rectangle<float> meter() const { const auto p = plot(); return { p.getRight() + 14, p.getY(), 12, p.getHeight() }; }
    float xOf (float db) const { const auto p = plot(); return p.getX() + (db - kLow) / (kHigh - kLow) * p.getWidth(); }
    float yOf (float db) const { const auto p = plot(); return p.getBottom() - (juce::jlimit (kLow, kHigh, db) - kLow) / (kHigh - kLow) * p.getHeight(); }
    float dbAt (float y) const { const auto p = plot(); return kLow + (p.getBottom() - y) / p.getHeight() * (kHigh - kLow); }
    int numHandles() const override { return 1; }
    Handle handle (int) const override { const float c = config().ceiling_db; return { { xOf (c), yOf (c) }, 0, {} }; }
    void drag (int, juce::Point<float> pt, mapa_fx_config_t& c) override { c.ceiling_db = juce::jlimit (-18.0f, -.3f, std::round (dbAt (pt.y) * 10) / 10); }
    bool wheel (int, float steps, mapa_fx_config_t& c) override
    {
        c.release_ms = juce::jlimit (20.0f, 1000.0f, std::round (c.release_ms * std::pow (1.08f, steps)));
        return true;
    }
    void reset (int, mapa_fx_config_t& c) override { const auto d = mapa_fx_defaults(); c.ceiling_db = d.ceiling_db; c.release_ms = d.release_ms; }
    std::vector<Control> controls (int) const override
    {
        return { { K::FxParameter, FxParameters::Ceiling, "Plafond" }, { K::FxParameter, FxParameters::Release, "Relâchement"_u8 } };
    }
    juce::String describe (int) const override
    {
        return "Plafond "_u8 + juce::String (config().ceiling_db, 1) + " dBFS · relâchement "_u8 + ms (config().release_ms);
    }
    void paintGraph (juce::Graphics& g, juce::Rectangle<float> p, bool isOn) override
    {
        const float ceil = config().ceiling_db;
        g.setColour (kGrid);
        for (float db : { -18.0f, -12.0f, -6.0f, 0.0f })
        {
            g.drawHorizontalLine ((int) yOf (db), p.getX(), p.getRight());
            g.drawVerticalLine ((int) xOf (db), p.getY(), p.getBottom());
        }
        g.setColour (kTextMuted);
        g.setFont (juce::FontOptions (kFontSmall));
        for (float db : { -18.0f, -6.0f, 0.0f }) g.drawText (juce::String ((int) db), 0, (int) yOf (db) - 6, 26, 12, juce::Justification::centredRight);
        label (g, "entrée"_u8, p.getCentreX(), p.getBottom() + 2, 60);
        // sans limiteur (pointillé), puis la courbe réelle : identité jusqu'au plafond, plat au-delà
        const float dashes[] { 3, 3 };
        juce::Path unity, dashed, curve;
        unity.startNewSubPath (xOf (kLow), yOf (kLow)); unity.lineTo (xOf (kHigh), yOf (kHigh));
        juce::PathStrokeType (1.0f).createDashedStroke (dashed, unity, dashes, 2);
        g.setColour (kTextMuted.withAlpha (.5f)); g.fillPath (dashed);
        curve.startNewSubPath (xOf (kLow), yOf (kLow)); curve.lineTo (xOf (ceil), yOf (ceil)); curve.lineTo (xOf (kHigh), yOf (ceil));
        g.setColour (isOn ? kViolet : kTextMuted); g.strokePath (curve, juce::PathStrokeType (2.0f));
        // réduction en direct : ambre → rouge, 12 dB pour toute la hauteur
        const auto m = meter();
        g.setColour (kBg); g.fillRoundedRectangle (m, 2);
        const auto st = host.graphStatus();
        const bool live = st.kind == FxStatus::Confirmed && st.limiterActive;
        const float scale = 12.0f, red = live ? st.reductionDb : 0.0f, peak = live ? host.graphReductionPeak() : 0.0f;
        if (red > .05f)
        {
            g.setColour (kAmber.interpolatedWith (kRed, juce::jlimit (0.0f, 1.0f, red / scale)));
            g.fillRoundedRectangle (m.withHeight (m.getHeight() * juce::jlimit (0.0f, 1.0f, red / scale)), 2);
        }
        if (peak > .05f)
        {
            g.setColour (kHandleHot);
            g.fillRect (m.getX() - 1, m.getY() + m.getHeight() * juce::jlimit (0.0f, 1.0f, peak / scale) - 1, m.getWidth() + 2, 2.0f);
        }
        g.setColour (kTextMuted);
        g.drawText (live ? juce::String (-red, 1) : juce::String ("—"_u8), juce::Rectangle<float> (40, 12).withCentre ({ m.getCentreX(), p.getBottom() + 8 }), juce::Justification::centred);
    }
};
} // namespace

std::unique_ptr<FxGraph> FxGraph::create (FxGraphHost& host, int column)
{
    switch (column)
    {
        case 0: return std::make_unique<EqGraph> (host);
        case 1: return std::make_unique<EchoGraph> (host);
        case 2: return std::make_unique<ReverbGraph> (host);
        default: return std::make_unique<LimiterGraph> (host);
    }
}
