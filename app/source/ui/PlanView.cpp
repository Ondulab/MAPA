#include "ui/PlanView.h"
#include "core/Text.h"

#include "ui/MapaTheme.h"
#include "ui/NodeMenu.h"
#include "ui/EmptyState.h"
#include "ui/MapaDialog.h"
#include "nodes/FxStatus.h"

using namespace MapaTheme;

PlanView::PlanView (AppContext& c) : ctx (c) { startTimerHz (30); }

void PlanView::timerCallback()
{
    if (dragMac.isEmpty())
        snap = ctx.nodes.snapshot();
    repaint();
}

juce::Rectangle<float> PlanView::roomRect() const
{
    auto area = getLocalBounds().toFloat().reduced (30.0f, 26.0f);
    const float aspect = ctx.room.widthM / ctx.room.heightM;
    if (area.getWidth() / area.getHeight() > aspect)
        return area.withSizeKeepingCentre (area.getHeight() * aspect, area.getHeight());
    return area.withSizeKeepingCentre (area.getWidth(), area.getWidth() / aspect);
}

juce::Point<float> PlanView::toScreen (float xm, float ym) const
{
    const auto r = roomRect();
    return { r.getX() + xm / ctx.room.widthM * r.getWidth(), r.getY() + ym / ctx.room.heightM * r.getHeight() };
}

juce::Point<float> PlanView::toRoom (juce::Point<float> p) const
{
    const auto r = roomRect();
    return { juce::jlimit (0.0f, ctx.room.widthM, (p.x - r.getX()) / r.getWidth() * ctx.room.widthM),
             juce::jlimit (0.0f, ctx.room.heightM, (p.y - r.getY()) / r.getHeight() * ctx.room.heightM) };
}

juce::String PlanView::nodeAt (juce::Point<float> p) const
{
    for (auto it = snap.rbegin(); it != snap.rend(); ++it)
        if (toScreen (it->x, it->y).getDistanceFrom (p) <= kNodeRadius + 4.0f)
            return it->mac;
    return {};
}

void PlanView::paint (juce::Graphics& g)
{
    g.fillAll (kBg);
    const auto r = roomRect();
    g.setColour (kFrame);
    g.fillRect (r);

    // grille 1 m
    g.setColour (kGrid);
    for (int i = 1; i < (int) ctx.room.widthM; ++i)
        g.drawVerticalLine ((int) toScreen ((float) i, 0).x, r.getY(), r.getBottom());
    for (int j = 1; j < (int) ctx.room.heightM; ++j)
        g.drawHorizontalLine ((int) toScreen (0, (float) j).y, r.getX(), r.getRight());
    g.setColour (kBorder);
    g.drawRect (r, 1.0f);

    g.setColour (kHint);
    g.setFont (juce::FontOptions (kFontSmall));
    g.drawText (juce::String (ctx.room.widthM, 0) + " × "_u8 + juce::String (ctx.room.heightM, 0)
                    + " m · glisser pour déplacer, double-clic pour identifier, clic droit pour le menu"_u8,
                r.withY (r.getBottom() + 4).withHeight (16).toNearestInt(), juce::Justification::centredLeft);

    const double now = juce::Time::getMillisecondCounterHiRes();
    for (const auto& n : snap)
    {
        const auto p = toScreen (n.x, n.y);
        const bool online = n.isOnline (now, ctx.nodes.timeoutMs());
        const bool sel = n.mac == ctx.selectedMac;
        auto col = n.colour;

        // halo de niveau
        if (online && n.rms > 0.001f)
        {
            const float rad = kNodeRadius + 40.0f * std::sqrt (juce::jlimit (0.0f, 1.0f, n.rms));
            juce::ColourGradient grad (col.withAlpha (0.45f), p, col.withAlpha (0.0f), p.translated (rad, 0), true);
            g.setGradientFill (grad);
            g.fillEllipse (juce::Rectangle<float> (rad * 2, rad * 2).withCentre (p));
        }

        // identification en cours : anneaux concentriques qui s'élargissent
        if (n.identifyUntilMs > now)
        {
            for (int ring = 0; ring < 2; ++ring)
            {
                const float ph = (float) std::fmod (now / 900.0 + ring * 0.5, 1.0);
                g.setColour (kHandle.withAlpha (0.8f * (1.0f - ph)));
                g.drawEllipse (juce::Rectangle<float> (2.0f * (kNodeRadius + 4.0f + 30.0f * ph),
                                                       2.0f * (kNodeRadius + 4.0f + 30.0f * ph)).withCentre (p),
                               2.0f);
            }
        }

        // flash touche KEY1 du nœud
        if (n.keyFlashUntilMs > now && std::fmod (now, 300.0) < 150.0)
        {
            g.setColour (kHandleHot);
            g.drawEllipse (juce::Rectangle<float> (kNodeRadius * 3, kNodeRadius * 3).withCentre (p), 2.0f);
        }

        const auto body = juce::Rectangle<float> (kNodeRadius * 2, kNodeRadius * 2).withCentre (p);
        g.setColour (online ? col.withAlpha (n.mute ? 0.25f : 0.85f) : kPanel);
        g.fillEllipse (body);
        if (online)
        {
            g.setColour (sel ? kHandle : col.brighter (0.3f));
            g.drawEllipse (body, sel ? 2.5f : 1.2f);
        }
        else
        {
            juce::Path ring;
            ring.addEllipse (body);
            juce::Path dashed;
            const float dashes[] = { 4.0f, 4.0f };
            juce::PathStrokeType (1.2f).createDashedStroke (dashed, ring, dashes, 2);
            g.setColour (sel ? kHandle : kTextMuted);
            g.fillPath (dashed);
        }
        if (sel)
        {
            g.setColour (kHandle.withAlpha (0.5f));
            g.drawEllipse (body.expanded (5.0f), 1.0f);
        }
        // limiteur qui travaille (plus de 3 dB) : anneau ambre, lisible de loin
        if (online)
        {
            const auto fx = FxStatus::of (n, now, ctx.nodes.timeoutMs());
            if (fx.kind == FxStatus::Confirmed && fx.reductionDb > 3.0f)
            {
                g.setColour (kAmber.interpolatedWith (kRed, juce::jlimit (0.0f, 1.0f, (fx.reductionDb - 3.0f) / 9.0f)));
                g.drawEllipse (body.expanded (9.0f), 2.5f);
            }
        }

        if (n.state == 2) // playing : petit triangle
        {
            juce::Path tri;
            tri.addTriangle (p.x - 4, p.y - 6, p.x - 4, p.y + 6, p.x + 7, p.y);
            g.setColour (juce::Colours::black.withAlpha (0.7f));
            g.fillPath (tri);
        }
        else if (n.state == 1) // armed
        {
            g.setColour (juce::Colours::black.withAlpha (0.7f));
            g.fillEllipse (juce::Rectangle<float> (7, 7).withCentre (p));
        }

        g.setColour (sel ? kHandle : online ? kText : kTextMuted);
        g.setFont (juce::FontOptions (kFontLabel, sel ? juce::Font::bold : juce::Font::plain));
        g.drawText (n.displayName(), juce::Rectangle<float> (140, 16).withCentre (p.translated (0, kNodeRadius + 11)),
                    juce::Justification::centred);
        g.setFont (juce::FontOptions (kFontSmall));
        g.setColour (kTextMuted);
        g.drawText (online ? formatDb (n.mute ? -60.0f : n.gainDb) + " dB" : juce::String ("hors ligne"),
                    juce::Rectangle<float> (140, 14).withCentre (p.translated (0, kNodeRadius + 25)),
                    juce::Justification::centred);
    }

    if (snap.empty())
        EmptyState::draw (g, r.toNearestInt(), "Aucun oiseau"_u8, "Allumez un oiseau sur le réseau Wi-Fi : il apparaît ici."_u8);
}

