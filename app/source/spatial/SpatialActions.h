#pragma once

#include <JuceHeader.h>

#include "core/AppContext.h"
#include "core/Text.h"
#include "files/AudioConvert.h"
#include "montage/Montage.h"
#include "spatial/SpatialRender.h"

/**
 * Passage d'une source spatiale dans le montage (plan 0.3, lot 5).
 *  - Voie A : rendu par oiseau (fond), fichiers ajoutés à la bibliothèque, une piste
 *    « Spatial · source » par oiseau portant son fichier.
 *  - Voie B : le même fichier sur une piste « Matrice · source » de chaque oiseau, clip
 *    marqué de la voie de matrice ; les gains partent ensuite en direct.
 * Les pistes sont retrouvées par leur nom : refaire l'opération remplace leurs clips.
 */
namespace SpatialActions
{
inline juce::String trackName (const SpatialSource& s)
{
    return (s.mode == SpatialSource::Matrix ? "Matrice · "_u8 : "Spatial · "_u8) + s.name;
}

/** Remplace, sur chaque oiseau donné, la piste de la source par un clip (fichier propre à l'oiseau). */
inline bool place (AppContext& ctx, const SpatialSource& src, const std::vector<std::pair<juce::String, juce::String>>& fileByBird,
                   juce::int64 frames, juce::String& refusal)
{
    if (ctx.montage == nullptr) return false;
    const auto name = trackName (src);
    const int matrix = src.mode == SpatialSource::Matrix ? src.matrixChannel : -1;
    const bool ok = ctx.montage->edit ("Source « "_u8 + src.name + " » dans le montage"_u8, [&] (Montage::State& s) {
        for (const auto& [mac, file] : fileByBird)
        {
            MontageTrack* t = nullptr;
            for (auto& tr : s.tracks)
                if (tr.role == mac && tr.name == name) t = &tr;
            if (t == nullptr)
            {
                s.tracks.push_back ({ mac, name, false, {} });
                t = &s.tracks.back();
            }
            t->clips.clear();
            MontageClip c;
            c.id = s.nextId++;
            c.file = file;
            c.startUs = src.startUs;
            c.len = frames;
            c.matrix = matrix;
            t->clips.push_back (c);
        }
    });
    if (! ok) refusal = ctx.montage->lastRefusal();
    return ok;
}

/** Oiseaux pris en compte : tous ceux de la session, à leur place sur le plan. */
inline std::vector<SpatialRender::Speaker> speakers (AppContext& ctx)
{
    std::vector<SpatialRender::Speaker> v;
    for (const auto& n : ctx.nodes.snapshot())
        v.push_back ({ n.mac, n.displayName(), { n.x, n.y } });
    return v;
}

inline const FileSyncService::LibraryItem* libraryItem (const std::vector<FileSyncService::LibraryItem>& lib, const juce::String& name)
{
    for (const auto& i : lib)
        if (i.name == name) return &i;
    return nullptr;
}

/** Voie B : même fichier sur tous les oiseaux, voie de matrice. */
inline void placeMatrix (AppContext& ctx, const SpatialSource& src)
{
    const auto lib = ctx.files.library();
    const auto* item = libraryItem (lib, src.file);
    if (item == nullptr) { ctx.nodes.log ("Source « "_u8 + src.name + " » : choisir d'abord un fichier de la bibliothèque (Réglages…)"_u8); return; }
    std::vector<std::pair<juce::String, juce::String>> files;
    for (const auto& sp : speakers (ctx)) files.emplace_back (sp.mac, src.file);
    juce::String why;
    if (place (ctx, src, files, item->frames, why))
        ctx.nodes.log ("Source « "_u8 + src.name + " » placée sur "_u8 + juce::String ((int) files.size())
                       + " oiseaux (matrice, voie "_u8 + juce::String (src.matrixChannel + 1) + ") ; « Synchroniser » envoie le fichier"_u8);
    else
        ctx.nodes.log (why);
}

/** Voie A : rendu en fond, puis placement. */
inline void renderToMontage (AppContext& ctx, const SpatialSource& src)
{
    const auto lib = ctx.files.library();
    const auto* item = libraryItem (lib, src.file);
    if (item == nullptr) { ctx.nodes.log ("Source « "_u8 + src.name + " » : choisir d'abord un fichier de la bibliothèque (Réglages…)"_u8); return; }
    const auto file = item->file;
    const auto sp = speakers (ctx);
    ctx.nodes.log ("Source « "_u8 + src.name + " » : rendu pour "_u8 + juce::String ((int) sp.size()) + " oiseaux…"_u8);
    auto* c = &ctx;
    juce::Thread::launch ([c, src, file, sp] {
        const auto res = SpatialRender::render (src, file, sp, AudioConvert::libraryFolder().getChildFile ("spatial"));
        juce::MessageManager::callAsync ([c, src, res] {
            if (res.error.isNotEmpty()) { c->nodes.log ("Rendu de « "_u8 + src.name + " » : "_u8 + res.error); return; }
            juce::Array<juce::File> list;
            std::vector<std::pair<juce::String, juce::String>> files;
            for (const auto& [mac, f] : res.files) { list.add (f); files.emplace_back (mac, f.getFileName()); }
            for (const auto& e : c->files.addFiles (list)) c->nodes.log (e);
            juce::String why;
            if (place (*c, src, files, res.frames, why))
                c->nodes.log ("Source « "_u8 + src.name + " » rendue et placée dans le montage ; « Synchroniser » envoie les fichiers"_u8);
            else
                c->nodes.log (why);
        });
    });
}
} // namespace SpatialActions
