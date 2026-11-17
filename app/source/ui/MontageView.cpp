#include "ui/MontageView.h"

#include "core/Text.h"
#include "ui/EmptyState.h"
#include "ui/MapaTheme.h"
#include "ui/MapaDialog.h"

using namespace MapaTheme;

namespace
{
constexpr int kHeaderW = 190, kRulerH = 30, kGroupH = 26, kTrackH = 48, kEdge = 6;

juce::String timeText (juce::int64 us, bool tenths = true)
{
    const double t = (double) us * 1e-6;
    const int m = (int) (t / 60.0);
    return tenths ? juce::String::formatted ("%d:%04.1f", m, t - 60.0 * m).replaceCharacter ('.', ',')
                  : juce::String::formatted ("%d:%02d", m, (int) (t - 60.0 * m));
}

const FileSyncService::LibraryItem* libItem (const std::vector<FileSyncService::LibraryItem>& lib, const juce::String& name)
{
    for (const auto& i : lib)
        if (i.name == name) return &i;
    return nullptr;
}
} // namespace

// =============================================================================
// Inspecteur du clip sélectionné
// =============================================================================
class MontageView::Inspector : public juce::Component
{
public:
    Inspector (AppContext& c, Montage& m) : ctx (c), montage (m)
    {
        auto setup = [this] (juce::Slider& s, const juce::String& name, double lo, double hi, double step, const juce::String& suffix,
                             std::function<void (MontageClip&, double)> apply) {
            s.setSliderStyle (juce::Slider::LinearBar);
            s.setRange (lo, hi, step);
            const int decimals = step < 0.05 ? 2 : step < 1 ? 1 : 0;
            s.textFromValueFunction = [name, suffix, decimals] (double v) { return name + " : " + juce::String (v, decimals).replaceCharacter ('.', ',') + suffix; };
            s.valueFromTextFunction = [] (const juce::String& t) { return t.fromLastOccurrenceOf (":", false, false).replaceCharacter (',', '.').getDoubleValue(); };
            auto commit = [this, &s, apply, name] {
                if (loading || id == 0) return;
                const auto v = s.getValue();
                const auto clip = id;
                if (! montage.edit (name, [clip, apply, v] (Montage::State& st) { if (auto* x = Montage::findClip (st, clip)) apply (*x, v); }))
                {
                    if (onRefused) onRefused (montage.lastRefusal());
                    show (id);
                }
            };
            s.onDragEnd = commit;
            s.onValueChange = [this, &s, commit] { if (! s.isMouseButtonDown() && ! loading) commit(); };
            addAndMakeVisible (s);
        };
        setup (gain, "Gain", -40.0, 12.0, 0.1, " dB", [] (MontageClip& c, double v) { c.gainDb = (float) v; });
        setup (speed, "Vitesse", 0.25, 2.0, 0.01, "", [] (MontageClip& c, double v) { c.speed = (float) v; });
        speed.setSkewFactorFromMidPoint (1.0);
        setup (fadeIn, "Fondu d'entrée"_u8, 0, 30000, 10, " ms", [] (MontageClip& c, double v) { c.fadeInMs = (int) v; });
        setup (fadeOut, "Fondu de sortie", 0, 30000, 10, " ms", [] (MontageClip& c, double v) { c.fadeOutMs = (int) v; });
        for (auto* s : { &fadeIn, &fadeOut }) s->setSkewFactorFromMidPoint (2000.0);
        for (auto* box : { &curveIn, &curveOut })
        {
            box->addItem ("Linéaire"_u8, 1);
            box->addItem ("Égale puissance"_u8, 2);
            box->addItem ("En S", 3);
            addAndMakeVisible (*box);
        }
        curveIn.onChange = [this] { curve (true); };
        curveOut.onChange = [this] { curve (false); };
    }

    std::function<void (const juce::String&)> onRefused;

    void show (uint32_t clip)
    {
        id = clip;
        loading = true;
        auto s = montage.state();
        const auto* c = Montage::findClip (s, clip);
        for (auto* comp : std::initializer_list<juce::Component*> { &gain, &speed, &fadeIn, &fadeOut, &curveIn, &curveOut })
            comp->setVisible (c != nullptr);
        if (c != nullptr)
        {
            gain.setValue (c->gainDb, juce::dontSendNotification);
            speed.setValue (c->speed, juce::dontSendNotification);
            fadeIn.setValue (c->fadeInMs, juce::dontSendNotification);
            fadeOut.setValue (c->fadeOutMs, juce::dontSendNotification);
            for (auto* sl : { &gain, &speed, &fadeIn, &fadeOut }) sl->updateText();
            curveIn.setSelectedId (c->curveIn + 1, juce::dontSendNotification);
            curveOut.setSelectedId (c->curveOut + 1, juce::dontSendNotification);
            label = c->file + "  ·  début "_u8 + timeText (c->startUs) + "  ·  durée "_u8 + timeText (c->durationUs())
                    + "  ·  entrée "_u8 + timeText ((juce::int64) ((double) c->in / 48.0 * 1000.0));
        }
        else
            label = "Aucun clip sélectionné. Glissez un fichier sur une piste, ou clic droit sur une piste."_u8;
        setEnabled (! ctx.showMode);
        loading = false;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (kPanel);
        g.setColour (kBorder);
        g.drawHorizontalLine (0, 0, (float) getWidth());
        g.setColour (kText);
        g.setFont (juce::FontOptions (kFontSmall));
        g.drawText (label, getLocalBounds().reduced (kPad, 0).removeFromTop (22), juce::Justification::centredLeft, true);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (kPad, 4).withTrimmedTop (20);
        const int w = (r.getWidth() - 5 * kGap) / 6;
        for (auto* comp : std::initializer_list<juce::Component*> { &gain, &speed, &fadeIn, &curveIn, &fadeOut, &curveOut })
        {
            comp->setBounds (r.removeFromLeft (w).withHeight (kControlH));
            r.removeFromLeft (kGap);
        }
    }

private:
    void curve (bool in)
    {
        if (loading || id == 0) return;
        const int v = (in ? curveIn : curveOut).getSelectedId() - 1;
        const auto clip = id;
        montage.edit ("Courbe de fondu", [clip, in, v] (Montage::State& s) {
            if (auto* x = Montage::findClip (s, clip)) (in ? x->curveIn : x->curveOut) = v;
        });
    }

