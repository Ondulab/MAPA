#include "ui/PlanView.h"

#include "stream/StreamSender.h"
#include "spatial/SpatialActions.h"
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

    // sources spatiales : trajectoire, position (suivie pendant la lecture), nom
    for (const auto& src : sourceSnapshot())
    {
        const auto col = src.mode == SpatialSource::Matrix ? kCyan : src.mode == SpatialSource::Live ? kAmber : kHandle;
        if (src.path.size() > 1)
        {
            juce::Path path;
            path.startNewSubPath (toScreen (src.path[0].x, src.path[0].y));
            for (size_t k = 1; k < src.path.size(); ++k) path.lineTo (toScreen (src.path[k].x, src.path[k].y));
            juce::Path dashed;
            const float dash[] = { 6.0f, 5.0f };
            juce::PathStrokeType (1.5f).createDashedStroke (dashed, path, dash, 2);
            g.setColour (col.withAlpha (.75f));
            g.fillPath (dashed);
        }
        const auto p = toScreen (src.at.x, src.at.y);
        g.setColour (col.withAlpha (.18f));
        g.fillEllipse (juce::Rectangle<float> (90, 90).withCentre (p));
        const auto box = juce::Rectangle<float> (24, 24).withCentre (p);
        g.setColour (col);
        g.fillRoundedRectangle (box, 3.0f);
        g.setColour (juce::Colours::black);
        g.setFont (monoFont (kFontSmall));
        g.drawText ("S" + juce::String ((int) src.id), box, juce::Justification::centred);
        g.setColour (col);
        g.setFont (juce::FontOptions (kFontSmall, juce::Font::bold));
        g.drawText (src.mode == SpatialSource::Live && ctx.stream != nullptr && ctx.stream->isRunning() ? "● "_u8 + src.name + " · direct"
                                                                                                        : src.name,
                    juce::Rectangle<float> (200, 14).withCentre (p.translated (0, -22)), juce::Justification::centred);
    }
    if (drawingSource != 0)
    {
        g.setColour (kHandle);
        for (size_t k = 1; k < drawPoints.size(); ++k)
            g.drawLine (juce::Line<float> (toScreen (drawPoints[k - 1].x, drawPoints[k - 1].y), toScreen (drawPoints[k].x, drawPoints[k].y)), 2.0f);
        g.setFont (juce::FontOptions (kFontLabel, juce::Font::bold));
        g.drawText ("Tracez la trajectoire en glissant ; elle couvre toute la durée du fichier"_u8, r.toNearestInt().removeFromTop (24),
                    juce::Justification::centred);
    }

    if (snap.empty())
        EmptyState::draw (g, r.toNearestInt(), "Aucun oiseau"_u8, "Allumez un oiseau sur le réseau Wi-Fi : il apparaît ici."_u8);
}

std::vector<PlanView::SourceSnap> PlanView::sourceSnapshot() const
{
    std::vector<SourceSnap> v;
    if (ctx.spatial == nullptr) return v;
    const auto t = ctx.nodes.piecePositionUs();
    const bool moving = ctx.nodes.transport().state != NodeManager::Transport::Stop;
    for (const auto& s : ctx.spatial->sources)
    {
        SourceSnap ss { s.id, s.name, s.mode, s.positionAt (moving ? t - s.startUs : 0), {} };
        for (const auto& k : s.path) ss.path.push_back ({ k.x, k.y });
        v.push_back (ss);
    }
    return v;
}

uint32_t PlanView::sourceAt (juce::Point<float> p) const
{
    for (const auto& s : sourceSnapshot())
        if (toScreen (s.at.x, s.at.y).getDistanceFrom (p) <= 16.0f) return s.id;
    return 0;
}

