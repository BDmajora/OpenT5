// World at War effect import.

#include "t4_convert_internal.h"

#include <cstdlib>
#include <cstring>

#include <gfx_d3d/fxprimitives.h>
#include <gfx_d3d/r_dvars.h>
#include <gfx_d3d/r_image.h>
#include <gfx_d3d/r_image_load_obj.h>
#include <gfx_d3d/r_material.h>
#include <gfx_d3d/r_utils.h>
#include <universal/com_files.h>
#include <universal/com_pack.h>
#include <qcommon/common.h>

namespace t4conv
{
namespace
{
FxEffectDefRef EffectRef(Conv &c, const t4::FxEffectDefRef &src)
{
    FxEffectDefRef ref{};
    if (const char *name = c.NameOf(src.name))
    {
        const auto *entry = DB_FindXAssetEntry(ASSET_TYPE_FX, name);
        if (!entry || !entry->entry.zoneIndex)
            c.pendingDefaults.emplace_back(ASSET_TYPE_FX, name);
        ref.handle = Conv::FindOrDefault(ASSET_TYPE_FX, name).fx;
    }
    return ref;
}

// Some shared smoke images retain their names across engines but have different
// tile layouts. Keep the imported frame indices and use the matching staged image.
Material *MatchSpriteAtlas(Conv &c, t4::T4Ptr<t4::Material> ref, Material *material, const t4::FxElemAtlas &atlas)
{
    const auto *source = c.Resolve(ref);
    if (!source || !material || material->textureCount != 1
        || !r_loadForRenderer || !r_loadForRenderer->current.enabled || atlas.colIndexBits > 4 || atlas.rowIndexBits > 4)
        return material;
    const unsigned int cols = 1u << atlas.colIndexBits;
    const unsigned int rows = 1u << atlas.rowIndexBits;
    const auto &texture = material->textureTable[0];
    if (atlas.entryCount <= 1 || texture.semantic == 11 || !texture.u.image || !texture.u.image->name)
        return material;
    const auto *sourceTexture = source->textureCount == 1 ? c.Resolve(source->textureTable) : nullptr;
    const auto *sourceImage = sourceTexture && sourceTexture->semantic != 11 ? c.Resolve(sourceTexture->u.image) : nullptr;
    const bool differentAspect = sourceImage && sourceImage->width && sourceImage->height
        && unsigned(sourceImage->width) * texture.u.image->height
            != unsigned(sourceImage->height) * texture.u.image->width;
    if (!differentAspect && cols == material->info.textureAtlasColumnCount && rows == material->info.textureAtlasRowCount)
        return material;
    const std::string key = std::string("t4/") + material->info.name + "/" + std::to_string(cols) + "x" + std::to_string(rows);
    if (auto *cached = c.FindInZone(ASSET_TYPE_MATERIAL, key.c_str()).material)
        return cached;

    const std::string imageKey = std::string("t4/fx/") + texture.u.image->name;
    auto *image = c.FindInZone(ASSET_TYPE_IMAGE, imageKey.c_str()).image;
    if (!image)
    {
        char filename[64];
        if (Com_sprintf(filename, sizeof(filename), "images/%s.iwi", texture.u.image->name) < 0
            || FS_FOpenT4ImageRead(filename, nullptr) < 0)
            return material;
        image = c.Alloc<GfxImage>();
        image->name = texture.u.image->name;
        image->category = IMG_CATEGORY_LOAD_FROM_FILE;
        image->noPicmip = true;
        if (!Image_LoadT4FromFile(image) || !image->texture.basemap)
            return material;
        image->name = c.CopyString(imageKey.c_str());
        image->hash = R_HashAssetName(image->name);
        image = c.Link(ASSET_TYPE_IMAGE, image, image->name).image;
    }

    auto *converted = c.Alloc<Material>();
    *converted = *material;
    converted->info.name = c.CopyString(key.c_str());
    converted->info.textureAtlasColumnCount = cols;
    converted->info.textureAtlasRowCount = rows;
    converted->textureTable = c.Alloc<MaterialTextureDef>();
    converted->textureTable[0] = texture;
    converted->textureTable[0].u.image = image;
    return c.Link(ASSET_TYPE_MATERIAL, converted, converted->info.name).material;
}

FxElemVisuals ConvertVisual(Conv &c, const t4::FxElemVisuals &src, const t4::FxElemDef &element)
{
    FxElemVisuals dst{};
    switch (element.elemType)
    {
    case 6:
        dst.model = c.Model(src.model);
        break;
    case 7:
    case 8:
        break;
    case 9:
        dst.soundName = c.Str(src.soundName);
        break;
    case 11:
        dst.effectDef = EffectRef(c, src.effectDef);
        break;
    default:
        dst.material = c.MaterialPtr(src.material);
        if (element.elemType <= 3 && !getenv("BO1_T4_EXPERIMENT_NOATLAS"))
            dst.material = MatchSpriteAtlas(c, src.material, dst.material, element.atlas);
        break;
    }
    return dst;
}

void ConvertElement(Conv &c, const t4::FxElemDef &src, FxElemDef &dst)
{
    static_assert(offsetof(FxElemDef, rotationAxis) == offsetof(t4::FxElemDef, gravity));
    static_assert(offsetof(FxElemDef, windInfluence) - offsetof(FxElemDef, gravity)
                  == offsetof(t4::FxElemDef, windInfluence) - offsetof(t4::FxElemDef, gravity));
    memcpy(&dst, &src, offsetof(FxElemDef, rotationAxis));
    memcpy(&dst.gravity, &src.gravity, offsetof(t4::FxElemDef, elemType) - offsetof(t4::FxElemDef, gravity));
    const float identity[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    dst.rotationAxis = Vec4PackQuat(identity);
    // The newer format inserts a line element immediately after the tail element.
    dst.elemType = src.elemType < 4 ? src.elemType : src.elemType + 1;
    dst.visualCount = src.visualCount;
    dst.velIntervalCount = src.velIntervalCount;
    dst.visStateIntervalCount = src.visStateIntervalCount;
    dst.velSamples = c.Same<FxElemVelStateSample>(src.velSamples);
    dst.visSamples = c.Same<FxElemVisStateSample>(src.visSamples);
    if (src.elemType == 10)
    {
        if (const auto *marks = c.Resolve(src.visuals.markArray))
        {
            dst.visuals.markArray = c.Alloc<FxElemMarkVisuals>(src.visualCount);
            for (unsigned int i = 0; i < src.visualCount; ++i)
                for (size_t j = 0; j < 2; ++j)
                    dst.visuals.markArray[i].materials[j] = c.MaterialPtr(marks[i].materials[j]);
        }
    }
    else if (src.visualCount > 1)
    {
        if (const auto *visuals = c.Resolve(src.visuals.array))
        {
            dst.visuals.array = c.Alloc<FxElemVisuals>(src.visualCount);
            for (unsigned int i = 0; i < src.visualCount; ++i)
                dst.visuals.array[i] = ConvertVisual(c, visuals[i], src);
        }
    }
    else if (src.visualCount == 1)
        dst.visuals.instance = ConvertVisual(c, src.visuals.instance, src);

    memcpy(dst.collMins, src.collMins, sizeof(dst.collMins));
    memcpy(dst.collMaxs, src.collMaxs, sizeof(dst.collMaxs));
    dst.effectOnImpact = EffectRef(c, src.effectOnImpact);
    dst.effectOnDeath = EffectRef(c, src.effectOnDeath);
    dst.effectEmitted = EffectRef(c, src.effectEmitted);
    dst.emitDist = {src.emitDist.base, src.emitDist.amplitude};
    dst.emitDistVariance = {src.emitDistVariance.base, src.emitDistVariance.amplitude};
    dst.sortOrder = src.sortOrder;
    dst.lightingFrac = src.lightingFrac;
    if (const auto *trail = c.Resolve(src.trailDef))
    {
        dst.trailDef = c.Alloc<FxTrailDef>();
        dst.trailDef->scrollTimeMsec = trail->scrollTimeMsec;
        dst.trailDef->repeatDist = trail->repeatDist;
        dst.trailDef->splitDist = trail->splitDist;
        dst.trailDef->vertCount = trail->vertCount;
        dst.trailDef->verts = c.Same<FxTrailVertex>(trail->verts);
        dst.trailDef->indCount = trail->indCount;
        dst.trailDef->inds = c.Resolve(trail->inds);
    }
    if (dst.elemType != 6)
        dst.u.billboard = {1.0f, 1.0f};
}
} // namespace

const FxEffectDef *Conv::Fx(t4::T4Ptr<t4::FxEffectDef> ptr)
{
    const auto *src = Resolve(ptr);
    if (!src)
        return nullptr;
    const char *name = Str(src->name);
    if (!name || !*name)
        return nullptr;
    if (const char *real = Placeholder(name))
    {
        pendingDefaults.emplace_back(ASSET_TYPE_FX, real);
        return FindOrDefault(ASSET_TYPE_FX, real).fx;
    }
    if (auto *existing = FindInZone(ASSET_TYPE_FX, name).fx)
        return existing;

    const auto *elements = Resolve(src->elemDefs);
    const int64_t count = static_cast<int64_t>(src->elemDefCountLooping) + src->elemDefCountOneShot
                          + src->elemDefCountEmission;
    if (src->elemDefCountLooping < 0 || src->elemDefCountOneShot < 0 || src->elemDefCountEmission < 0
        || count > (INT32_MAX - sizeof(FxEffectDef)) / sizeof(FxElemDef) || (count && !elements))
    {
        Warn("effect '%s' has invalid element data", name);
        return nullptr;
    }
    auto *dst = Alloc<FxEffectDef>();
    dst->name = name;
    dst->flags = static_cast<unsigned char>(src->flags) & ~4u; // the older asset has no effect bounds
    dst->efPriority = src->efPriority;
    dst->totalSize = static_cast<int>(sizeof(FxEffectDef) + count * sizeof(FxElemDef));
    dst->msecLoopingLife = src->msecLoopingLife;
    dst->elemDefCountLooping = src->elemDefCountLooping;
    dst->elemDefCountOneShot = src->elemDefCountOneShot;
    dst->elemDefCountEmission = src->elemDefCountEmission;
    auto *out = Alloc<FxElemDef>(static_cast<size_t>(count));
    dst->elemDefs = out;
    for (int i = 0; i < count; ++i)
        ConvertElement(*this, elements[i], out[i]);
    if (const char *only = getenv("BO1_T4_EXPERIMENT_FX_ONLY")) // diagnostics: "<effect substring>:<element index>"
        if (const char *colon = strrchr(only, ':'); colon && !strncmp(name, only, colon - only))
            for (int i = 0; i < count; ++i)
                if (i != atoi(colon + 1))
                    out[i].visualCount = 0;
    if (const char *watch = getenv("BO1_T4_FX_DUMP"); watch && strstr(name, watch))
        for (int i = 0; i < count; ++i)
        {
            const t4::FxElemDef &e = elements[i];
            const FxElemDef &o = out[i];
            const Material *m = o.visualCount == 1 && o.elemType <= 6 ? o.visuals.instance.material : nullptr;
            for (int t = 0; m && t < m->textureCount; ++t)
            {
                const auto &tex = m->textureTable[t];
                const GfxImage *img = tex.semantic != 11 ? tex.u.image : nullptr;
                Com_Printf(16, "t4 fx %s[%d]: tex %d sem %d image %s %dx%d atlas %dx%d elem atlas bits %d/%d entries %d flags 0x%x\n", name, i, t,
                           tex.semantic, img && img->name ? img->name : "-", img ? img->width : 0, img ? img->height : 0,
                           m->info.textureAtlasColumnCount, m->info.textureAtlasRowCount, e.atlas.colIndexBits, e.atlas.rowIndexBits,
                           e.atlas.entryCount, e.atlas.behavior);
            }
            Com_Printf(16, "t4 fx %s[%d]: type %d->%d flags 0x%08x vis %d mat %s spawnOrigin %g..%g %g..%g %g..%g angles %g/%g %g/%g %g/%g\n",
                       name, i, e.elemType, o.elemType, e.flags, e.visualCount, m && m->info.name ? m->info.name : "-",
                       e.spawnOrigin[0].base, e.spawnOrigin[0].amplitude, e.spawnOrigin[1].base, e.spawnOrigin[1].amplitude,
                       e.spawnOrigin[2].base, e.spawnOrigin[2].amplitude, e.spawnAngles[0].base, e.spawnAngles[0].amplitude,
                       e.spawnAngles[1].base, e.spawnAngles[1].amplitude, e.spawnAngles[2].base, e.spawnAngles[2].amplitude);
            if (const auto *vis = Resolve(e.visSamples))
                for (int k = 0; k <= e.visStateIntervalCount && k < 3; ++k)
                    Com_Printf(16, "t4 fx %s[%d]: vis[%d] size %g/%g amp %g/%g scale %g/%g rot %g/%g\n", name, i, k,
                               vis[k].base.size[0], vis[k].base.size[1], vis[k].amplitude.size[0], vis[k].amplitude.size[1],
                               vis[k].base.scale, vis[k].amplitude.scale, vis[k].base.rotationTotal, vis[k].amplitude.rotationTotal);
        }
    return Link(ASSET_TYPE_FX, dst, name).fx;
}
} // namespace t4conv