    AppContext& ctx;
    Montage& montage;
    uint32_t id = 0;
    bool loading = false;
    juce::String label;
    juce::Slider gain, speed, fadeIn, fadeOut;
    juce::ComboBox curveIn, curveOut;
};

// =============================================================================
// Timeline
// =============================================================================
class MontageView::Timeline : public juce::Component
{
public:
    Timeline (AppContext& c, Montage& m, MontageView& o) : ctx (c), montage (m), owner (o), thumbs (64)
    {
        formats.registerBasicFormats();
        setWantsKeyboardFocus (true);
    }

    // --- vue
    double pxPerSec = 24.0;
    juce::int64 viewStartUs = 0;
    int scrollY = 0;
    double gridSec = 1.0; // 0 = sans grille
    bool snap = true;
    uint32_t selected = 0;

    struct Row { bool group; juce::String role; int track; int y, h; };
    std::vector<Row> rows;
    std::map<juce::String, juce::StringArray> missing; // fichiers requis absents de la SD, par oiseau

    float xOf (juce::int64 us) const { return (float) kHeaderW + (float) ((double) (us - viewStartUs) * pxPerSec * 1e-6); }
    juce::int64 usOf (float x) const { return viewStartUs + (juce::int64) ((double) (x - kHeaderW) / pxPerSec * 1e6); }

    Montage::State shown() const { return dragging ? work : montage.state(); }

    void layout()
    {
        const auto s = shown();
        rows.clear();
        juce::StringArray roles;
        for (const auto& n : ctx.nodes.snapshot()) roles.add (n.mac);
        for (const auto& t : s.tracks) roles.addIfNotAlreadyThere (t.role);
        int y = kRulerH - scrollY;
        for (const auto& role : roles)
        {
            rows.push_back ({ true, role, -1, y, kGroupH });
            y += kGroupH;
            for (int t = 0; t < (int) s.tracks.size(); ++t)
                if (s.tracks[(size_t) t].role == role)
                {
                    rows.push_back ({ false, role, t, y, kTrackH });
                    y += kTrackH;
                }
        }
        contentH = y + scrollY - kRulerH;
    }

    const Row* rowAt (int y) const
    {
        for (const auto& r : rows)
            if (y >= r.y && y < r.y + r.h) return &r;
        return nullptr;
    }

    juce::Rectangle<float> clipRect (const MontageClip& c, const Row& r) const
    {
        return juce::Rectangle<float>::leftTopRightBottom (xOf (c.startUs), (float) r.y + 3, xOf (c.endUs()), (float) (r.y + r.h - 3));
    }

    NodeInfo nodeFor (const juce::String& role) const
    {
        for (const auto& n : ctx.nodes.snapshot())
            if (n.mac == role) return n;
        NodeInfo n;
        n.mac = role;
        n.name = role;
        n.colour = kTextMuted;
        return n;
    }

    juce::AudioThumbnail* thumb (const juce::String& file)
    {
        auto it = thumbCache.find (file);
        if (it != thumbCache.end()) return it->second.get();
        const auto lib = ctx.files.library();
        const auto* item = libItem (lib, file);
        if (item == nullptr || ! item->file.existsAsFile()) return nullptr;
        auto t = std::make_unique<juce::AudioThumbnail> (256, formats, thumbs);
        t->setSource (new juce::FileInputSource (item->file));
        auto* raw = t.get();
        thumbCache[file] = std::move (t);
        return raw;
    }