void PlanView::showSourceMenu (uint32_t id)
{
    if (ctx.spatial == nullptr) return;
    auto* src = ctx.spatial->find (id);
    if (src == nullptr) return;
    juce::PopupMenu m;
    m.addSectionHeader ("S"_u8 + juce::String ((int) id) + " · " + src->name);
    m.addItem (1, "Réglages…"_u8);
    m.addItem (2, "Tracer la trajectoire"_u8);
    m.addItem (3, "Effacer la trajectoire"_u8, ! src->path.empty());
    m.addSeparator();
    m.addItem (4, "Rendre dans le montage (un fichier par oiseau)"_u8, src->mode == SpatialSource::Render);
    m.addItem (5, "Placer dans le montage (matrice, en direct)"_u8, src->mode == SpatialSource::Matrix);
    if (src->mode == SpatialSource::Live && ctx.stream != nullptr)
    {
        m.addItem (7, ctx.stream->isRunning() ? "Arrêter le direct"_u8 : "Démarrer le direct (latence 150 ms)"_u8);
        m.addItem (8, "Écoute en régie retardée (150 + "_u8 + juce::String (ctx.spatial->monitorExtraMs) + " ms)", true, ctx.spatial->monitor);
        m.addItem (9, "Décalage de l'écoute en régie…"_u8);
    }
    m.addSeparator();
    m.addItem (6, "Supprimer la source"_u8);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(), [this, id] (int r) {
        auto* s = ctx.spatial != nullptr ? ctx.spatial->find (id) : nullptr;
        if (s == nullptr) return;
        if (r == 1) editSource (id);
        if (r == 2) { drawingSource = id; drawPoints.clear(); repaint(); }
        if (r == 3) { s->path.clear(); ctx.spatial->changed(); }
        if (r == 4) SpatialActions::renderToMontage (ctx, *s);
        if (r == 5) SpatialActions::placeMatrix (ctx, *s);
        if (r == 6) ctx.spatial->remove (id);
        if (r == 7) toggleLive();
        if (r == 8) { ctx.spatial->monitor = ! ctx.spatial->monitor; ctx.spatial->changed(); }
        if (r == 9)
            MapaDialog::input (this, "Écoute en régie"_u8,
                               "Le direct sort aussi sur la carte son du Mac, retardé de 150 ms (latence du flux) plus ce décalage : "
                               "le temps du son des oiseaux jusqu'à la régie (≈ 3 ms par mètre). 0 à 500 ms. "
                               "Casque conseillé : sur des enceintes, un micro reprendrait sa propre sortie."_u8,
                               "Décalage (ms)"_u8, juce::String (ctx.spatial->monitorExtraMs), "Appliquer", [this] (const juce::String& v) {
                                   if (ctx.spatial == nullptr) return;
                                   ctx.spatial->monitorExtraMs = juce::jlimit (0, 500, v.trim().getIntValue());
                                   ctx.spatial->changed();
                               });
        repaint();
    });
}

void PlanView::toggleLive()
{
    if (ctx.stream == nullptr || ctx.spatial == nullptr) return;
    if (ctx.stream->isRunning())
    {
        ctx.stream->stop();
        ctx.nodes.log ("Direct arrêté"_u8);
        repaint();
        return;
    }
    const auto live = ctx.spatial->liveSources();
    std::array<int, StreamSender::kSources> channels;
    channels.fill (-1);
    for (size_t k = 0; k < live.size(); ++k) channels[k] = live[k]->inputChannel;
    ctx.stream->setSourceChannels (channels);
    const auto err = ctx.stream->start (150);
    if (err.isNotEmpty())
    {
        MapaDialog::info (this, "Direct impossible"_u8, "L'entrée audio du Mac ne s'ouvre pas : "_u8 + err);
        return;
    }
    juce::String missing;
    for (const auto* s : live)
        if (s->inputChannel >= ctx.stream->inputChannels()) missing << " S" << (int) s->id;
    ctx.nodes.log ("Direct : « "_u8 + ctx.stream->inputName() + " », "_u8 + juce::String (ctx.stream->inputChannels())
                   + " canaux, "_u8 + juce::String ((int) live.size()) + " source(s), latence 150 ms"_u8
                   + (missing.isNotEmpty() ? " ; canal absent pour"_u8 + missing : juce::String()));
    repaint();
}

void PlanView::editSource (uint32_t id)
{
    auto* src = ctx.spatial != nullptr ? ctx.spatial->find (id) : nullptr;
    if (src == nullptr) return;
    auto& d = MapaDialog::create (this, "Source « "_u8 + src->name + " »"_u8,
                                  src->mode == SpatialSource::Live ? "Diffusée en direct depuis une entrée audio du Mac."_u8
                                  : src->mode == SpatialSource::Matrix ? "Le même fichier joue sur tous les oiseaux ; seuls les gains voyagent."_u8
                                                                        : "Le Mac rend un fichier par oiseau, joué en local."_u8);
    d.addTextEditor ("name", src->name, "Nom");
    if (src->mode != SpatialSource::Live) d.addTextEditor ("file", src->file, "Fichier de la bibliothèque"_u8);
    else d.addTextEditor ("input", juce::String (src->inputChannel + 1), "Canal d'entrée du Mac"_u8);
    d.addTextEditor ("start", juce::String ((double) src->startUs * 1e-6, 1).replaceCharacter ('.', ','), "Départ dans la pièce (s)"_u8);
    d.addTextEditor ("rolloff", juce::String (src->rolloffDb, 1).replaceCharacter ('.', ','), "Atténuation par doublement de distance (dB)"_u8);
    d.addTextEditor ("blur", juce::String (src->blurM, 1).replaceCharacter ('.', ','), "Flou spatial (m)"_u8);
    if (src->mode == SpatialSource::Matrix) d.addTextEditor ("channel", juce::String (src->matrixChannel + 1), "Voie de matrice (1 à 4)"_u8);
    d.addButton ("Appliquer", 1, true);
    d.addButton ("Annuler", 0);
    d.onResult = [this, id] (MapaDialog& dlg, int res) {
        auto* s = ctx.spatial != nullptr ? ctx.spatial->find (id) : nullptr;
        if (res != 1 || s == nullptr) return;
        auto num = [&dlg] (const char* key) { return dlg.textEditorContents (key).replaceCharacter (',', '.').getDoubleValue(); };
        if (dlg.textEditorContents ("name").trim().isNotEmpty()) s->name = dlg.textEditorContents ("name").trim().substring (0, 40);
        if (s->mode != SpatialSource::Live)
        {
            const auto f = dlg.textEditorContents ("file").trim();
            bool known = f.isEmpty();
            for (const auto& item : ctx.files.library()) known |= item.name == f;
            if (known) s->file = f;
            else ctx.nodes.log ("Source : « "_u8 + f + " » n'est pas dans la bibliothèque (onglet Oiseaux)"_u8);
        }
        else s->inputChannel = juce::jlimit (0, 63, (int) num ("input") - 1);
        s->startUs = (juce::int64) (juce::jmax (0.0, num ("start")) * 1e6);
        s->rolloffDb = juce::jlimit (1.0f, 24.0f, (float) num ("rolloff"));
        s->blurM = juce::jlimit (0.0f, 10.0f, (float) num ("blur"));
        if (s->mode == SpatialSource::Matrix) s->matrixChannel = juce::jlimit (0, 3, (int) num ("channel") - 1);
        ctx.spatial->changed();
        repaint();
    };
    d.show();
}

