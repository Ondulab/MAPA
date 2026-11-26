#include "ui/MontageView.h"

#include "core/Text.h"
#include "ui/EmptyState.h"
#include "ui/MapaTheme.h"
#include "ui/MapaDialog.h"
#include "ui/EffectsPanel.h"

using namespace MapaTheme;

namespace
{
constexpr int kHeaderW = 230, kRulerH = 30, kGroupH = 26, kTrackH = 52, kEdge = 6, kClipTitleH = 15;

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
// Inspecteur du clip sélectionné (volet de droite, masqué sans sélection)
// =============================================================================
namespace
{
juce::String msText (double ms)
{
    return ms < 1000.0 ? juce::String ((int) std::round (ms)) + " ms"
                       : juce::String (ms / 1000.0, 2).replaceCharacter ('.', ',') + " s";
}

juce::String dbText (double v)
{
    return (v < -0.05 ? "−"_u8 : v > 0.05 ? "+" : juce::String()) + juce::String (std::abs (v), 1).replaceCharacter ('.', ',') + " dB";
}

/** Courbe d'un fondu (voice_curve, celle que joue l'oiseau) inscrite dans `box`. */
juce::Path curvePath (int curve, bool rising, juce::Rectangle<float> box, int steps = 24)
{
    juce::Path p;
    for (int i = 0; i <= steps; ++i)
    {
        const float x = (float) i / (float) steps, v = voice_curve (curve, rising ? x : 1.0f - x);
        const juce::Point<float> pt (box.getX() + x * box.getWidth(), box.getBottom() - v * box.getHeight());
        if (i == 0) p.startNewSubPath (pt); else p.lineTo (pt);
    }
    return p;
}

/** Curseur de fondu, à la manière de Reaper : la courbe au-dessus d'une flèche horizontale (point actif au centre de la flèche). */
juce::MouseCursor fadeCursor (bool rising)
{
    auto make = [] (bool in) {
        juce::Image im (juce::Image::ARGB, 40, 40, true);
        juce::Graphics g (im);
        g.addTransform (juce::AffineTransform::scale (2.0f));
        juce::Path p = curvePath (2, in, { 4.0f, 2.0f, 12.0f, 8.0f }, 16);
        juce::Path arrow;
        arrow.addArrow ({ 10.0f, 14.0f, 2.5f, 14.0f }, 1.2f, 5.0f, 3.5f);
        arrow.addArrow ({ 10.0f, 14.0f, 17.5f, 14.0f }, 1.2f, 5.0f, 3.5f);
        g.setColour (juce::Colours::black);
        g.strokePath (p, juce::PathStrokeType (3.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.strokePath (arrow, juce::PathStrokeType (1.8f, juce::PathStrokeType::mitered));
        g.setColour (juce::Colours::white);
        g.strokePath (p, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.fillPath (arrow);
        return juce::MouseCursor (im, 10, 14, 2.0f);
    };
    static const juce::MouseCursor in = make (true), out = make (false);
    return rising ? in : out;
}

/** Choix de la courbe d'un fondu : trois icônes qui dessinent la courbe jouée par l'oiseau (voice_curve). */
class CurvePicker : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit CurvePicker (bool fadeIn) : rising (fadeIn)
    {
        setTooltip (juce::String (fadeIn ? "Courbe du fondu d'entrée" : "Courbe du fondu de sortie")
                    + " : linéaire, égale puissance, en S"_u8);
        setAccessible (true);
        setTitle (fadeIn ? "Courbe du fondu d'entrée"_u8 : "Courbe du fondu de sortie");
    }
    std::function<void (int)> onChange;
    void setCurve (int c) { curve = juce::jlimit (0, 2, c); repaint(); }
    int getCurve() const { return curve; }

    void paint (juce::Graphics& g) override
    {
        const float w = (float) getWidth() / 3.0f;
        for (int k = 0; k < 3; ++k)
        {
            auto cell = juce::Rectangle<float> (w * (float) k, 0.0f, w, (float) getHeight()).reduced (k == 0 ? 0.0f : 1.0f, 0.0f);
            const bool on = k == curve, hot = k == hover;
            g.setColour (on ? kHandle.withAlpha (.30f) : kSurface);
            g.fillRoundedRectangle (cell, kRadius);
            g.setColour (on ? kHandle.withAlpha (.70f) : kBorder.withAlpha (hot ? 1.0f : .6f));
            g.drawRoundedRectangle (cell.reduced (.5f), kRadius, 1.0f);
            const auto box = cell.withSizeKeepingCentre (juce::jmin (cell.getWidth() * .56f, 22.0f), (float) getHeight() * .52f);
            g.setColour (on ? kHandle : hot ? kText : kTextMuted);
            g.strokePath (curvePath (k, rising, box), juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
    }
    void mouseMove (const juce::MouseEvent& e) override { setHover (cellAt (e.x)); }
    void mouseExit (const juce::MouseEvent&) override { setHover (-1); }
    void mouseDown (const juce::MouseEvent& e) override
    {
        const int k = cellAt (e.x);
        if (k != curve) { setCurve (k); if (onChange) onChange (k); }
    }

private:
    int cellAt (int x) const { return juce::jlimit (0, 2, x * 3 / juce::jmax (1, getWidth())); }
    void setHover (int k) { if (k != hover) { hover = k; repaint(); } }
    bool rising;
    int curve = 0, hover = -1;
};
} // namespace

class MontageView::Inspector : public juce::Component
{
public:
    Inspector (AppContext& appCtx, Montage& mont) : ctx (appCtx), montage (mont)
    {
        setLookAndFeel (&barLnf); // barres de la charte (panneau Effets) : valeur dans une boîte fixe à droite
        auto setup = [this] (Param& p, const juce::String& name, std::function<juce::String (double)> text,
                             std::function<void (MontageClip&, double)> apply) {
            p.label.setText (name, juce::dontSendNotification);
            p.label.setFont (juce::FontOptions (kFontSmall));
            p.label.setColour (juce::Label::textColourId, kTextMuted);
            p.label.setInterceptsMouseClicks (false, false);
            addAndMakeVisible (p.label);
            auto& s = p.bar;
            s.setName (name);
            s.setSliderStyle (juce::Slider::LinearHorizontal);
            s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 76, 22);
            s.setColour (juce::Slider::textBoxBackgroundColourId, kSurface.withAlpha (.88f));
            s.setColour (juce::Slider::textBoxTextColourId, kText);
            s.setColour (juce::Slider::textBoxHighlightColourId, kHandle.withAlpha (.4f));
            s.setSliderSnapsToMousePosition (false);
            s.setScrollWheelEnabled (true);
            s.textFromValueFunction = text;
            s.valueFromTextFunction = [] (const juce::String& t) {
                const auto u = t.trim().replaceCharacter (',', '.').replace ("−"_u8, "-");
                const double v = u.retainCharacters ("-0123456789.").getDoubleValue();
                return u.endsWithIgnoreCase ("s") && ! u.endsWithIgnoreCase ("ms") ? v * 1000.0 : v;
            };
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
        setup (gain, "Gain", [] (double v) { return dbText (v); }, [] (MontageClip& c, double v) { c.gainDb = (float) v; });
        gain.bar.setRange (-40.0, 12.0, 0.1);
        gain.bar.setDoubleClickReturnValue (true, 0.0);
        setup (speed, "Vitesse", [] (double v) { return "×"_u8 + juce::String (v, 2).replaceCharacter ('.', ','); },
               [] (MontageClip& c, double v) { c.speed = (float) v; });
        speed.bar.setRange (0.25, 2.0, 0.01);
        speed.bar.setSkewFactorFromMidPoint (1.0);
        speed.bar.setDoubleClickReturnValue (true, 1.0);
        setup (fadeIn, "Fondu d'entrée"_u8, [] (double v) { return msText (v); }, [] (MontageClip& c, double v) { c.fadeInMs = (int) v; });
        setup (fadeOut, "Fondu de sortie", [] (double v) { return msText (v); }, [] (MontageClip& c, double v) { c.fadeOutMs = (int) v; });
        for (auto* p : { &fadeIn, &fadeOut }) p->bar.setDoubleClickReturnValue (true, 0.0);
        for (auto* picker : { &curveIn, &curveOut }) addAndMakeVisible (*picker);
        curveIn.onChange = [this] (int v) { curve (true, v); };
        curveOut.onChange = [this] (int v) { curve (false, v); };
        gain.bar.setTooltip ("Gain du clip · double-clic : 0 dB · aussi en glissant la ligne horizontale du clip"_u8);
        speed.bar.setTooltip ("Vitesse et hauteur liées · double-clic : ×1"_u8);
        fadeIn.bar.setTooltip ("Fondu d'entrée, borné à la durée du clip · aussi en glissant le coin haut gauche du clip"_u8);
        fadeOut.bar.setTooltip ("Fondu de sortie, borné à ce qui reste après l'entrée · aussi en glissant le coin haut droit du clip"_u8);
        muteButton.setTooltip ("Le clip reste à sa place mais ne joue pas"_u8);
        muteButton.onClick = [this] {
            if (loading || id == 0) return;
            const auto clip = id;
            const bool on = muteButton.getToggleState();
            montage.edit ("Muet", [clip, on] (Montage::State& s) { if (auto* x = Montage::findClip (s, clip)) x->mute = on; });
        };
        addAndMakeVisible (muteButton);
        closeButton.setTooltip ("Fermer le volet (ou cliquer dans le vide de la timeline)"_u8);
        closeButton.onClick = [this] { if (onClose) onClose(); };
        addAndMakeVisible (closeButton);
    }
    ~Inspector() override { setLookAndFeel (nullptr); }

    std::function<void (const juce::String&)> onRefused;
    std::function<void()> onClose;

    static constexpr int kWidth = 280;
    bool hasClip() const { return id != 0; }

    /** Affiche le clip `clip` ; s'il n'existe pas (0, supprimé, annulé), le volet n'a plus rien à montrer. */
    void show (uint32_t clip)
    {
        loading = true;
        auto s = montage.state();
        const auto* c = Montage::findClip (s, clip);
        id = c != nullptr ? clip : 0;
        if (c != nullptr)
        {
            // les fondus se partagent la durée du clip : chaque barre va de 0 à ce qui reste
            const double durMs = juce::jmax (10.0, (double) c->durationUs() / 1000.0);
            fadeIn.bar.setRange (0.0, juce::jmax (10.0, durMs - c->fadeOutMs), 1.0);
            fadeOut.bar.setRange (0.0, juce::jmax (10.0, durMs - c->fadeInMs), 1.0);
            gain.bar.setValue (c->gainDb, juce::dontSendNotification);
            speed.bar.setValue (c->speed, juce::dontSendNotification);
            fadeIn.bar.setValue (c->fadeInMs, juce::dontSendNotification);
            fadeOut.bar.setValue (c->fadeOutMs, juce::dontSendNotification);
            for (auto* p : { &gain, &speed, &fadeIn, &fadeOut }) p->bar.updateText();
            curveIn.setCurve (c->curveIn);
            curveOut.setCurve (c->curveOut);
            muteButton.setToggleState (c->mute, juce::dontSendNotification);
            title = c->file;
            details[0] = "Début "_u8 + timeText (c->startUs) + "  ·  durée "_u8 + timeText (c->durationUs());
            details[1] = "Entrée dans le fichier "_u8 + timeText ((juce::int64) ((double) c->in / 48.0 * 1000.0));
        }
        setEnabled (! ctx.showMode);
        loading = false;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (kPanel);
        g.setColour (kBorder);
        g.drawVerticalLine (0, 0, (float) getHeight());
        auto r = getLocalBounds().reduced (kPad + 2, kPad);
        auto head = r.removeFromTop (kTitleH).withTrimmedRight (kControlH + kGap);
        g.setFont (juce::FontOptions (kFontLabel, juce::Font::bold));
        g.setColour (kText);
        g.drawText (title, head, juce::Justification::centredLeft, true);
        g.setFont (juce::FontOptions (kFontSmall));
        g.setColour (kTextMuted);
        for (const auto& d : details)
            g.drawText (d, r.removeFromTop (kDetailH), juce::Justification::centredLeft, true);
        r.removeFromTop (kPad / 2);
        g.setColour (kBorder.withAlpha (.6f));
        g.drawHorizontalLine (r.getY(), (float) r.getX(), (float) r.getRight());
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (kPad + 2, kPad);
        closeButton.setBounds (r.getRight() - kControlH, r.getY() - 1, kControlH, kControlH - 4);
        r.removeFromTop (kTitleH + 2 * kDetailH + kPad);
        auto place = [&r] (Param& p, CurvePicker* picker) {
            p.label.setBounds (r.removeFromTop (16));
            p.bar.setBounds (r.removeFromTop (kControlH));
            if (picker != nullptr)
            {
                r.removeFromTop (4);
                picker->setBounds (r.removeFromTop (22).withWidth (120));
            }
            r.removeFromTop (kPad);
        };
        place (gain, nullptr);
        place (speed, nullptr);
        place (fadeIn, &curveIn);
        place (fadeOut, &curveOut);
        muteButton.setBounds (r.removeFromTop (kControlH).withWidth (120));
    }

private:
    static constexpr int kTitleH = 22, kDetailH = 17;

    struct Param
    {
        juce::Label label;
        juce::Slider bar;
    };

    void curve (bool in, int v)
    {
        if (loading || id == 0) return;
        const auto clip = id;
        montage.edit ("Courbe de fondu", [clip, in, v] (Montage::State& s) {
            if (auto* x = Montage::findClip (s, clip)) (in ? x->curveIn : x->curveOut) = v;
        });
    }

    AppContext& ctx;
    Montage& montage;
    EffectsPanel::BarLookAndFeel barLnf;
    uint32_t id = 0;
    bool loading = false;
    juce::String title, details[2];
    Param gain, speed, fadeIn, fadeOut;
    CurvePicker curveIn { true }, curveOut { false };
    juce::ToggleButton muteButton { "Muet" };
    juce::TextButton closeButton { "×"_u8 };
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
    uint32_t selected = 0, hoverClip = 0;

    /** Partie du clip sous le pointeur, découpée comme dans Reaper : fondus aux coins hauts (ou au bout de leur
     *  courbe), rognage par les bords dans la moitié basse, gain par la ligne horizontale, le reste déplace. */
    enum class Part { None, FadeIn, FadeOut, TrimL, TrimR, Gain, Body };
    Part hoverPart = Part::None;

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
        for (double t = std::floor ((double) viewStartUs * 1e-6 / step) * step; xOf ((juce::int64) (t * 1e6)) < (float) w; t += step)
            if (t >= 0) g.drawVerticalLine ((int) xOf ((juce::int64) (t * 1e6)), (float) kRulerH, (float) getHeight());

        // boucle de répétition
        if (ctx.loop.hasRange())
        {
            const float la = xOf (ctx.loop.startUs), lb = xOf (ctx.loop.endUs);
            g.setColour (kCyan.withAlpha (ctx.loop.on ? .10f : .06f));
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (la, (float) kRulerH, lb, (float) getHeight()));
            g.setColour (kCyan.withAlpha (ctx.loop.on ? .55f : .25f));
            g.drawVerticalLine ((int) la, (float) kRulerH, (float) getHeight());
            g.drawVerticalLine ((int) lb, (float) kRulerH, (float) getHeight());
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
            if (x < kHeaderW || x > (float) w) continue;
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
                // [pastille] nom … pic n/4 · + piste : trois zones qui ne se chevauchent pas
                constexpr int kPlusW = 50, kPicW = 50;
                g.setColour (n.isOnline (now, ctx.nodes.timeoutMs()) ? kText : kTextMuted);
                g.setFont (juce::FontOptions (kFontLabel, juce::Font::bold));
                g.drawText (n.displayName(), 24, r.y, kHeaderW - 24 - kPicW - kPlusW - 10, r.h, juce::Justification::centredLeft, true);
                const auto comp = montage.compiledFor (r.role);
                g.setFont (monoFont (10.0f));
                g.setColour (comp.peak >= Montage::kVoices ? kAmber : kHint);
                g.drawText ("pic " + juce::String (comp.peak) + "/" + juce::String (Montage::kVoices), kHeaderW - kPlusW - kPicW - 6, r.y, kPicW, r.h,
                            juce::Justification::centredRight);
                g.setColour (kHandle);
                g.setFont (juce::FontOptions (kFontSmall, juce::Font::bold));
                g.drawText ("+ piste", kHeaderW - kPlusW - 4, r.y, kPlusW, r.h, juce::Justification::centredRight);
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
        if (px >= kHeaderW && px <= (float) w)
        {
            g.setColour (juce::Colours::white);
            g.fillRect (px - 0.5f, 0.0f, 2.0f, (float) getHeight());
        }
        // valeur en cours de geste, près du pointeur (comme l'infobulle de Reaper)
        if (dragging && dragText.isNotEmpty())
        {
            const juce::Font f (juce::FontOptions (kFontSmall, juce::Font::bold));
            const int tw = (int) std::ceil (juce::GlyphArrangement::getStringWidth (f, dragText)) + 12;
            auto box = juce::Rectangle<int> (lastMouse.x + 14, lastMouse.y - 26, tw, 20);
            if (box.getRight() > w - 4) box.setX (lastMouse.x - 14 - tw);
            box.setY (juce::jmax (kRulerH + 2, box.getY()));
            g.setColour (kBg.withAlpha (.92f));
            g.fillRoundedRectangle (box.toFloat(), kRadius);
            g.setColour (kBorder);
            g.drawRoundedRectangle (box.toFloat().reduced (.5f), kRadius, 1.0f);
            g.setColour (kText);
            g.setFont (f);
            g.drawText (dragText, box, juce::Justification::centred);
        }
        if (rows.empty() || (rows.size() == ctx.nodes.snapshot().size() && s.tracks.empty()))
            EmptyState::draw (g, getLocalBounds().withTrimmedLeft (kHeaderW).withTrimmedTop (kRulerH + (int) rows.size() * kGroupH),
                              "Montage vide"_u8,
                              "« + piste » à côté d’un oiseau, puis glissez des fichiers audio sur la piste, ou clic droit sur la piste."_u8);
    }

    /** Zone de la forme d'onde d'un clip (sous le bandeau de titre). */
    juce::Rectangle<float> waveRect (const juce::Rectangle<float>& clip) const { return clip.withTrimmedTop ((float) kClipTitleH).reduced (0.0f, 2.0f); }

    void paintClip (juce::Graphics& g, const MontageClip& c, const Row& r, juce::Colour colour, bool muted, bool absent)
    {
        const auto rect = clipRect (c, r);
        if (rect.getRight() < kHeaderW || rect.getX() > (float) getWidth()) return;
        const bool sel = c.id == selected, hot = c.id == hoverClip;
        const auto base = muted ? kTextMuted : colour;
        g.saveState();
        g.reduceClipRegion (juce::Rectangle<int> (kHeaderW, r.y, getWidth() - kHeaderW, r.h));

        // corps sombre teinté de la couleur de l'oiseau, bandeau de titre en couleur pleine
        g.setColour (kSurface.interpolatedWith (base, muted ? .10f : .20f));
        g.fillRoundedRectangle (rect, 3.0f);
        const auto strip = rect.withHeight ((float) kClipTitleH);
        {
            juce::Path p;
            p.addRoundedRectangle (strip.getX(), strip.getY(), strip.getWidth(), strip.getHeight(), 3.0f, 3.0f, true, true, false, false);
            g.setColour (base.withAlpha (muted ? .40f : .85f));
            g.fillPath (p);
        }
        const auto wave = waveRect (rect);
        g.saveState();
        g.reduceClipRegion (rect.toNearestInt());
        // forme d'onde telle qu'elle sonne : gain du clip appliqué
        if (auto* t = thumb (c.file); t != nullptr && t->getTotalLength() > 0)
        {
            g.setColour (muted ? kTextMuted.withAlpha (.55f) : base.brighter (.3f).withAlpha (.9f));
            const double a = (double) c.in / 48000.0, b = (double) (c.in + c.len) / 48000.0;
            t->drawChannels (g, wave.toNearestInt(), a, b, juce::Decibels::decibelsToGain (c.gainDb));
        }
        // fondus : courbe exacte jouée par l'oiseau (voice_curve), partie atténuée assombrie ; le fondu
        // visé par le pointeur (ou en cours de geste) est surligné, avec son point de prise au sommet
        const auto active = activePart (c);
        const float fi = (float) (c.fadeInMs * 1e-3 * pxPerSec), fo = (float) (c.fadeOutMs * 1e-3 * pxPerSec);
        auto fade = [&] (bool in, float len) {
            const bool on = active == (in ? Part::FadeIn : Part::FadeOut);
            if (len > 0.5f)
            {
                const auto box = in ? wave.withWidth (len) : wave.withLeft (wave.getRight() - len);
                const auto line = curvePath (in ? c.curveIn : c.curveOut, in, box, juce::jlimit (2, 64, (int) (len / 3.0f)));
                auto shade = line;
                shade.lineTo (in ? wave.getX() : wave.getRight(), wave.getY());
                shade.closeSubPath();
                g.setColour (kBg.withAlpha (.6f));
                g.fillPath (shade);
                g.setColour (juce::Colours::white.withAlpha (on ? 1.0f : muted ? .5f : .85f));
                g.strokePath (line, juce::PathStrokeType (on ? 2.2f : 1.3f));
            }
            if (on)
            {
                const float x = in ? wave.getX() + len : wave.getRight() - len;
                g.setColour (juce::Colours::white);
                g.fillRect (juce::Rectangle<float> (7.0f, 7.0f).withCentre ({ juce::jlimit (rect.getX() + 3.5f, rect.getRight() - 3.5f, x), wave.getY() + 1.0f }));
            }
        };
        fade (true, fi);
        fade (false, fo);
        // ligne de gain (poignée de volume de Reaper) : visible si le gain n'est pas neutre, ou au survol
        if (std::abs (c.gainDb) >= 0.05f || active == Part::Gain || ((sel || hot) && ! locked()))
        {
            const float y = gainY (c.gainDb, wave);
            g.setColour (kHandle.withAlpha (active == Part::Gain ? 1.0f : std::abs (c.gainDb) >= 0.05f ? .75f : .35f));
            g.drawLine (rect.getX() + 2, y, rect.getRight() - 2, y, active == Part::Gain ? 1.8f : 1.2f);
        }
        // absent de la SD : hachures sur la forme d'onde
        if (absent)
        {
            g.setColour (juce::Colours::black.withAlpha (.45f));
            for (float x = wave.getX() - wave.getHeight(); x < wave.getRight(); x += 10)
                g.drawLine (x, wave.getBottom(), x + wave.getHeight(), wave.getY(), 2.0f);
        }
        g.restoreState();

        // bandeau : nom collé au bord visible, puis les réglages qui ne sont pas neutres
        auto text = strip.withLeft (juce::jmax (strip.getX(), (float) kHeaderW)).reduced (5.0f, 0.0f).toNearestInt();
        juce::StringArray tags;
        if (std::abs (c.gainDb) >= 0.05f) tags.add (dbText (c.gainDb));
        if (std::abs (c.speed - 1.0f) > 0.005f) tags.add ("×"_u8 + juce::String (c.speed, 2).replaceCharacter ('.', ','));
        if (muted) tags.add ("muet");
        if (absent) tags.add ("absent de la SD"_u8);
        const juce::Font font (juce::FontOptions (kFontSmall, juce::Font::bold));
        g.setFont (font);
        g.setColour (muted ? kText : juce::Colours::black);
        if (! tags.isEmpty())
        {
            const auto tagText = tags.joinIntoString ("  ·  "_u8);
            const int tw = (int) std::ceil (juce::GlyphArrangement::getStringWidth (font, tagText));
            const int nameW = (int) std::ceil (juce::GlyphArrangement::getStringWidth (font, c.file));
            if (text.getWidth() >= tw + 12 + juce::jmin (nameW, 40)) // les réglages seulement s'il reste de la place pour le nom
            {
                g.drawText (tagText, text.removeFromRight (tw), juce::Justification::centredRight, false);
                text.removeFromRight (12);
            }
        }
        g.drawText (c.file, text, juce::Justification::centredLeft, true);

        // contour : sélection (blanc), survol (couleur de l'oiseau)
        if (sel || hot)
        {
            g.setColour (sel ? juce::Colours::white : base.brighter (.4f));
            g.drawRoundedRectangle (rect.reduced (.5f), 3.0f, sel ? 2.0f : 1.0f);
        }
        g.restoreState();
    }

    /** Hauteur de la ligne de gain, linéaire en dB : 0 dB (et au-delà) en haut de la forme d'onde, −40 dB en bas. */
    static float gainY (float gainDb, const juce::Rectangle<float>& wave)
    {
        return wave.getY() + juce::jlimit (0.0f, 1.0f, -gainDb / 40.0f) * wave.getHeight();
    }

    /** Partie surlignée d'un clip : celle du geste en cours, sinon celle sous le pointeur. */
    Part activePart (const MontageClip& c) const
    {
        if (drag != Drag::None && orig.id == c.id)
            return drag == Drag::FadeIn ? Part::FadeIn : drag == Drag::FadeOut ? Part::FadeOut : drag == Drag::Gain ? Part::Gain : Part::None;
        return c.id == hoverClip ? hoverPart : Part::None;
    }

    Part partAt (const MontageClip& c, const juce::Rectangle<float>& rect, juce::Point<float> p) const
    {
        if (! rect.expanded (3.0f, 0.0f).contains (p)) return Part::None;
        const auto wave = waveRect (rect);
        if (p.y < rect.getCentreY())
        {
            // moitié haute : bout de chaque fondu (le coin du clip quand il n'y en a pas)
            const float fiX = rect.getX() + (float) (c.fadeInMs * 1e-3 * pxPerSec), foX = rect.getRight() - (float) (c.fadeOutMs * 1e-3 * pxPerSec);
            const float dIn = std::abs (p.x - fiX), dOut = std::abs (p.x - foX);
            if (dIn < 7.0f && dIn <= dOut) return Part::FadeIn;
            if (dOut < 7.0f) return Part::FadeOut;
        }
        if (p.x < rect.getX() + kEdge) return Part::TrimL;
        if (p.x > rect.getRight() - kEdge) return Part::TrimR;
        if (std::abs (p.y - gainY (c.gainDb, wave)) <= 3.5f) return Part::Gain;
        return rect.contains (p) ? Part::Body : Part::None;
    }

    /** Clip et partie sous un point de la timeline (le dernier dessiné l'emporte). */
    std::pair<const MontageClip*, Part> clipAt (const Montage::State& s, juce::Point<float> p) const
    {
        if (p.x < kHeaderW || p.y < kRulerH) return { nullptr, Part::None };
        const auto* r = rowAt ((int) p.y);
        if (r == nullptr || r->group) return { nullptr, Part::None };
        const auto& track = s.tracks[(size_t) r->track];
        for (auto it = track.clips.rbegin(); it != track.clips.rend(); ++it)
            if (const auto part = partAt (*it, clipRect (*it, *r), p); part != Part::None) return { &*it, part };
        return { nullptr, Part::None };
    }

    static juce::MouseCursor cursorFor (Part part)
    {
        switch (part)
        {
            case Part::FadeIn:  return fadeCursor (true);
            case Part::FadeOut: return fadeCursor (false);
            case Part::TrimL:
            case Part::TrimR:   return juce::MouseCursor::LeftRightResizeCursor;
            case Part::Gain:    return juce::MouseCursor::UpDownResizeCursor;
            case Part::Body:    return juce::MouseCursor::DraggingHandCursor;
            case Part::None:    break;
        }
        return juce::MouseCursor::NormalCursor;
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        if (e.y < kRulerH && e.x >= kHeaderW)
        {
            setMouseCursor (loopEdgeAt (e.x) != 0 ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
            if (hoverClip != 0) { hoverClip = 0; hoverPart = Part::None; repaint(); }
            return;
        }
        const auto s = shown();
        const auto [clip, part] = clipAt (s, e.position);
        setMouseCursor (locked() ? juce::MouseCursor::NormalCursor : cursorFor (part));
        const uint32_t hit = clip != nullptr ? clip->id : 0;
        if (hit != hoverClip || part != hoverPart) { hoverClip = hit; hoverPart = part; repaint(); }
    }
    void mouseExit (const juce::MouseEvent&) override { if (hoverClip != 0) { hoverClip = 0; hoverPart = Part::None; repaint(); } }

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
        for (double t = std::floor ((double) viewStartUs * 1e-6 / step) * step; xOf ((juce::int64) (t * 1e6)) < (float) getWidth(); t += step)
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
            if (x < kHeaderW || x > (float) getWidth()) return;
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
    enum class Drag { None, Move, TrimL, TrimR, FadeIn, FadeOut, Gain, Marker, Hold, Loop, Scroll };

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
            // règle : point d'arrêt / marqueur sous le pointeur ; sinon glisser = plage de boucle (bords de la
            // plage existante déplaçables), clic simple = déplacement de la lecture (au relâchement)
            markIndex = markAt (s.holds, e.x);
            if (markIndex >= 0 && ! locked()) { drag = e.mods.isPopupMenu() ? Drag::None : Drag::Hold; if (e.mods.isPopupMenu()) rulerMenu (e); return; }
            markIndex = markAt (s.markers, e.x);
            if (markIndex >= 0 && ! locked()) { drag = e.mods.isPopupMenu() ? Drag::None : Drag::Marker; if (e.mods.isPopupMenu()) rulerMenu (e); return; }
            if (e.mods.isPopupMenu()) { rulerMenu (e); return; }
            drag = Drag::Loop;
            loopMoved = false;
            downUs = snapUs (usOf ((float) e.x), 0);
            const int edge = loopEdgeAt (e.x);
            loopAnchor = edge < 0 ? ctx.loop.endUs : edge > 0 ? ctx.loop.startUs : downUs;
            return;
        }
        const auto* r = rowAt (e.y);
        if (r != nullptr && e.x < kHeaderW)
        {
            headerClick (*r, e);
            return;
        }
        const auto [clip, part] = clipAt (s, e.position);
        if (clip == nullptr)
        {
            // clic dans le vide : désélection, le volet de droite se replie
            owner.selectClip (0);
            if (r != nullptr && ! r->group && e.mods.isPopupMenu()) trackMenu (*r, usOf ((float) e.x));
            return;
        }
        owner.selectClip (clip->id);
        if (e.mods.isPopupMenu())
        {
            if (part == Part::FadeIn || part == Part::FadeOut) fadeMenu (*clip, part == Part::FadeIn);
            else clipMenu (*clip, e);
            return;
        }
        if (locked()) return;
        orig = *clip;
        origTrack = r != nullptr ? r->track : -1;
        drag = part == Part::FadeIn ? Drag::FadeIn : part == Part::FadeOut ? Drag::FadeOut : part == Part::Gain ? Drag::Gain
             : part == Part::TrimL ? Drag::TrimL : part == Part::TrimR ? Drag::TrimR : Drag::Move;
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        lastMouse = e.getPosition();
        if (drag == Drag::None || e.getDistanceFromDragStart() < 3) return;
        const auto t = usOf ((float) e.x);
        if (drag == Drag::Loop)
        {
            loopMoved = dragging = true;
            ctx.loop.setRange (loopAnchor, snapUs (t, 0));
            dragText = "Boucle "_u8 + timeText (ctx.loop.startUs) + " → "_u8 + timeText (ctx.loop.endUs)
                     + "  ·  "_u8 + timeText (ctx.loop.endUs - ctx.loop.startUs);
            repaint();
            return;
        }
        work = montage.state();
        dragging = true;
        if (drag == Drag::Marker || drag == Drag::Hold)
        {
            auto& marks = drag == Drag::Marker ? work.markers : work.holds;
            if (markIndex >= 0 && markIndex < (int) marks.size())
            {
                marks[(size_t) markIndex].us = snapUs (t, 0);
                dragText = timeText (marks[(size_t) markIndex].us);
            }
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
                // ⌘ (le Ctrl de Reaper) ou ⌥ pendant le glisser : une copie part, l'original reste en place. La
                // touche est lue à chaque mouvement : l'enfoncer ou la relâcher en cours de geste change de mode.
                copying = e.mods.isCommandDown() || e.mods.isAltDown();
                setMouseCursor (copying ? juce::MouseCursor::CopyingCursor : juce::MouseCursor::DraggingHandCursor);
                if (copying)
                {
                    auto copy = *c;
                    copy.id = copyId = work.nextId++;
                    copy.startUs = snapUs (orig.startUs + dt, 0); // aimantée aussi aux bords de l'original
                    const auto* r = rowAt (e.y);
                    work.tracks[(size_t) (r != nullptr && ! r->group ? r->track : ti)].clips.push_back (copy);
                    dragText = "Copie · début "_u8 + timeText (copy.startUs);
                    break;
                }
                c->startUs = snapUs (orig.startUs + dt, orig.id);
                dragText = "Début "_u8 + timeText (c->startUs);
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
                c->clampFades();
                dragText = "Durée "_u8 + timeText (c->durationUs());
                break;
            }
            case Drag::TrimR:
            {
                const auto end = snapUs (orig.endUs() + dt, orig.id);
                c->len = juce::jlimit<juce::int64> (2400, fileFrames - orig.in, (juce::int64) ((double) (end - orig.startUs) * framesPerUs));
                c->clampFades();
                dragText = "Durée "_u8 + timeText (c->durationUs());
                break;
            }
            case Drag::FadeIn:
                c->fadeInMs = (int) juce::jlimit<juce::int64> (0, orig.durationUs() / 1000 - orig.fadeOutMs, (snapUs (t, orig.id) - orig.startUs) / 1000);
                dragText = "Fondu d'entrée "_u8 + msText (c->fadeInMs);
                break;
            case Drag::FadeOut:
                c->fadeOutMs = (int) juce::jlimit<juce::int64> (0, orig.durationUs() / 1000 - orig.fadeInMs, (orig.endUs() - snapUs (t, orig.id)) / 1000);
                dragText = "Fondu de sortie "_u8 + msText (c->fadeOutMs);
                break;
            case Drag::Gain:
            {
                // vertical et relatif, comme la poignée de volume de Reaper : 0,25 dB par point, Maj = fin ; aimanté à 0 dB
                const float dy = (float) (e.y - downPos.y);
                float db = orig.gainDb - dy * (e.mods.isShiftDown() ? 0.05f : 0.25f);
                if (! e.mods.isShiftDown() && std::abs (db) < 0.5f) db = 0.0f;
                c->gainDb = juce::jlimit (-40.0f, 12.0f, std::round (db * 10.0f) / 10.0f);
                dragText = "Gain "_u8 + dbText (c->gainDb);
                break;
            }
            case Drag::None:
            case Drag::Marker:
            case Drag::Hold:
            case Drag::Loop:
            case Drag::Scroll: break; // rien à faire ici
        }
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (drag == Drag::Loop)
        {
            if (! loopMoved)
                ctx.nodes.transportSeek (downUs, ctx.nodes.suggestedStartDelayMs());
            else if (ctx.loop.endUs - ctx.loop.startUs < 50000)
                ctx.loop.startUs = ctx.loop.endUs = 0; // simple tremblement : pas de plage
            else if (ctx.loop.endUs - ctx.loop.startUs < AppContext::kMinLoopUs)
                owner.setStatus ("Boucle trop courte : 0,5 s au minimum pour boucler"_u8, true);
            else if (! ctx.loop.on)
                owner.setStatus ("Plage tracée : activez Boucle pour la répéter"_u8);
            dragging = loopMoved = false;
            drag = Drag::None;
            dragText.clear();
            repaint();
            return;
        }
        if (dragging)
        {
            const auto next = work;
            dragging = false;
            const bool copied = drag == Drag::Move && copying;
            const char* what = copied ? "Copier un clip" : drag == Drag::Move ? "Déplacer un clip" : drag == Drag::TrimL || drag == Drag::TrimR ? "Rogner un clip"
                             : drag == Drag::FadeIn || drag == Drag::FadeOut ? "Fondu" : drag == Drag::Gain ? "Gain du clip" : "Déplacer un repère";
            if (! montage.edit (juce::String::fromUTF8 (what), [next] (Montage::State& s) { s = next; }))
                owner.setStatus (montage.lastRefusal(), true);
            else if (copied)
                selected = copyId; // comme Reaper : la copie devient la sélection
            owner.selectClip (selected);
        }
        copying = false;
        drag = Drag::None;
        dragText.clear();
        repaint();
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (locked()) return;
        if (e.y < kRulerH && e.x >= kHeaderW)
        {
            addMark (false, snapUs (usOf ((float) e.x), 0));
            return;
        }
        // double-clic sur la ligne de gain : retour à 0 dB
        const auto [clip, part] = clipAt (montage.state(), e.position);
        if (clip != nullptr && part == Part::Gain)
        {
            const auto id = clip->id;
            montage.edit ("Gain du clip", [id] (Montage::State& s) { if (auto* x = Montage::findClip (s, id)) x->gainDb = 0.0f; });
        }
    }

    /** Clic droit sur un fondu : sa courbe (icônes tracées par voice_curve), ou le supprimer. */
    void fadeMenu (const MontageClip& c, bool in)
    {
        juce::PopupMenu m;
        m.addSectionHeader (in ? "Fondu d'entrée · "_u8 + msText (c.fadeInMs) : "Fondu de sortie · "_u8 + msText (c.fadeOutMs));
        const char* names[] = { "Linéaire", "Égale puissance", "En S" };
        const int current = in ? c.curveIn : c.curveOut;
        for (int k = 0; k < 3; ++k)
        {
            auto icon = std::make_unique<juce::DrawablePath>();
            icon->setPath (curvePath (k, in, { 0.0f, 0.0f, 16.0f, 12.0f }));
            icon->setFill (juce::FillType());
            icon->setStrokeFill (k == current ? kHandle : kText); // JUCE ne coche pas un élément à icône : la courbe en cours est en lime
            icon->setStrokeType (juce::PathStrokeType (1.4f));
            m.addItem (1 + k, juce::String::fromUTF8 (names[k]), ! locked(), k == current, std::move (icon));
        }
        m.addSeparator();
        m.addItem (10, "Sans fondu", ! locked() && (in ? c.fadeInMs : c.fadeOutMs) > 0);
        const auto id = c.id;
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(), [this, id, in] (int r) {
            if (r >= 1 && r <= 3)
                montage.edit ("Courbe de fondu", [id, in, r] (Montage::State& s) { if (auto* x = Montage::findClip (s, id)) (in ? x->curveIn : x->curveOut) = r - 1; });
            if (r == 10)
                montage.edit ("Fondu", [id, in] (Montage::State& s) { if (auto* x = Montage::findClip (s, id)) (in ? x->fadeInMs : x->fadeOutMs) = 0; });
        });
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
            const bool horizontal = ! juce::exactlyEqual (w.deltaX, 0.0f);
            const double dx = horizontal ? w.deltaX : (e.mods.isShiftDown() ? w.deltaY : 0.0);
            if (! juce::exactlyEqual (dx, 0.0)) viewStartUs = juce::jmax<juce::int64> (0, viewStartUs - (juce::int64) (dx * 400.0 / pxPerSec * 1e6));
            if (! horizontal && ! e.mods.isShiftDown())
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
            owner.selectClip (0);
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
        const auto cur = montage.state();
        const int hold = markAt (cur.holds, e.x), mark = markAt (cur.markers, e.x);
        const auto at = snapUs (usOf ((float) e.x), 0);
        juce::PopupMenu m;
        m.addItem (1, "Lire depuis ici"_u8);
        m.addItem (2, "Marqueur ici"_u8, ! locked());
        m.addItem (3, "Point d'arrêt ici"_u8, ! locked());
        m.addItem (4, "Supprimer ce repère"_u8, ! locked() && (hold >= 0 || mark >= 0));
        m.addItem (6, "Boucle active"_u8, ctx.loop.hasRange(), ctx.loop.on);
        m.addItem (7, "Lire la boucle"_u8, ctx.loop.hasRange());
        m.addItem (5, "Boucle : effacer"_u8, ctx.loop.hasRange());
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(), [this, at, hold, mark] (int r) {
            if (r == 1) { ctx.nodes.transportSeek (at, ctx.nodes.suggestedStartDelayMs()); ctx.nodes.transportPlay (ctx.nodes.suggestedStartDelayMs()); }
            if (r == 2) addMark (false, at);
            if (r == 3) addMark (true, at);
            if (r == 4) montage.edit ("Supprimer un repère"_u8, [hold, mark] (Montage::State& s) {
                if (hold >= 0) s.holds.erase (s.holds.begin() + hold);
                else if (mark >= 0) s.markers.erase (s.markers.begin() + mark);
            });
            if (r == 5) { ctx.loop = {}; owner.loopButton.setToggleState (false, juce::dontSendNotification); }
            if (r == 6) { ctx.loop.on = ! ctx.loop.on; owner.loopButton.setToggleState (ctx.loop.on, juce::dontSendNotification); }
            if (r == 7)
            {
                ctx.loop.on = true;
                owner.loopButton.setToggleState (true, juce::dontSendNotification);
                const int d = ctx.nodes.suggestedStartDelayMs();
                ctx.nodes.transportSeek (ctx.loop.startUs, d);
                if (! ctx.nodes.isPlaying()) ctx.nodes.transportPlay (d);
            }
            repaint();
        });
    }