    // --- dessin
    void paint (juce::Graphics& g) override
    {
        layout();
        const auto s = shown();
        g.fillAll (kBg);
        const int w = getWidth();
        const double now = juce::Time::getMillisecondCounterHiRes();

        // grille verticale
        const double step = tickStep();
        g.setColour (kGrid);
        for (double t = std::floor ((double) viewStartUs * 1e-6 / step) * step; xOf ((juce::int64) (t * 1e6)) < w; t += step)
            if (t >= 0) g.drawVerticalLine ((int) xOf ((juce::int64) (t * 1e6)), (float) kRulerH, (float) getHeight());

        // boucle de répétition
        if (ctx.loop.endUs > ctx.loop.startUs)
        {
            g.setColour (kCyan.withAlpha (ctx.loop.on ? .10f : .04f));
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xOf (ctx.loop.startUs), (float) kRulerH, xOf (ctx.loop.endUs), (float) getHeight()));
        }

        // lignes
        for (const auto& r : rows)
        {
            if (r.y + r.h < kRulerH || r.y > getHeight()) continue;
            const auto n = nodeFor (r.role);
            if (r.group)
            {
                g.setColour (kPanel.brighter (0.05f));
                g.fillRect (0, r.y, w, r.h);
                continue;
            }
            g.setColour (kBorder.withAlpha (.5f));
            g.drawHorizontalLine (r.y + r.h - 1, (float) kHeaderW, (float) w);
            const auto& track = s.tracks[(size_t) r.track];
            const auto miss = missing.count (r.role) ? missing[r.role] : juce::StringArray();
            for (const auto& c : track.clips)
                paintClip (g, c, r, n.colour, track.mute || c.mute, miss.contains (c.file));
        }

        // points d'arrêt : ligne pointillée sur toutes les pistes
        for (const auto& h : s.holds)
        {
            const float x = xOf (h.us);
            if (x < kHeaderW || x > w) continue;
            g.setColour (kRed);
            const float dash[] = { 5.0f, 4.0f };
            g.drawDashedLine (juce::Line<float> (x, (float) kRulerH, x, (float) getHeight()), dash, 2, 1.5f);
        }

        // en-têtes (colonne de gauche, fixes)
        g.setColour (kPanel);
        g.fillRect (0, kRulerH, kHeaderW, getHeight() - kRulerH);
        for (const auto& r : rows)
        {
            if (r.y + r.h < kRulerH || r.y > getHeight()) continue;
            const auto n = nodeFor (r.role);
            if (r.group)
            {
                g.setColour (kPanel.brighter (0.12f));
                g.fillRect (0, r.y, kHeaderW, r.h);
                g.setColour (n.colour);
                g.fillEllipse (8.0f, (float) r.y + 9, 9, 9);
                g.setColour (n.isOnline (now, ctx.nodes.timeoutMs()) ? kText : kTextMuted);
                g.setFont (juce::FontOptions (kFontLabel, juce::Font::bold));
                g.drawText (n.displayName(), 24, r.y, kHeaderW - 112, r.h, juce::Justification::centredLeft, true);
                const auto comp = montage.compiledFor (r.role);
                g.setFont (monoFont (10.0f));
                g.setColour (comp.peak >= Montage::kVoices ? kAmber : kHint);
                g.drawText ("pic " + juce::String (comp.peak) + "/" + juce::String (Montage::kVoices), kHeaderW - 104, r.y, 46, r.h,
                            juce::Justification::centredRight);
                g.setColour (kHandle);
                g.setFont (juce::FontOptions (kFontSmall, juce::Font::bold));
                g.drawText ("+ piste", kHeaderW - 54, r.y, 50, r.h, juce::Justification::centredRight);
            }
            else
            {
                const auto& t = s.tracks[(size_t) r.track];
                g.setColour (kBorder);
                g.drawHorizontalLine (r.y + r.h - 1, 0, (float) kHeaderW);
                g.setColour (t.mute ? kTextMuted : kText);
                g.setFont (juce::FontOptions (kFontSmall));
                g.drawText (t.name, 28, r.y, kHeaderW - 64, r.h, juce::Justification::centredLeft, true);
                auto m = juce::Rectangle<int> (kHeaderW - 30, r.y + (r.h - 18) / 2, 22, 18);
                g.setColour (t.mute ? kAmber : kSurface);
                g.fillRoundedRectangle (m.toFloat(), 3.0f);
                g.setColour (t.mute ? juce::Colours::black : kTextMuted);
                g.setFont (juce::FontOptions (kFontSmall, juce::Font::bold));
                g.drawText ("M", m, juce::Justification::centred);
            }
        }
        g.setColour (kBorder);
        g.drawVerticalLine (kHeaderW - 1, (float) kRulerH, (float) getHeight());

        paintRuler (g, s);

        // tête de lecture
        const float px = xOf (ctx.nodes.piecePositionUs());
        if (px >= kHeaderW && px <= w)
        {
            g.setColour (juce::Colours::white);
            g.fillRect (px - 0.5f, 0.0f, 2.0f, (float) getHeight());
        }
        if (rows.empty() || (rows.size() == ctx.nodes.snapshot().size() && s.tracks.empty()))
            EmptyState::draw (g, getLocalBounds().withTrimmedLeft (kHeaderW).withTrimmedTop (kRulerH + (int) rows.size() * kGroupH),
                              "Montage vide"_u8,
                              "« + piste » à côté d’un oiseau, puis glissez des fichiers audio sur la piste, ou clic droit sur la piste."_u8);
    }

    void paintClip (juce::Graphics& g, const MontageClip& c, const Row& r, juce::Colour colour, bool muted, bool absent)
    {
        auto rect = clipRect (c, r);
        if (rect.getRight() < kHeaderW || rect.getX() > getWidth()) return;
        g.saveState();
        g.reduceClipRegion (juce::Rectangle<int> (kHeaderW, r.y, getWidth() - kHeaderW, r.h));
        g.setColour ((muted ? kTextMuted : colour).withAlpha (.55f));
        g.fillRoundedRectangle (rect, 3.0f);
        if (auto* t = thumb (c.file); t != nullptr && t->getTotalLength() > 0)
        {
            g.setColour (juce::Colours::black.withAlpha (.45f));
            const double a = (double) c.in / 48000.0, b = (double) (c.in + c.len) / 48000.0;
            t->drawChannels (g, rect.reduced (1, 12).toNearestInt(), a, b, juce::Decibels::decibelsToGain (c.gainDb) * 1.0f);
        }
        // fondus
        const float fi = (float) (c.fadeInMs * 1e-3 * pxPerSec), fo = (float) (c.fadeOutMs * 1e-3 * pxPerSec);
        g.setColour (juce::Colours::black.withAlpha (.35f));
        juce::Path p;
        if (fi > 0) { p.addTriangle (rect.getX(), rect.getY(), rect.getX() + fi, rect.getY(), rect.getX(), rect.getBottom()); }
        if (fo > 0) { p.addTriangle (rect.getRight() - fo, rect.getY(), rect.getRight(), rect.getY(), rect.getRight(), rect.getBottom()); }
        g.fillPath (p);
        g.setColour (juce::Colours::white.withAlpha (.85f));
        if (fi > 0) g.drawLine (rect.getX(), rect.getBottom(), rect.getX() + fi, rect.getY(), 1.2f);
        if (fo > 0) g.drawLine (rect.getRight() - fo, rect.getY(), rect.getRight(), rect.getBottom(), 1.2f);
        g.fillRect (juce::Rectangle<float> (rect.getX() + fi - 3, rect.getY(), 6, 6));
        g.fillRect (juce::Rectangle<float> (rect.getRight() - fo - 3, rect.getY(), 6, 6));
        // absent de la SD : hachures
        if (absent)
        {
            g.saveState();
            g.reduceClipRegion (rect.toNearestInt());
            g.setColour (juce::Colours::black.withAlpha (.45f));
            for (float x = rect.getX() - rect.getHeight(); x < rect.getRight(); x += 10)
                g.drawLine (x, rect.getBottom(), x + rect.getHeight(), rect.getY(), 2.0f);
            g.restoreState();
        }
        g.setColour (juce::Colours::black);
        g.setFont (juce::FontOptions (kFontSmall, juce::Font::bold));
        g.drawText (c.file + (absent ? " · absent de la SD"_u8 : juce::String()), rect.reduced (6, 2).withHeight (12).toNearestInt(),
                    juce::Justification::centredLeft, true);
        if (c.id == selected)
        {
            g.setColour (juce::Colours::white);
            g.drawRoundedRectangle (rect, 3.0f, 2.0f);
        }
        g.restoreState();
    }

    double tickStep() const
    {
        for (double s : { 0.1, 0.5, 1.0, 2.0, 5.0, 10.0, 30.0, 60.0, 120.0, 300.0 })
            if (s * pxPerSec >= 70.0) return s;
        return 600.0;
    }

    void paintRuler (juce::Graphics& g, const Montage::State& s)
    {
        g.setColour (kPanel);
        g.fillRect (0, 0, getWidth(), kRulerH);
        g.setColour (kBorder);
        g.drawHorizontalLine (kRulerH - 1, 0, (float) getWidth());
        const double step = tickStep();
        g.setFont (monoFont (10.0f));
        for (double t = std::floor ((double) viewStartUs * 1e-6 / step) * step; xOf ((juce::int64) (t * 1e6)) < getWidth(); t += step)
        {
            const float x = xOf ((juce::int64) (t * 1e6));
            if (t < 0 || x < kHeaderW) continue;
            g.setColour (kBorder);
            g.drawVerticalLine ((int) x, 18.0f, (float) kRulerH);
            g.setColour (kTextMuted);
            g.drawText (timeText ((juce::int64) (t * 1e6), step < 1.0), (int) x + 3, 2, 60, 14, juce::Justification::centredLeft);
        }
        if (ctx.loop.endUs > ctx.loop.startUs)
        {
            g.setColour (ctx.loop.on ? kCyan : kCyan.withAlpha (.35f));
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xOf (ctx.loop.startUs), (float) kRulerH - 5, xOf (ctx.loop.endUs), (float) kRulerH - 1));
        }
        auto flag = [&] (const MontageMark& m, juce::Colour col, const juce::String& prefix) {
            const float x = xOf (m.us);
            if (x < kHeaderW || x > getWidth()) return;
            const auto text = prefix + m.name;
            const int tw = (int) juce::GlyphArrangement::getStringWidth (juce::FontOptions (10.0f, juce::Font::bold), text) + 8;
            g.setColour (col);
            g.fillRect (juce::Rectangle<float> (x, 14.0f, (float) tw, 14.0f));
            g.setColour (col == kRed ? juce::Colours::white : juce::Colours::black);
            g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
            g.drawText (text, (int) x + 4, 14, tw, 14, juce::Justification::centredLeft);
        };
        for (const auto& m : s.markers) flag (m, kAmber, {});
        for (const auto& h : s.holds) flag (h, kRed, juce::String::fromUTF8 ("⏸ "));
        g.setColour (kPanel);
        g.fillRect (0, 0, kHeaderW, kRulerH);
        g.setColour (kHint);
        g.setFont (monoFont (kFontSmall));
        g.drawText ("OISEAUX · PISTES"_u8, 8, 0, kHeaderW - 8, kRulerH, juce::Justification::centredLeft);
    }

    // --- interaction
    enum class Drag { None, Move, TrimL, TrimR, FadeIn, FadeOut, Marker, Hold, Loop, Scroll };

    bool locked() const { return ctx.showMode; }

    juce::int64 snapUs (juce::int64 t, uint32_t ignoreClip) const
    {
        if (! snap) return juce::jmax<juce::int64> (0, t);
        const juce::int64 tol = (juce::int64) (8.0 / pxPerSec * 1e6);
        juce::int64 best = t, bestD = tol + 1;
        auto consider = [&] (juce::int64 c) { const auto d = std::llabs (c - t); if (d < bestD) { bestD = d; best = c; } };
        if (gridSec > 0) consider ((juce::int64) (std::round ((double) t * 1e-6 / gridSec) * gridSec * 1e6));
        const auto s = montage.state();
        for (const auto& m : s.markers) consider (m.us);
        for (const auto& h : s.holds) consider (h.us);
        for (const auto& tr : s.tracks)
            for (const auto& c : tr.clips)
                if (c.id != ignoreClip) { consider (c.startUs); consider (c.endUs()); }
        consider (ctx.nodes.piecePositionUs());
        return juce::jmax<juce::int64> (0, bestD <= tol ? best : t);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        grabKeyboardFocus();
        layout();
        downPos = e.getPosition();
        drag = Drag::None;
        dragging = false;
        const auto s = montage.state();
        if (e.y < kRulerH && e.x >= kHeaderW)
        {
            // règle : point d'arrêt / marqueur sous le pointeur, boucle (Maj), sinon déplacement de la lecture
            markIndex = markAt (s.holds, e.x);
            if (markIndex >= 0 && ! locked()) { drag = e.mods.isPopupMenu() ? Drag::None : Drag::Hold; if (e.mods.isPopupMenu()) rulerMenu (e); return; }
            markIndex = markAt (s.markers, e.x);
            if (markIndex >= 0 && ! locked()) { drag = e.mods.isPopupMenu() ? Drag::None : Drag::Marker; if (e.mods.isPopupMenu()) rulerMenu (e); return; }
            if (e.mods.isPopupMenu()) { rulerMenu (e); return; }
            if (e.mods.isShiftDown()) { drag = Drag::Loop; ctx.loop.startUs = ctx.loop.endUs = snapUs (usOf ((float) e.x), 0); return; }
            ctx.nodes.transportSeek (snapUs (usOf ((float) e.x), 0), ctx.nodes.suggestedStartDelayMs());
            return;
        }
        const auto* r = rowAt (e.y);
        if (r == nullptr) return;
        if (e.x < kHeaderW)
        {
            headerClick (*r, e);
            return;
        }
        if (r->group) return;
        const auto& track = s.tracks[(size_t) r->track];
        for (auto it = track.clips.rbegin(); it != track.clips.rend(); ++it)
        {
            const auto rect = clipRect (*it, *r);
            if (! rect.contains (e.position)) continue;
            selected = it->id;
            owner.inspector->show (selected);
            if (e.mods.isPopupMenu()) { clipMenu (*it, e); return; }
            if (locked()) return;
            orig = *it;
            origTrack = r->track;
            const float fi = rect.getX() + (float) (it->fadeInMs * 1e-3 * pxPerSec), fo = rect.getRight() - (float) (it->fadeOutMs * 1e-3 * pxPerSec);
            if (e.y < rect.getY() + 8 && std::abs (e.x - fi) < 7) drag = Drag::FadeIn;
            else if (e.y < rect.getY() + 8 && std::abs (e.x - fo) < 7) drag = Drag::FadeOut;
            else if (e.x < rect.getX() + kEdge) drag = Drag::TrimL;
            else if (e.x > rect.getRight() - kEdge) drag = Drag::TrimR;
            else drag = Drag::Move;
            repaint();
            return;
        }
        selected = 0;
        owner.inspector->show (0);
        if (e.mods.isPopupMenu()) trackMenu (*r, usOf ((float) e.x));
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (drag == Drag::None || e.getDistanceFromDragStart() < 3) return;
        const auto t = usOf ((float) e.x);
        if (drag == Drag::Loop) { ctx.loop.endUs = snapUs (t, 0); ctx.loop.on = true; owner.loopButton.setToggleState (true, juce::dontSendNotification); repaint(); return; }
        work = montage.state();
        dragging = true;
        if (drag == Drag::Marker || drag == Drag::Hold)
        {
            auto& marks = drag == Drag::Marker ? work.markers : work.holds;
            if (markIndex >= 0 && markIndex < (int) marks.size()) marks[(size_t) markIndex].us = snapUs (t, 0);
            repaint();
            return;
        }
        int ti = -1;
        auto* c = Montage::findClip (work, orig.id, &ti);
        if (c == nullptr) return;
        const auto dt = (juce::int64) ((double) (e.x - downPos.x) / pxPerSec * 1e6);
        const auto lib = ctx.files.library();
        const auto* item = libItem (lib, orig.file);
        const juce::int64 fileFrames = item ? item->frames : orig.in + orig.len;
        const double framesPerUs = 48000.0 * 1e-6 * orig.speed;
        switch (drag)
        {
            case Drag::Move:
            {
                c->startUs = snapUs (orig.startUs + dt, orig.id);
                if (const auto* r = rowAt (e.y); r != nullptr && ! r->group && r->track != ti)
                {
                    auto moved = *c;
                    auto& from = work.tracks[(size_t) ti].clips;
                    from.erase (std::remove_if (from.begin(), from.end(), [&] (const MontageClip& x) { return x.id == orig.id; }), from.end());
                    work.tracks[(size_t) r->track].clips.push_back (moved);
                }
                break;
            }
            case Drag::TrimL:
            {
                auto start = snapUs (orig.startUs + dt, orig.id);
                auto dFrames = (juce::int64) ((double) (start - orig.startUs) * framesPerUs);
                dFrames = juce::jlimit (-orig.in, orig.len - 2400, dFrames);
                c->in = orig.in + dFrames;
                c->len = orig.len - dFrames;
                c->startUs = orig.startUs + (juce::int64) ((double) dFrames / framesPerUs);
                break;
            }
            case Drag::TrimR:
            {
                const auto end = snapUs (orig.endUs() + dt, orig.id);
                c->len = juce::jlimit<juce::int64> (2400, fileFrames - orig.in, (juce::int64) ((double) (end - orig.startUs) * framesPerUs));
                break;
            }
            case Drag::FadeIn:
                c->fadeInMs = (int) juce::jlimit<juce::int64> (0, orig.durationUs() / 1000, (t - orig.startUs) / 1000);
                break;
            case Drag::FadeOut:
                c->fadeOutMs = (int) juce::jlimit<juce::int64> (0, orig.durationUs() / 1000, (orig.endUs() - t) / 1000);
                break;
            default: break;
        }
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (dragging)
        {
            const auto next = work;
            dragging = false;
            const char* what = drag == Drag::Move ? "Déplacer un clip" : drag == Drag::TrimL || drag == Drag::TrimR ? "Rogner un clip"
                             : drag == Drag::FadeIn || drag == Drag::FadeOut ? "Fondu" : "Déplacer un repère";
            if (! montage.edit (juce::String::fromUTF8 (what), [next] (Montage::State& s) { s = next; }))
                owner.setStatus (montage.lastRefusal(), true);
            owner.inspector->show (selected);
        }
        drag = Drag::None;
        repaint();
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (e.y < kRulerH && e.x >= kHeaderW && ! locked())
            addMark (false, snapUs (usOf ((float) e.x), 0));
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        if (e.mods.isCommandDown() || e.mods.isCtrlDown())
        {
            const auto anchor = usOf ((float) e.x);
            pxPerSec = juce::jlimit (0.5, 2000.0, pxPerSec * (w.deltaY > 0 ? 1.25 : 0.8));
            viewStartUs = juce::jmax<juce::int64> (0, anchor - (juce::int64) ((double) (e.x - kHeaderW) / pxPerSec * 1e6));
        }
        else
        {
            const double dx = w.deltaX != 0 ? w.deltaX : (e.mods.isShiftDown() ? w.deltaY : 0.0);
            if (dx != 0) viewStartUs = juce::jmax<juce::int64> (0, viewStartUs - (juce::int64) (dx * 400.0 / pxPerSec * 1e6));
            if (w.deltaX == 0 && ! e.mods.isShiftDown())
                scrollY = juce::jlimit (0, juce::jmax (0, contentH - (getHeight() - kRulerH)), scrollY - (int) (w.deltaY * 200.0));
        }
        repaint();
    }

    bool keyPressed (const juce::KeyPress& k) override
    {
        const auto mods = k.getModifiers();
        if (k == juce::KeyPress ('z', juce::ModifierKeys::commandModifier, 0)) { montage.undo().undo(); return true; }
        if (k == juce::KeyPress ('z', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0)) { montage.undo().redo(); return true; }
        if (k.getTextCharacter() == '+' || k.getTextCharacter() == '=') { zoom (1.25); return true; }
        if (k.getTextCharacter() == '-') { zoom (0.8); return true; }
        if (locked()) return false;
        if ((k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey) && selected != 0)
        {
            const auto id = selected;
            montage.edit ("Supprimer un clip", [id] (Montage::State& s) {
                for (auto& t : s.tracks) t.clips.erase (std::remove_if (t.clips.begin(), t.clips.end(), [id] (auto& c) { return c.id == id; }), t.clips.end());
            });
            selected = 0;
            owner.inspector->show (0);
            return true;
        }
        if (! mods.isAnyModifierKeyDown() && (k.getTextCharacter() == 's' || k.getTextCharacter() == 'S') && selected != 0)
        {
            const auto id = selected;
            const auto at = ctx.nodes.piecePositionUs();
            montage.edit ("Découper"_u8, [id, at] (Montage::State& s) { Montage::split (s, id, at); });
            return true;
        }
        if (k == juce::KeyPress ('d', juce::ModifierKeys::commandModifier, 0) && selected != 0) { duplicate (selected); return true; }
        if (mods.isShiftDown() && (k.getKeyCode() == 'M' || k.getTextCharacter() == 'M')) { addMark (false, ctx.nodes.piecePositionUs()); return true; }
        if (mods.isShiftDown() && (k.getKeyCode() == 'H' || k.getTextCharacter() == 'H')) { addMark (true, ctx.nodes.piecePositionUs()); return true; }
        return false;
    }

    void zoom (double f)
    {
        const auto centre = usOf ((float) (kHeaderW + (getWidth() - kHeaderW) / 2));
        pxPerSec = juce::jlimit (0.5, 2000.0, pxPerSec * f);
        viewStartUs = juce::jmax<juce::int64> (0, centre - (juce::int64) ((double) (getWidth() - kHeaderW) / 2.0 / pxPerSec * 1e6));
        repaint();
    }

    void addMark (bool hold, juce::int64 at)
    {
        montage.edit (hold ? "Point d'arrêt"_u8 : "Marqueur", [hold, at] (Montage::State& s) {
            auto& marks = hold ? s.holds : s.markers;
            marks.push_back ({ at, hold ? "attente"_u8 + juce::String ((int) marks.size() + 1) : juce::String::charToString ((juce::juce_wchar) ('A' + (int) marks.size() % 26)) });
            std::sort (marks.begin(), marks.end(), [] (const MontageMark& a, const MontageMark& b) { return a.us < b.us; });
        });
    }

    void duplicate (uint32_t id)
    {
        if (! montage.edit ("Dupliquer", [id] (Montage::State& s) {
                int t = -1;
                if (auto* c = Montage::findClip (s, id, &t))
                {
                    auto copy = *c;
                    copy.id = s.nextId++;
                    copy.startUs = c->endUs();
                    s.tracks[(size_t) t].clips.push_back (copy);
                }
            }))
            owner.setStatus (montage.lastRefusal(), true);
    }

    void addClip (int track, juce::int64 at, const juce::String& file)
    {
        const auto lib = ctx.files.library();
        const auto* item = libItem (lib, file);
        if (item == nullptr) return;
        const auto frames = item->frames;
        if (! montage.edit ("Ajouter un clip", [track, at, file, frames] (Montage::State& s) {
                MontageClip c;
                c.id = s.nextId++;
                c.file = file;
                c.startUs = at;
                c.len = frames;
                if (track >= 0 && track < (int) s.tracks.size()) s.tracks[(size_t) track].clips.push_back (c);
            }))
            owner.setStatus (montage.lastRefusal(), true);
    }

    void addTrack (const juce::String& role)
    {
        montage.edit ("Ajouter une piste", [role] (Montage::State& s) {
            int count = 1;
            for (const auto& t : s.tracks) count += t.role == role ? 1 : 0;
            s.tracks.push_back ({ role, "Piste " + juce::String (count), false, {} });
        });
    }

    void headerClick (const Row& r, const juce::MouseEvent& e)
    {
        if (locked()) return;
        if (r.group)
        {
            if (e.x > kHeaderW - 54) addTrack (r.role);
            else ctx.selectedMac = r.role;
            return;
        }
        if (e.x > kHeaderW - 32)
        {
            const int t = r.track;
            montage.edit ("Muet", [t] (Montage::State& s) { s.tracks[(size_t) t].mute = ! s.tracks[(size_t) t].mute; });
            return;
        }
        if (e.mods.isPopupMenu() || e.getNumberOfClicks() > 1) trackHeaderMenu (r);
    }

    void trackHeaderMenu (const Row& r)
    {
        juce::PopupMenu m;
        m.addItem (1, "Renommer la piste…"_u8);
        m.addItem (2, "Supprimer la piste et ses clips"_u8);
        const int t = r.track;
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(), [this, t] (int id) {
            if (id == 1)
                MapaDialog::input (this, "Renommer la piste"_u8, {}, "Nom", montage.state().tracks[(size_t) t].name, "Renommer",
                                   [this, t] (const juce::String& n) {
                                       if (n.isNotEmpty())
                                           montage.edit ("Renommer une piste", [t, n] (Montage::State& s) { s.tracks[(size_t) t].name = n; });
                                   });
            if (id == 2) montage.edit ("Supprimer une piste", [t] (Montage::State& s) { s.tracks.erase (s.tracks.begin() + t); });
        });
    }

    void trackMenu (const Row& r, juce::int64 at)
    {
        if (locked()) return;
        juce::PopupMenu m, files;
        const auto lib = ctx.files.library();
        for (int i = 0; i < (int) lib.size(); ++i)
            files.addItem (100 + i, lib[(size_t) i].name + "  ·  " + lib[(size_t) i].format, lib[(size_t) i].valid);
        m.addSubMenu ("Ajouter un fichier à "_u8 + timeText (at), files, ! lib.empty());
        m.addItem (1, "Ajouter une piste à cet oiseau"_u8);
        m.addItem (2, "Marqueur ici"_u8);
        m.addItem (3, "Point d'arrêt ici"_u8);
        const int track = r.track;
        const auto role = r.role;
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(), [this, lib, track, role, at] (int id) {
            if (id >= 100 && id < 100 + (int) lib.size()) addClip (track, snapUs (at, 0), lib[(size_t) (id - 100)].name);
            if (id == 1) addTrack (role);
            if (id == 2) addMark (false, snapUs (at, 0));
            if (id == 3) addMark (true, snapUs (at, 0));
        });
    }

    void clipMenu (const MontageClip& c, const juce::MouseEvent& e)
    {
        juce::PopupMenu m;
        m.addItem (1, "Découper ici"_u8, ! locked());
        m.addItem (2, "Dupliquer · ⌘D"_u8, ! locked());
        m.addItem (3, c.mute ? "Réactiver"_u8 : "Rendre muet"_u8, ! locked());
        m.addItem (4, "Supprimer · Suppr"_u8, ! locked());
        const auto at = usOf ((float) e.x);
        const auto id = c.id;
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(), [this, id, at] (int r) {
            if (r == 1) montage.edit ("Découper"_u8, [id, at] (Montage::State& s) { Montage::split (s, id, at); });
            if (r == 2) duplicate (id);
            if (r == 3) montage.edit ("Muet", [id] (Montage::State& s) { if (auto* x = Montage::findClip (s, id)) x->mute = ! x->mute; });
            if (r == 4) montage.edit ("Supprimer un clip", [id] (Montage::State& s) {
                for (auto& t : s.tracks) t.clips.erase (std::remove_if (t.clips.begin(), t.clips.end(), [id] (auto& x) { return x.id == id; }), t.clips.end());
            });
        });
    }

    void rulerMenu (const juce::MouseEvent& e)
    {
        const auto s = montage.state();
        const int hold = markAt (s.holds, e.x), mark = markAt (s.markers, e.x);
        const auto at = snapUs (usOf ((float) e.x), 0);
        juce::PopupMenu m;
        m.addItem (1, "Lire depuis ici"_u8);
        m.addItem (2, "Marqueur ici"_u8, ! locked());
        m.addItem (3, "Point d'arrêt ici"_u8, ! locked());
        m.addItem (4, "Supprimer ce repère"_u8, ! locked() && (hold >= 0 || mark >= 0));
        m.addItem (5, "Boucle : effacer"_u8, ctx.loop.endUs > ctx.loop.startUs);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(), [this, at, hold, mark] (int r) {
            if (r == 1) { ctx.nodes.transportSeek (at, ctx.nodes.suggestedStartDelayMs()); ctx.nodes.transportPlay (ctx.nodes.suggestedStartDelayMs()); }
            if (r == 2) addMark (false, at);
            if (r == 3) addMark (true, at);
            if (r == 4) montage.edit ("Supprimer un repère"_u8, [hold, mark] (Montage::State& s) {
                if (hold >= 0) s.holds.erase (s.holds.begin() + hold);
                else if (mark >= 0) s.markers.erase (s.markers.begin() + mark);
            });
            if (r == 5) { ctx.loop = {}; owner.loopButton.setToggleState (false, juce::dontSendNotification); }
            repaint();
        });
    }

    int markAt (const std::vector<MontageMark>& marks, int x) const
    {
        for (int i = 0; i < (int) marks.size(); ++i)
        {
            const float mx = xOf (marks[(size_t) i].us);
            if (x >= mx - 3 && x <= mx + 60) return i;
        }
        return -1;
    }

    int contentH = 0;