void PlanView::mouseDown (const juce::MouseEvent& e)
{
    if (drawingSource != 0)
    {
        drawPoints = { toRoom (e.position) };
        return;
    }
    if (const auto sid = sourceAt (e.position); sid != 0)
    {
        if (e.mods.isPopupMenu()) { showSourceMenu (sid); return; }
        dragSource = sid;
        if (auto* s = ctx.spatial->find (sid))
        {
            sourceDragOffset = toScreen (s->x, s->y) - e.position;
            sourceDragStartRoom = { s->x, s->y };
        }
        return;
    }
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
    if (drawingSource != 0)
    {
        const auto p = toRoom (e.position);
        if (drawPoints.empty() || drawPoints.back().getDistanceFrom (p) > 0.15f) drawPoints.push_back (p);
        repaint();
        return;
    }
    if (dragSource != 0)
    {
        if (auto* s = ctx.spatial->find (dragSource))
        {
            const auto pm = toRoom (e.position + sourceDragOffset);
            const auto d = pm - juce::Point<float> (s->x, s->y);
            s->x = pm.x;
            s->y = pm.y;
            for (auto& k : s->path) { k.x += d.x; k.y += d.y; } // la trajectoire suit
            ctx.spatial->changed();
        }
        repaint();
        return;
    }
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

void PlanView::mouseUp (const juce::MouseEvent&)
{
    dragMac.clear();
    dragSource = 0;
    if (drawingSource == 0) return;
    // trajectoire : la durée du fichier (30 s par défaut) répartie selon la distance parcourue
    if (auto* s = ctx.spatial->find (drawingSource); s != nullptr && drawPoints.size() > 1)
    {
        juce::int64 duration = 30000000;
        for (const auto& item : ctx.files.library())
            if (item.name == s->file && item.frames > 0) duration = item.frames * 1000000 / 48000;
        double total = 0;
        for (size_t k = 1; k < drawPoints.size(); ++k) total += drawPoints[k].getDistanceFrom (drawPoints[k - 1]);
        s->path.clear();
        double run = 0;
        for (size_t k = 0; k < drawPoints.size(); ++k)
        {
            if (k > 0) run += drawPoints[k].getDistanceFrom (drawPoints[k - 1]);
            s->path.push_back ({ (juce::int64) (total > 0 ? run / total * (double) duration : 0), drawPoints[k].x, drawPoints[k].y });
        }
        s->x = drawPoints.front().x;
        s->y = drawPoints.front().y;
        ctx.spatial->changed();
        ctx.nodes.log ("Source « "_u8 + s->name + " » : trajectoire de "_u8 + juce::String (total, 1) + " m sur "_u8
                       + juce::String ((double) duration * 1e-6, 1) + " s"_u8);
    }
    drawingSource = 0;
    drawPoints.clear();
    repaint();
}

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
    juce::PopupMenu m, sources;
    m.addItem (1, "Dimensions de la salle…"_u8);
    sources.addItem (10, "Rendue (un fichier par oiseau, le plus sûr)"_u8);
    sources.addItem (11, "Matrice (même fichier partout, déplacement en direct)"_u8);
    sources.addItem (12, "Direct (entrée audio du Mac, streaming)"_u8);
    m.addSubMenu ("Nouvelle source spatiale"_u8, sources, ctx.spatial != nullptr);
    const auto at = toRoom (getMouseXYRelative().toFloat());
    m.showMenuAsync (juce::PopupMenu::Options(), [this, at] (int r) {
        if (r >= 10 && r <= 12 && ctx.spatial != nullptr)
        {
            auto& s = ctx.spatial->add ("Source " + juce::String ((int) ctx.spatial->sources.size() + 1), r - 10);
            s.x = at.x;
            s.y = at.y;
            s.matrixChannel = (int) (ctx.spatial->sources.size() - 1) % 4;
            editSource (s.id);
            repaint();
            return;
        }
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