    /** Bord de la plage de boucle sous x sur la règle : −1 début, +1 fin, 0 aucun. */
    int loopEdgeAt (int x) const
    {
        if (! ctx.loop.hasRange()) return 0;
        const float a = xOf (ctx.loop.startUs), b = xOf (ctx.loop.endUs);
        const float da = std::abs ((float) x - a), db = std::abs ((float) x - b);
        if (juce::jmin (da, db) > 5.0f) return 0;
        return db <= da ? 1 : -1;
    }

    int markAt (const std::vector<MontageMark>& marks, int x) const
    {
        for (int i = 0; i < (int) marks.size(); ++i)
        {
            const float mx = xOf (marks[(size_t) i].us);
            if ((float) x >= mx - 3 && (float) x <= mx + 60) return i;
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
    bool dragging = false, copying = false; // copying : glisser de clip avec ⌘ ou ⌥ (copie)
    uint32_t copyId = 0;
    Montage::State work;
    MontageClip orig;
    int origTrack = -1, markIndex = -1;
    juce::int64 downUs = 0, loopAnchor = 0; // règle : date du clic, bord fixe de la boucle pendant le geste
    bool loopMoved = false;
    juce::Point<int> downPos, lastMouse;
    juce::String dragText;

};

// =============================================================================
MontageView::MontageView (AppContext& c, Montage& m) : ctx (c), montage (m)
{
    timeline = std::make_unique<Timeline> (ctx, montage, *this);
    inspector = std::make_unique<Inspector> (ctx, montage);
    inspector->onRefused = [this] (const juce::String& why) { setStatus (why, true); };
    inspector->onClose = [this] { selectClip (0); };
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
    loopButton.setTooltip ("Boucle de répétition : glisser sur la règle pour tracer la plage (bords déplaçables) ; en lecture, la fin relance le début"_u8);
    loopButton.onClick = [this] {
        ctx.loop.on = loopButton.getToggleState();
        if (ctx.loop.on && ! ctx.loop.hasRange()) setStatus ("Glissez sur la règle pour tracer la plage à boucler"_u8);
        timeline->repaint();
    };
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
    selectClip (0);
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
    selectClip (timeline->selected);
}

void MontageView::selectClip (uint32_t id)
{
    // le volet de droite n'existe que pour un clip sélectionné ; un clip supprimé ou annulé le referme
    inspector->show (id);
    timeline->selected = inspector->hasClip() ? id : 0;
    if (inspector->hasClip() != inspector->isVisible())
    {
        inspector->setVisible (inspector->hasClip());
        resized();
    }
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
    if (inspector->isVisible()) inspector->setBounds (r.removeFromRight (Inspector::kWidth));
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