private:
    AppContext& ctx;
    Montage& montage;
    MontageView& owner;
    juce::AudioFormatManager formats;
    juce::AudioThumbnailCache thumbs;
    std::map<juce::String, std::unique_ptr<juce::AudioThumbnail>> thumbCache;
    Drag drag = Drag::None;
    bool dragging = false;
    Montage::State work;
    MontageClip orig;
    int origTrack = -1, markIndex = -1;
    juce::Point<int> downPos;

};

// =============================================================================
MontageView::MontageView (AppContext& c, Montage& m) : ctx (c), montage (m)
{
    timeline = std::make_unique<Timeline> (ctx, montage, *this);
    inspector = std::make_unique<Inspector> (ctx, montage);
    inspector->onRefused = [this] (const juce::String& why) { setStatus (why, true); };
    addAndMakeVisible (*timeline);
    addAndMakeVisible (*inspector);
    const char* grids[] = { "Sans grille", "Grille 0,1 s", "Grille 0,5 s", "Grille 1 s", "Grille 5 s" };
    for (int k = 0; k < 5; ++k) gridBox.addItem (juce::String::fromUTF8 (grids[k]), k + 1);
    gridBox.setSelectedId (4, juce::dontSendNotification);
    gridBox.onChange = [this] {
        const double v[] = { 0.0, 0.1, 0.5, 1.0, 5.0 };
        timeline->gridSec = v[juce::jlimit (0, 4, gridBox.getSelectedId() - 1)];
    };
    snapButton.setToggleState (true, juce::dontSendNotification);
    snapButton.onClick = [this] { timeline->snap = snapButton.getToggleState(); };
    loopButton.setTooltip ("Boucle de répétition : Maj + glisser sur la règle pour la tracer ; en lecture, la fin relance le début"_u8);
    loopButton.onClick = [this] { ctx.loop.on = loopButton.getToggleState(); timeline->repaint(); };
    zoomOut.onClick = [this] { timeline->zoom (0.8); };
    zoomIn.onClick = [this] { timeline->zoom (1.25); };
    addTrack.setTooltip ("Ajoute une piste à l’oiseau sélectionné"_u8);
    addTrack.onClick = [this] {
        if (ctx.selectedMac.isEmpty()) { setStatus ("Sélectionnez d’abord un oiseau (clic sur son nom)"_u8); return; }
        if (! ctx.showMode) timeline->addTrack (ctx.selectedMac);
    };
    markerButton.onClick = [this] { if (! ctx.showMode) timeline->addMark (false, ctx.nodes.piecePositionUs()); };
    holdButton.setTooltip ("La pièce se fige à cet instant sur tous les oiseaux ; GO (▶) la relance"_u8);
    holdButton.onClick = [this] { if (! ctx.showMode) timeline->addMark (true, ctx.nodes.piecePositionUs()); };
    undoButton.onClick = [this] { montage.undo().undo(); };
    redoButton.onClick = [this] { montage.undo().redo(); };
    headphonesBox.addItem ("Casque : coupé"_u8, 1);
    headphonesBox.addItem ("Casque : tous les oiseaux"_u8, 2);
    headphonesBox.addItem ("Casque : oiseau sélectionné"_u8, 3);
    headphonesBox.setSelectedId (ctx.previewMode + 1, juce::dontSendNotification);
    headphonesBox.setTooltip ("Pré-écoute du montage sur le Mac, avec le moteur des oiseaux ; suit le transport"_u8);
    headphonesBox.onChange = [this] {
        ctx.previewMode = headphonesBox.getSelectedId() - 1;
        if (ctx.previewMode > 0)
            if (const auto err = ctx.preview.open(); err.isNotEmpty())
            {
                setStatus ("Pré-écoute : sortie audio indisponible ("_u8 + err + ")", true);
                ctx.previewMode = 0;
                headphonesBox.setSelectedId (1, juce::dontSendNotification);
            }
    };
    for (auto* comp : std::initializer_list<juce::Component*> { &gridBox, &snapButton, &loopButton, &zoomOut, &zoomIn, &addTrack, &markerButton,
                                                                 &holdButton, &undoButton, &redoButton, &headphonesBox })
        addAndMakeVisible (comp);
    montage.addChangeListener (this);
    inspector->show (0);
    startTimerHz (20);
}