void PlanView::mouseDown (const juce::MouseEvent& e)
{
    const auto mac = nodeAt (e.position);
    ctx.selectedMac = mac;
    if (mac.isEmpty())
    {
        if (e.mods.isPopupMenu()) showRoomMenu();
        return;
    }
    if (e.mods.isPopupMenu())
    {
        showNodeMenu (mac);
        return;
    }
    dragMac = mac;
    for (auto& n : snap)
        if (n.mac == mac)
            dragOffset = toScreen (n.x, n.y) - e.position;
}

void PlanView::mouseDrag (const juce::MouseEvent& e)
{
    if (dragMac.isEmpty())
        return;
    const auto pm = toRoom (e.position + dragOffset);
    for (auto& n : snap)
        if (n.mac == dragMac)
        {
            n.x = pm.x;
            n.y = pm.y;
        }
    ctx.nodes.setPosition (dragMac, pm.x, pm.y);
}

void PlanView::mouseUp (const juce::MouseEvent&) { dragMac.clear(); }

void PlanView::mouseDoubleClick (const juce::MouseEvent& e)
{
    const auto mac = nodeAt (e.position);
    if (mac.isNotEmpty())
        ctx.nodes.identify (mac, 3000);
}

void PlanView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    // molette sur un nœud : gain (±0,5 dB par cran)
    const auto mac = nodeAt (e.position);
    if (mac.isEmpty())
        return;
    for (auto& n : snap)
        if (n.mac == mac)
            ctx.nodes.setGainDb (mac, n.gainDb + (w.deltaY > 0 ? 0.5f : -0.5f), AppContext::kGainRampMs);
    snap = ctx.nodes.snapshot();
}

void PlanView::showNodeMenu (const juce::String& mac)
{
    for (auto& n : snap)
        if (n.mac == mac)
            NodeMenu::show (ctx, n, this);
}

/** Clic droit sur le fond : dimensions de la salle (enregistrées dans la session). */
void PlanView::showRoomMenu()
{
    juce::PopupMenu m;
    m.addItem (1, "Dimensions de la salle…"_u8);
    m.showMenuAsync (juce::PopupMenu::Options(), [this] (int r) {
        if (r != 1) return;
        auto& d = MapaDialog::create (this, "Dimensions de la salle"_u8, "En mètres ; la grille reste de 1 m."_u8);
        d.addTextEditor ("w", juce::String (ctx.room.widthM, 1), "Largeur (m)");
        d.addTextEditor ("h", juce::String (ctx.room.heightM, 1), "Profondeur (m)");
        d.addButton ("Appliquer", 1, true);
        d.addButton ("Annuler", 0);
        d.onResult = [this] (MapaDialog& dlg, int res) {
            if (res != 1) return;
            const float w = dlg.textEditorContents ("w").replaceCharacter (',', '.').getFloatValue();
            const float h = dlg.textEditorContents ("h").replaceCharacter (',', '.').getFloatValue();
            if (w < 2.0f || w > 200.0f || h < 2.0f || h > 200.0f) return;
            ctx.room.widthM = w;
            ctx.room.heightM = h;
            ctx.nodes.markDirty();
            repaint();
        };
        d.show();
    });
}