MontageView::~MontageView() { montage.removeChangeListener (this); }

void MontageView::setStatus (const juce::String& text, bool error)
{
    status = text;
    statusError = error;
    statusUntilMs = juce::Time::getMillisecondCounterHiRes() + 6000;
    if (error) ctx.nodes.log (text);
    repaint();
}

void MontageView::changeListenerCallback (juce::ChangeBroadcaster*)
{
    ctx.nodes.markDirty();
    ctx.docs.refreshNow();
    inspector->show (timeline->selected);
    timeline->repaint();
}

void MontageView::timerCallback()
{
    // fichiers absents de la SD (dernière liste connue)
    timeline->missing.clear();
    for (const auto& n : ctx.nodes.snapshot())
        timeline->missing[n.mac] = ctx.files.missingOn (n);
    undoButton.setEnabled (montage.undo().canUndo() && ! ctx.showMode);
    redoButton.setEnabled (montage.undo().canRedo() && ! ctx.showMode);
    for (auto* b : { &addTrack, &markerButton, &holdButton }) b->setEnabled (! ctx.showMode);
    // suit la tête de lecture pendant la lecture
    if (ctx.nodes.isPlaying())
    {
        const auto pos = ctx.nodes.piecePositionUs();
        const auto visible = (juce::int64) ((double) (timeline->getWidth() - kHeaderW) / timeline->pxPerSec * 1e6);
        if (pos > timeline->viewStartUs + visible * 9 / 10 || pos < timeline->viewStartUs)
            timeline->viewStartUs = juce::jmax<juce::int64> (0, pos - visible / 10);
    }
    if (statusUntilMs > 0 && juce::Time::getMillisecondCounterHiRes() > statusUntilMs) { status.clear(); statusUntilMs = 0; repaint(); }
    timeline->repaint();
}

void MontageView::paint (juce::Graphics& g)
{
    g.fillAll (kBg);
    if (status.isNotEmpty())
    {
        g.setColour (statusError ? kRed : kTextMuted);
        g.setFont (juce::FontOptions (kFontSmall, statusError ? juce::Font::bold : juce::Font::plain));
        auto bar = getLocalBounds().reduced (kPad, 0).removeFromTop (kControlH + 8);
        g.drawText (status, bar.withTrimmedLeft (bar.getWidth() / 2), juce::Justification::centredRight, true);
    }
}

void MontageView::resized()
{
    auto r = getLocalBounds();
    auto bar = r.removeFromTop (kControlH + 8).reduced (kPad, 4);
    auto place = [&bar] (juce::Component& c, int w) { c.setBounds (bar.removeFromLeft (w)); bar.removeFromLeft (kGap); };
    place (gridBox, 120);
    place (snapButton, 110);
    place (zoomOut, 30);
    place (zoomIn, 30);
    place (loopButton, 80);
    place (addTrack, 80);
    place (markerButton, 100);
    place (holdButton, 120);
    place (undoButton, 80);
    place (redoButton, 80);
    place (headphonesBox, 210);
    inspector->setBounds (r.removeFromBottom (58));
    timeline->setBounds (r);
}

bool MontageView::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& f : files)
        if (juce::File (f).hasFileExtension ("wav;aif;aiff;flac;mp3;m4a;ogg")) return true;
    return false;
}

void MontageView::filesDropped (const juce::StringArray& files, int x, int y)
{
    if (ctx.showMode) return;
    const auto p = timeline->getLocalPoint (this, juce::Point<int> (x, y));
    timeline->layout();
    const auto* row = timeline->rowAt (p.y);
    if (row == nullptr || row->group || p.x < kHeaderW)
    {
        setStatus ("Déposez les fichiers sur une piste (« + piste » à côté d’un oiseau)"_u8, true);
        return;
    }
    juce::Array<juce::File> list;
    for (const auto& f : files) list.add (juce::File (f));
    for (const auto& e : ctx.files.addFiles (list)) ctx.nodes.log (e);
    auto at = timeline->snapUs (timeline->usOf ((float) p.x), 0);
    const auto lib = ctx.files.library();
    for (const auto& f : list)
        for (const auto& item : lib)
            if (item.sourceFile == f || item.file == f)
            {
                timeline->addClip (row->track, at, item.name);
                at += (juce::int64) ((double) item.frames / 48000.0 * 1e6); // fichiers suivants à la suite
                break;
            }
}
