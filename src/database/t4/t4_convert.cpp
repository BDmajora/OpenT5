// mod (T4 maps): World at War zone -> engine assets. See t4_convert.h.
//
// t4::Zone keeps every streamed block, so converted assets point into it (strings, vertex and index data, pixel
// data) and it lives until the engine zone is unloaded. Each converted asset is linked with DB_AddXAsset, which
// copies the struct into the asset pool and returns the linked copy: that copy is what other assets point to.

#include "t4_convert.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <climits>
#include <cstdarg>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// the engine's own zlib (src/zlib) when built into it: the system header's inflateInit would not match that library
#if __has_include(<zlib/zlib.h>)
#include <zlib/zlib.h>
#else
#include <zlib.h>
#endif

#include "t4_zone.h"

#include <database/database.h>
#include <database/db_registry.h>
#include <gfx_d3d/r_dvars.h>
#include <gfx_d3d/r_font.h>
#include <gfx_d3d/rb_resource.h>
#include <gfx_d3d/r_image.h>
#include <gfx_d3d/r_image_load_common.h>
#include <gfx_d3d/r_image_load_obj.h>
#include <gfx_d3d/r_material.h>
#include <gfx_d3d/r_material_load_obj.h>
#include <gfx_d3d/r_utils.h>
#include <qcommon/cm_load_obj.h>
#include <qcommon/com_custommaps.h>
#include <qcommon/common.h>
#include <win32/win_shared.h>
#include <win32/win_common.h>
#include <win32/win_localize.h>
#include <stringed/stringed_hooks.h>
#include <universal/com_files.h>
#include <universal/com_stringtable.h>
#include <universal/com_stringtable_obj.h>

#include "t4_convert_internal.h"

extern const char *g_defaultAssetName[43];

namespace t4conv
{
int NextMemoKind()
{
    static int next;
    return ++next;
}

std::unordered_map<unsigned int, std::unique_ptr<ZoneStore>> g_stores;
static std::atomic<bool> g_legacyZonesLoaded{false};
static std::atomic<const GfxWorld *> g_importedWorld{nullptr};

// ---------------------------------------------------------------------------------------------------------------
// shared helpers

void Conv::Warn(const char *fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (++warnings <= 200)
        Com_PrintWarning(10, "t4: %s: %s\n", zoneName, buf);
}

void *Conv::AllocRaw(size_t bytes)
{
    if (!bytes)
        bytes = 1;
    auto block = std::make_unique<uint8_t[]>(bytes + 16);
    memset(block.get(), 0, bytes + 16);
    // 16-byte aligned (SIMD loads of vectors in some engine structs)
    uint8_t *p = block.get();
    p += (16 - ((uintptr_t)p & 15)) & 15;
    store->allocs.push_back(std::move(block));
    return p;
}

const char *Conv::CopyString(const char *s)
{
    const size_t n = strlen(s) + 1;
    char *d = Alloc<char>(n);
    memcpy(d, s, n);
    return d;
}

const char *Conv::Placeholder(const char *name)
{
    return name && name[0] == ',' ? name + 1 : nullptr;
}

XAssetHeader Conv::FindExisting(XAssetType type, const char *name)
{
    XAssetHeader header;
    if (!name || !*name)
        return header;
    if (XAssetEntryPoolEntry *entry = DB_FindXAssetEntry(type, name))
        header = entry->entry.asset.header;
    return header;
}

XAssetHeader Conv::FindOrDefault(XAssetType type, const char *name, const char *fallbackName)
{
    XAssetHeader header = FindExisting(type, name);
    if (header.data)
        return header;
    const char *def = g_defaultAssetName[type];
    if (!def || !*def || !name || !*name)
        return header;
    // a default entry under this name, as DB_FindXAssetHeader makes for a missing asset: an asset of the name that
    // a later zone, or this zone further on (world materials are placeholders first, defined inline by the world),
    // links replaces it in place, so whatever points at it now sees the real one
    Sys_EnterCriticalSection(CRITSECT_DBHASH);
    const XAssetHeader fallback = FindExisting(type, fallbackName);
    XAssetEntry *entry = DB_CreateDefaultEntry(type, name, fallback);
    Sys_LeaveCriticalSection(CRITSECT_DBHASH);
    return entry ? entry->asset.header : header;
}

std::string AssetNameKey(std::string_view name)
{
    std::string key(name);
    for (char &ch : key)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return key;
}

XAssetHeader Conv::FindInZone(XAssetType type, const char *name) const
{
    const auto &entries = linkedAssets[type];
    const auto it = entries.find(AssetNameKey(name));
    return it == entries.end() ? XAssetHeader{} : it->second;
}

XAssetHeader Conv::Link(XAssetType type, void *asset, const char *name)
{
    auto &entries = linkedAssets[type];
    const auto [it, inserted] = entries.try_emplace(AssetNameKey(name));
    if (!inserted)
        return it->second;

    if (dependenciesOnly)
    {
        const auto *existing = DB_FindXAssetEntry(type, name);
        if (existing && existing->entry.zoneIndex)
            return it->second = existing->entry.asset.header;
    }

    // a type without a default asset cannot override another zone's asset of the same name (DB_LinkXAssetEntry
    // drops to the menu): keep the one already loaded
    const char *def = g_defaultAssetName[type];
    const bool overridable = (def && *def) || type == ASSET_TYPE_RAWFILE || type == ASSET_TYPE_MAP_ENTS;
    if (!overridable)
    {
        XAssetHeader existing = FindExisting(type, name);
        if (existing.data)
            return it->second = existing;
    }
    ++linked;
    return it->second = DB_AddXAsset(type, XAssetHeader(asset));
}

// ---------------------------------------------------------------------------------------------------------------
// raw files, string tables, localized strings, map entities

static RawFile *ConvertRawFileText(Conv &c, const char *name, const char *text, int len);

static RawFile *ConvertRawFile(Conv &c, t4::RawFile *src)
{
    const char *name = c.Str(src->name);
    if (!I_stricmp(name, "mp/playeranimtypes.txt"))
        name = "t4compat/playeranimtypes.txt";
    if (!I_stricmp(name, "animtrees/generic_human.atr"))
        name = "t4compat/generic_human.atr";
    return ConvertRawFileText(c, name, c.Str(src->buffer), src->len);
}

static RawFile *ConvertRawFileText(Conv &c, const char *name, const char *text, int len)
{
    auto *dst = c.Alloc<::RawFile>();
    dst->name = name;
    const char *ext = strrchr(name, '.');
    if (ext && (!I_stricmp(ext, ".gsc") || !I_stricmp(ext, ".csc")))
    {
        // scripts are stored compressed: text size, compressed size, zlib stream (cscr_compression.h)
        const uLong textBytes = (uLong)strlen(text);
        uLongf packed = compressBound(textBytes);
        auto *buffer = c.Alloc<unsigned char>(8 + packed + 1);
        if (compress2(buffer + 8, &packed, (const Bytef *)text, textBytes, Z_BEST_SPEED) != Z_OK)
        {
            c.Warn("could not compress script '%s'", name);
            return nullptr;
        }
        const uint32_t header[2] = {(uint32_t)textBytes, (uint32_t)packed};
        memcpy(buffer, header, sizeof(header));
        dst->len = (int)(8 + packed);
        dst->buffer = (const char *)buffer;
    }
    else
    {
        dst->len = len;
        dst->buffer = text ? text : "";
    }
    return (::RawFile *)c.Link(ASSET_TYPE_RAWFILE, dst, name).rawfile;
}

static StringTable *s_sortTable;
static int CompareCells(const void *a, const void *b)
{
    const int ia = *(const unsigned short *)a;
    const int ib = *(const unsigned short *)b;
    const int ha = s_sortTable->values[ia].hash;
    const int hb = s_sortTable->values[ib].hash;
    if (ha == hb)
        return ia % s_sortTable->columnCount - ib % s_sortTable->columnCount;
    return ha < hb ? -1 : 1;
}

static StringTable *ConvertStringTable(Conv &c, t4::StringTable *src)
{
    auto *dst = c.Alloc<::StringTable>();
    dst->name = c.Str(src->name);
    dst->columnCount = src->columnCount;
    dst->rowCount = src->rowCount;
    const int count = src->columnCount * src->rowCount;
    auto *cells = c.Resolve(src->values);
    dst->values = c.Alloc<StringTableCell>(count);
    dst->cellIndex = c.Alloc<__int16>(count);
    for (int i = 0; i < count; ++i)
    {
        const char *s = cells ? c.Str(cells[i].string) : "";
        dst->values[i].string = s ? s : "";
        dst->values[i].hash = StringTable_HashString(dst->values[i].string);
        dst->cellIndex[i] = (__int16)i;
    }
    if (count > 1)
    {
        s_sortTable = dst;
        qsort(dst->cellIndex, count, sizeof(*dst->cellIndex), CompareCells);
        s_sortTable = nullptr;
    }
    return c.Link(ASSET_TYPE_STRINGTABLE, dst, dst->name).stringTable;
}

static void ConvertLocalize(Conv &c, t4::LocalizeEntry *src)
{
    auto *dst = c.Alloc<::LocalizeEntry>();
    dst->name = c.Str(src->name);
    dst->value = c.Str(src->value);
    if (!dst->value)
        dst->value = "";
    c.Link(ASSET_TYPE_LOCALIZE_ENTRY, dst, dst->name);
}

static void ConvertFont(Conv &c, const t4::Font_s &src)
{
    const char *name = c.Str(src.fontName);
    if (!name || !*name || Conv::Placeholder(name))
        return;

    const auto *glyphs = c.Resolve(src.glyphs);
    if (!glyphs || src.pixelHeight <= 0 || src.glyphCount <= 0 || src.glyphCount > 65536)
    {
        c.Warn("font '%s' has an incomplete glyph table", name);
        return;
    }
    Material *material = c.MaterialPtr(src.material);
    if (!material)
    {
        c.Warn("font '%s' has no material", name);
        return;
    }
    auto *font = c.Alloc<Font_s>();
    font->fontName = name;
    font->pixelHeight = src.pixelHeight;
    font->material = material;
    font->glowMaterial = c.MaterialPtr(src.glowMaterial);
    if (!font->glowMaterial)
        font->glowMaterial = material;
    // The renderer indexes ASCII directly and binary-searches the remaining glyphs.
    constexpr int firstAscii = 32;
    constexpr int endAscii = 128;
    constexpr int asciiCount = endAscii - firstAscii;
    const auto isAscii = [](const t4::Glyph &glyph) { return glyph.letter >= firstAscii && glyph.letter < endAscii; };
    const auto *end = glyphs + src.glyphCount;
    const auto *fallback = std::find_if(glyphs, end, [](const t4::Glyph &glyph) { return glyph.letter == '.'; });
    if (fallback == end)
        fallback = glyphs;

    static_assert(sizeof(Glyph) == sizeof(t4::Glyph) && offsetof(Glyph, s0) == offsetof(t4::Glyph, s0));
    font->glyphCount = asciiCount + src.glyphCount - static_cast<int>(std::count_if(glyphs, end, isAscii));
    font->glyphs = c.Alloc<Glyph>(font->glyphCount);
    for (int i = 0; i < asciiCount; ++i)
    {
        memcpy(&font->glyphs[i], fallback, sizeof(Glyph));
        font->glyphs[i].letter = static_cast<uint16_t>(firstAscii + i);
    }
    int extra = asciiCount;
    for (const auto *glyph = glyphs; glyph != end; ++glyph)
    {
        const int index = isAscii(*glyph) ? glyph->letter - firstAscii : extra++;
        memcpy(&font->glyphs[index], glyph, sizeof(Glyph));
    }
    std::sort(font->glyphs + asciiCount, font->glyphs + font->glyphCount,
        [](const Glyph &a, const Glyph &b) { return a.letter < b.letter; });
    c.Link(ASSET_TYPE_FONT, font, name);
}

::MapEnts *Conv::MapEntsPtr(t4::T4Ptr<t4::MapEnts> ptr)
{
    if (!ptr.v)
        return nullptr;
    if (void *done = Memo<::MapEnts>(ptr.v))
        return (::MapEnts *)done;
    t4::MapEnts *src = Resolve(ptr);
    if (!src)
        return nullptr;
    auto *dst = Alloc<::MapEnts>();
    dst->name = Str(src->name);
    dst->entityString = (char *)Str(src->entityString);
    dst->numEntityChars = src->numEntityChars;
    return Remember<::MapEnts>(ptr.v, Link(ASSET_TYPE_MAP_ENTS, dst, dst->name).mapEnts);
}

// ---------------------------------------------------------------------------------------------------------------
// images

static const char *ImageFallbackName(int semantic, const char *name)
{
    // Match the renderer's fallback for unavailable normal and specular maps.
    // The generic white asset is an invalid normal and gives packed specular maps full intensity.
    if (semantic == 5)
        return "$identitynormalmap";
    if (semantic == 8)
        return "$black";
    // Missing effect masks otherwise draw the entire sprite or decal as a solid quad.
    if (!I_strnicmp(name, "fxt_", 4) || !I_stricmp(name, "fx_decal_zombie_crater_dirt"))
        return "$blacktransparent";
    return nullptr;
}

namespace
{
// World at War's own copy of images/<name>.iwi (version 6: width and height are 16-bit values at offset 6).
bool T4ImageFileSize(const char *name, int *width, int *height)
{
    char filename[128];
    if (!r_loadForRenderer || !r_loadForRenderer->current.enabled || getenv("BO1_T4_PREFER_ENGINE_IMAGES")
        || Com_sprintf(filename, sizeof(filename), "images/%s.iwi", name) <= 0)
        return false;
    int handle = 0;
    if (FS_FOpenT4ImageRead(filename, &handle) < 12 || !handle)
    {
        if (handle)
            FS_FCloseFile(handle);
        return false;
    }
    unsigned char header[12] = {};
    const bool ok = FS_Read(header, sizeof(header), handle) == sizeof(header) && !memcmp(header, "IWi", 3) && header[3] == 6;
    FS_FCloseFile(handle);
    if (!ok)
        return false;
    *width = header[6] | (header[7] << 8);
    *height = header[8] | (header[9] << 8);
    return true;
}

// Whether World at War's picture should replace the engine's image of this name for WaW materials: only when the
// engine has none, or its picture has other dimensions (a different image under a shared name, e.g. fxt_smk_gen:
// 256x256 2x2 tiles in WaW, 512x256 in the engine). Same-sized pictures are the same asset, and keeping the
// engine's keeps engine assets that share a material name working (gamefonts_pc glyph tables).
bool PreferT4ImageFile(const char *name, bool keepEngineImages)
{
    if (keepEngineImages)
        return false;
    int width = 0, height = 0;
    if (!T4ImageFileSize(name, &width, &height))
        return false;
    const auto *engine = DB_FindXAssetEntry(ASSET_TYPE_IMAGE, name);
    if (!engine || !engine->entry.zoneIndex || T4_IsZone(engine->entry.zoneIndex) || !engine->entry.asset.header.image)
        return true;
    const GfxImage *image = engine->entry.asset.header.image;
    return image->width != width || image->height != height;
}

void LogT4Image(const GfxImage *image)
{
    if (getenv("BO1_T4_IMAGE_LOG") && image)
        Com_Printf(16, "t4: image %s from World at War files (%dx%d)\n", image->name, image->width, image->height);
}
} // namespace

GfxImage *Conv::Image(t4::T4Ptr<t4::GfxImage> ptr, int textureSemantic)
{
    if (!ptr.v)
        return nullptr;
    if (void *done = Memo<GfxImage>(ptr.v))
        return (GfxImage *)done;
    t4::GfxImage *src = Resolve(ptr);
    if (!src)
        return nullptr;
    const char *name = Str(src->name);
    if (!name || !*name)
        return nullptr;
    const int semantic = textureSemantic ? textureSemantic : src->semantic;
    if (const char *real = Placeholder(name))
    {
        // World at War's own copy first (images/<name>.iwi in its archives). The engine's image of the same name is
        // often a different picture: smoke sheets with another tile layout (gfx_fxt_smk_gen: WaW's 2x2 atlas UVs
        // read across the engine's tiles and drew hard-edged sheets and "pyramids" in every zombie rise), and
        // normal maps in the engine's own encoding. Linked under a private name so the engine's assets keep theirs.
        if (PreferT4ImageFile(real, keepEngineImages))
        {
            const std::string key = std::string("t4/img/") + real;
            if (auto *cached = FindInZone(ASSET_TYPE_IMAGE, key.c_str()).image)
                return Remember<GfxImage>(ptr.v, cached);
            char filename[128];
            if (Com_sprintf(filename, sizeof(filename), "images/%s.iwi", real) > 0 && FS_FOpenT4ImageRead(filename, nullptr) >= 0)
            {
                auto *image = Alloc<GfxImage>();
                image->name = real;
                image->semantic = (unsigned char)semantic;
                image->category = IMG_CATEGORY_LOAD_FROM_FILE;
                if (Image_LoadT4FromFile(image) && image->texture.basemap)
                {
                    image->name = CopyString(key.c_str());
                    image->hash = R_HashAssetName(image->name);
                    ++images;
                    LogT4Image(image);
                    return Remember<GfxImage>(ptr.v, Link(ASSET_TYPE_IMAGE, image, image->name).image);
                }
            }
        }
        if (const auto *entry = DB_FindXAssetEntry(ASSET_TYPE_IMAGE, real); entry && entry->entry.zoneIndex)
            return Remember<GfxImage>(ptr.v, entry->entry.asset.header.image);
        if (r_loadForRenderer && r_loadForRenderer->current.enabled && Image_HasFile(real))
        {
            auto *image = Alloc<GfxImage>();
            image->name = real;
            image->hash = R_HashAssetName(real);
            image->category = IMG_CATEGORY_LOAD_FROM_FILE;
            if (Image_LoadFromFile(image, true) && image->texture.basemap)
            {
                ++images;
                return Remember<GfxImage>(ptr.v, Link(ASSET_TYPE_IMAGE, image, real).image);
            }
        }
        pendingDefaults.emplace_back(ASSET_TYPE_IMAGE, real);
        return Remember<GfxImage>(ptr.v, FindOrDefault(ASSET_TYPE_IMAGE, real, ImageFallbackName(semantic, real)).image);
    }
    if (auto *existing = FindInZone(ASSET_TYPE_IMAGE, name).image)
        return Remember(ptr.v, existing);

    const auto *def = Resolve(src->texture.loadDef);
    const int resourceSize = def ? def->resourceSize : 0;
    if (!resourceSize && !Image_HasFile(name))
    {
        pendingDefaults.emplace_back(ASSET_TYPE_IMAGE, name);
        return Remember(ptr.v, FindOrDefault(ASSET_TYPE_IMAGE, name, ImageFallbackName(semantic, name)).image);
    }

    auto *dst = Alloc<GfxImage>();
    dst->mapType = (unsigned char)src->mapType;
    dst->semantic = (unsigned char)src->semantic;
    dst->category = (unsigned char)src->category;
    dst->picmip.platform[0] = src->picmip.platform[0];
    dst->picmip.platform[1] = src->picmip.platform[1];
    dst->noPicmip = src->noPicmip;
    dst->track = (unsigned char)src->track;
    dst->cardMemory.platform[0] = src->cardMemory.platform[0];
    dst->cardMemory.platform[1] = src->cardMemory.platform[1];
    dst->width = src->width;
    dst->height = src->height;
    dst->depth = src->depth;
    dst->name = name;
    dst->hash = R_HashAssetName(name);

    // The engine's loadDef holds levelCount, flags, format, resourceSize and data.
    auto *loadDef = (GfxImageLoadDef *)AllocRaw(offsetof(GfxImageLoadDef, data) + (resourceSize > 0 ? resourceSize : 0) + 4);
    if (def)
    {
        loadDef->levelCount = (unsigned char)def->levelCount;
        loadDef->flags = (unsigned char)def->flags;
        loadDef->format = def->format;
        loadDef->resourceSize = resourceSize;
        if (resourceSize > 0)
            memcpy(loadDef->data, def->data, resourceSize);
        dst->levelCount = (unsigned char)def->levelCount;
    }
    if (getenv("T4_DUMP_IMAGES") && def)
        Com_Printf(16, "T4IMG %s %dx%dx%d map %d fmt %u (0x%x) flags %x levels %d size %d\n", name, src->width, src->height, src->depth,
                   src->mapType, def->format, def->format, def->flags, def->levelCount, resourceSize);
    if (def && resourceSize > 0 && !strncmp(name, "*lightmap", 9) && dst->width && dst->height
        && (size_t)resourceSize >= (size_t)dst->width * dst->height * 4)
    {
        // Lightmap summary (diagnostics): channel means of the first level, in memory byte order.
        double sum[4] = {};
        const size_t texels = (size_t)dst->width * dst->height;
        for (size_t t = 0; t < texels; t += 7)
            for (int k = 0; k < 4; ++k)
                sum[k] += loadDef->data[t * 4 + k];
        const double n = (double)((texels + 6) / 7);
        Com_Printf(16, "t4: lightmap '%s' %dx%d fmt %u bytes 0..3 mean %.1f %.1f %.1f %.1f\n", name, dst->width, dst->height,
                   def->format, sum[0] / n, sum[1] / n, sum[2] / n, sum[3] / n);
    }
    if (!resourceSize)
    {
        // pixels come from images/<name>.iwi (WaW's iwd files: version 6, read by Image_ReadFileHeader)
        dst->category = 3; // IMG_CATEGORY_LOAD_FROM_FILE
        if (!loadDef->format)
            loadDef->format = GFX_FORMAT_A8R8G8B8;
        dst->cardMemory.platform[0] =
            (int)Image_GetCardMemoryAmount(loadDef->flags, (GfxFormat)loadDef->format, dst->width, dst->height, dst->depth);
    }
    dst->texture.loadDef = loadDef;
    bool loaded = false;
    if (!resourceSize && PreferT4ImageFile(name, keepEngineImages))
    {
        // A header-only image: its pixels are images/<name>.iwi. Read World at War's file, not the engine's file of
        // that name, which is often a different picture (fxt_smk_gen: 2x2 square tiles in WaW, another layout in
        // the engine; WaW's atlas UVs then showed the tile borders as hard-edged sheets in every zombie rise).
        char filename[128];
        if (Com_sprintf(filename, sizeof(filename), "images/%s.iwi", name) > 0 && FS_FOpenT4ImageRead(filename, nullptr) >= 0)
        {
            dst->category = IMG_CATEGORY_LOAD_FROM_FILE;
            dst->texture.loadDef = nullptr;
            const int savedMemory[2] = {dst->cardMemory.platform[0], dst->cardMemory.platform[1]};
            dst->cardMemory.platform[0] = dst->cardMemory.platform[1] = 0; // the file's size, not the header's
            loaded = Image_LoadT4FromFile(dst) && dst->texture.basemap;
            if (loaded)
                LogT4Image(dst);
            if (!loaded)
            {
                dst->texture.loadDef = loadDef;
                dst->cardMemory.platform[0] = savedMemory[0];
                dst->cardMemory.platform[1] = savedMemory[1];
            }
        }
    }
    if (!loaded)
        Load_Texture(&dst->texture, dst);
    if (!dst->texture.basemap && dst->mapType == 3)
        Image_AssignDefaultTexture(dst);
    // the render thread makes the texture: finish it before linking, as Load_GfxImageAsset does (an image replacing
    // another of its name, e.g. "*reflection_probe0" of both a mod and a map zone, is cloned into that one's entry)
    RB_Resource_Flush();
    ++images;
    if (loaded)
    {
        // World at War's picture must not replace an engine image of the same name: engine assets (HUD fonts,
        // menus, Black Ops effects) keep sampling theirs. Such a WaW copy gets a private name.
        const auto *engine = DB_FindXAssetEntry(ASSET_TYPE_IMAGE, name);
        if (engine && engine->entry.zoneIndex && !T4_IsZone(engine->entry.zoneIndex))
        {
            const std::string key = std::string("t4/img/") + name;
            dst->name = CopyString(key.c_str());
            dst->hash = R_HashAssetName(dst->name);
            return Remember<GfxImage>(ptr.v, Link(ASSET_TYPE_IMAGE, dst, dst->name).image);
        }
    }
    return Remember<GfxImage>(ptr.v, Link(ASSET_TYPE_IMAGE, dst, name).image);
}

// ---------------------------------------------------------------------------------------------------------------
// materials

static_assert(sizeof(GfxStateBits) == sizeof(t4::GfxStateBits), "state bits");
static_assert(sizeof(MaterialConstantDef) == sizeof(t4::MaterialConstantDef), "constant def");

Material *Conv::MaterialPtr(t4::T4Ptr<t4::Material> ptr)
{
    if (!ptr.v)
        return nullptr;
    if (void *done = Memo<::Material>(ptr.v))
        return (::Material *)done;
    t4::Material *src = Resolve(ptr);
    if (!src)
        return nullptr;
    const char *name = Str(src->info.name);
    if (const char *real = Placeholder(name))
    {
        Material *found = FindExisting(ASSET_TYPE_MATERIAL, real).material;
        if (!found)
        {
            found = FindOrDefault(ASSET_TYPE_MATERIAL, real).material;
            pendingDefaults.emplace_back(ASSET_TYPE_MATERIAL, real);
        }
        return Remember<::Material>(ptr.v, found);
    }

    auto *dst = Alloc<::Material>();
    dst->info.name = name;
    dst->info.gameFlags = (unsigned char)src->info.gameFlags;
    dst->info.sortKey = (unsigned char)src->info.sortKey;
    dst->info.textureAtlasRowCount = (unsigned char)src->info.textureAtlasRowCount;
    dst->info.textureAtlasColumnCount = (unsigned char)src->info.textureAtlasColumnCount;
    dst->info.surfaceTypeBits = src->info.surfaceTypeBits;
    // the terrain layers' surface types (6 bits each, count in bits 29+), as the engine's material loader sets them
    // (r_material_load_obj.cpp): the renderer binds each layer's scorch texture from it (R_SetTerrainScorchTextures),
    // which WaW's scorch ("_sco") technique sets sample. A world blend of several materials has a bit per type.
    {
        unsigned int layered = 0, layers = 0;
        for (unsigned int bit = 0; bit < 31 && layers < 4; ++bit)
            if (src->info.surfaceTypeBits & (1u << bit))
                layered |= (bit + 1) << (6 * layers++);
        dst->info.layeredSurfaceTypes = layered | ((layers ? layers : 1u) << 29);
    }
    dst->textureCount = (unsigned char)src->textureCount;
    dst->constantCount = (unsigned char)src->constantCount;
    dst->stateBitsCount = (unsigned char)src->stateBitsCount;
    dst->stateFlags = (unsigned char)src->stateFlags;
    dst->cameraRegion = (unsigned char)src->cameraRegion;

    const TechsetMap *map = nullptr;
    dst->techniqueSet = TechniqueSet(src->techniqueSet, &map);
    memset(dst->stateBitsEntry, 0xFF, sizeof(dst->stateBitsEntry));
    // The fastfile has 67 render-state entries for 59 technique pointers. The first
    // eight entries precede the technique states. Depth-only and lit passes otherwise
    // read the same state, leaving color writes disabled in the lit pass.
    constexpr int stateSlotOffset = 8;
    if (map)
        for (int b = 0; b < kBo1TechCount; ++b)
            if (map->from[b] >= 0 && map->from[b] + stateSlotOffset < (int)sizeof(src->stateBitsEntry))
                dst->stateBitsEntry[b] = (unsigned char)src->stateBitsEntry[map->from[b] + stateSlotOffset];

    if (src->textureCount)
    {
        t4::MaterialTextureDef *texs = Resolve(src->textureTable);
        dst->textureTable = Alloc<MaterialTextureDef>(src->textureCount);
        for (int i = 0; texs && i < src->textureCount; ++i)
        {
            const t4::MaterialTextureDef &s = texs[i];
            MaterialTextureDef &d = dst->textureTable[i];
            d.nameHash = s.nameHash;
            d.nameStart = s.nameStart;
            d.nameEnd = s.nameEnd;
            d.samplerState = (unsigned char)s.samplerState;
            d.semantic = (unsigned char)s.semantic;
            d.isMatureContent = (unsigned char)s.isMatureContent;
            if (s.semantic == 11)
                d.u.water = Water(s.u.water);
            else
            {
                // A WaW material that shadows an engine material of its name replaces that one's entry, which engine
                // assets use too (fonts/gamefonts_pc with the engine's glyph table): it keeps the engine's pictures.
                const auto *engineMaterial = DB_FindXAssetEntry(ASSET_TYPE_MATERIAL, name);
                const bool saved = keepEngineImages;
                keepEngineImages = engineMaterial && engineMaterial->entry.zoneIndex && !T4_IsZone(engineMaterial->entry.zoneIndex);
                d.u.image = Image(s.u.image, s.semantic);
                keepEngineImages = saved;
            }
        }
    }
    if (src->constantCount)
    {
        dst->constantTable = Alloc<MaterialConstantDef>(src->constantCount);
        if (auto *consts = Resolve(src->constantTable))
            memcpy(dst->constantTable, consts, sizeof(MaterialConstantDef) * src->constantCount);
    }
    if (src->stateBitsCount)
    {
        dst->stateBitsTable = Alloc<GfxStateBits>(src->stateBitsCount);
        if (auto *bits = Resolve(src->stateBitsTable))
            memcpy(dst->stateBitsTable, bits, sizeof(GfxStateBits) * src->stateBitsCount);
    }
    // Every technique the set has needs state bits (R_SetState asserts): a slot WaW's material had none for (its
    // technique set was a placeholder that resolved to a set with more techniques, or a slot was filled from a
    // related one) takes the material's first state bits, else the default material's.
    if (dst->techniqueSet)
    {
        unsigned char fallback = 0xFF;
        for (int b = 0; b < kBo1TechCount && fallback == 0xFF; ++b)
            if (dst->stateBitsEntry[b] < dst->stateBitsCount)
                fallback = dst->stateBitsEntry[b];
        if (fallback == 0xFF)
        {
            const ::Material *def = FindExisting(ASSET_TYPE_MATERIAL, "$default").material;
            dst->stateBitsTable = Alloc<GfxStateBits>(1);
            if (def && def->stateBitsTable && def->stateBitsCount)
                dst->stateBitsTable[0] = def->stateBitsTable[0];
            dst->stateBitsCount = 1;
            fallback = 0;
        }
        for (int b = 0; b < kBo1TechCount; ++b)
            if (dst->techniqueSet->techniques[b] && dst->stateBitsEntry[b] >= dst->stateBitsCount)
                dst->stateBitsEntry[b] = fallback;
    }
    ++materials;
    return Remember<::Material>(ptr.v, Link(ASSET_TYPE_MATERIAL, dst, name).material);
}

water_t *Conv::Water(t4::T4Ptr<t4::water_t> ptr)
{
    if (!ptr.v)
        return nullptr;
    if (void *done = Memo<water_t>(ptr.v))
        return (water_t *)done;
    t4::water_t *src = Resolve(ptr);
    if (!src)
        return nullptr;
    auto *dst = Alloc<water_t>();
    dst->writable.floatTime = src->writable.floatTime;
    dst->H0 = (complex_s *)ResolveRaw(src->H0.v);
    dst->wTerm = (float *)ResolveRaw(src->wTerm.v);
    dst->M = src->M;
    dst->N = src->N;
    dst->Lx = src->Lx;
    dst->Lz = src->Lz;
    dst->gravity = src->gravity;
    dst->windvel = src->windvel;
    dst->winddir[0] = src->winddir[0];
    dst->winddir[1] = src->winddir[1];
    dst->amplitude = src->amplitude;
    memcpy(dst->codeConstant, src->codeConstant, sizeof(dst->codeConstant));
    dst->image = Image(src->image);
    return Remember<water_t>(ptr.v, dst);
}

// ---------------------------------------------------------------------------------------------------------------
// conversion driver

static void ConvertAsset(Conv &c, const t4::ZoneAsset &asset)
{
    void *header = c.ResolveRaw(asset.header);
    if (!header)
        return;
    switch (asset.type)
    {
    case t4::ASSET_TYPE_RAWFILE:
        if (!Conv::Placeholder(asset.name))
            ConvertRawFile(c, (t4::RawFile *)header);
        break;
    case t4::ASSET_TYPE_STRINGTABLE:
        if (!Conv::Placeholder(asset.name))
            ConvertStringTable(c, (t4::StringTable *)header);
        break;
    case t4::ASSET_TYPE_LOCALIZE_ENTRY:
        if (!Conv::Placeholder(asset.name))
            ConvertLocalize(c, (t4::LocalizeEntry *)header);
        break;
    case t4::ASSET_TYPE_FONT:
        ConvertFont(c, *static_cast<const t4::Font_s *>(header));
        break;
    case t4::ASSET_TYPE_MAP_ENTS:
        c.MapEntsPtr(t4::T4Ptr<t4::MapEnts>{asset.header});
        break;
    case t4::ASSET_TYPE_IMAGE:
        c.Image(t4::T4Ptr<t4::GfxImage>{asset.header});
        break;
    case t4::ASSET_TYPE_MATERIAL:
        c.MaterialPtr(t4::T4Ptr<t4::Material>{asset.header});
        break;
    case t4::ASSET_TYPE_TECHNIQUE_SET:
        c.TechniqueSet(t4::T4Ptr<t4::MaterialTechniqueSet>{asset.header}, nullptr);
        break;
    case t4::ASSET_TYPE_XANIMPARTS:
        ConvertAnim(c, *static_cast<const t4::XAnimParts *>(header));
        break;
    case t4::ASSET_TYPE_WEAPON:
        ConvertWeapon(c, *static_cast<const t4::WeaponDef *>(header));
        break;
    case t4::ASSET_TYPE_SOUND:
        c.soundAliases.push_back(static_cast<const t4::snd_alias_list_t *>(header));
        break;
    default:
        ConvertWorldAsset(c, asset); // t4_convert_world.cpp and friends
        break;
    }
}

// Collect asset names from entity fields, scripts and animation trees without evaluating them.
static void CollectAssetReferences(std::unordered_set<std::string> &names, std::string_view text, bool animTree = false)
{
    constexpr std::string_view identifier = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_";
    while (!text.empty())
    {
        if (text.starts_with("//") || text.starts_with("/*"))
        {
            const std::string_view ending = text[1] == '/' ? "\n" : "*/";
            const auto end = text.find(ending, 2);
            if (end == text.npos)
                return;
            text.remove_prefix(end + ending.size());
            continue;
        }
        if (animTree || text.front() == '%')
        {
            if (text.front() == '%')
                text.remove_prefix(1);
            if (text.empty())
                return;
            const auto end = text.find_first_not_of(identifier);
            if (end != 0)
                names.insert(AssetNameKey(text.substr(0, end)));
            if (end == text.npos)
                return;
            text.remove_prefix(end ? end : 1);
            continue;
        }
        if (text.front() != '"')
        {
            text.remove_prefix(1);
            continue;
        }
        size_t end = 1;
        for (; end < text.size() && text[end] != '"'; ++end)
            if (text[end] == '\\' && end + 1 < text.size())
                ++end;
        if (end == text.size())
            return;
        const auto name = text.substr(1, end - 1);
        if (!name.empty() && name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-/.") == name.npos)
            names.insert(AssetNameKey(name));
        text.remove_prefix(end + 1);
    }
}

static void LoadReferencedAssets(Conv &source, const std::unordered_set<std::string> &names,
                                 const std::unordered_set<std::string> &materials,
                                 const std::unordered_set<std::string> &images)
{
    for (const auto &asset : source.z.assets())
    {
        if (!asset.name || Conv::Placeholder(asset.name))
            continue;
        if (asset.type == t4::ASSET_TYPE_SOUND)
        {
            const auto key = AssetNameKey(asset.name);
            if (names.contains(key) || source.store->referencedSounds.contains(key))
                ConvertAsset(source, asset);
            continue;
        }
        XAssetType type;
        const auto *referenced = &names;
        if (asset.type == t4::ASSET_TYPE_MATERIAL)
        {
            type = ASSET_TYPE_MATERIAL;
            referenced = &materials;
        }
        else if (asset.type == t4::ASSET_TYPE_IMAGE)
        {
            type = ASSET_TYPE_IMAGE;
            referenced = &images;
        }
        else if (asset.type == t4::ASSET_TYPE_XMODEL)
            type = ASSET_TYPE_XMODEL;
        else if (asset.type == t4::ASSET_TYPE_FX)
            type = ASSET_TYPE_FX;
        else if (asset.type == t4::ASSET_TYPE_XANIMPARTS)
            type = ASSET_TYPE_XANIMPARTS;
        else
            continue;
        if (!referenced->contains(AssetNameKey(asset.name)) || source.FindInZone(type, asset.name).data)
            continue;
        const auto *existing = DB_FindXAssetEntry(type, asset.name);
        if (!existing || !existing->entry.zoneIndex)
            ConvertAsset(source, asset);
    }
}

static void LoadBaseReferencedAssets(Conv &map, Conv &base, const std::filesystem::path &directory,
                                     std::vector<std::unique_ptr<Conv>> &soundSources)
{
    std::unordered_set<std::string> names, materials, images;
    for (const auto &[index, store] : g_stores)
    {
        for (const auto &[type, name] : store->pendingDefaults)
        {
            if (type == ASSET_TYPE_MATERIAL)
                materials.insert(AssetNameKey(name));
            else if (type == ASSET_TYPE_IMAGE)
                images.insert(AssetNameKey(name));
            else if (type == ASSET_TYPE_XMODEL || type == ASSET_TYPE_FX)
                names.insert(AssetNameKey(name));
        }
        const t4::Zone &zone = *store->zone;
        for (const auto &asset : zone.assets())
        {
            const char *text = nullptr;
            int length = 0;
            bool animTree = false;
            if (asset.type == t4::ASSET_TYPE_RAWFILE && asset.name)
            {
                const std::string_view name(asset.name);
                animTree = name.ends_with(".atr");
                if (!animTree && !name.ends_with(".gsc") && !name.ends_with(".csc"))
                    continue;
                const auto *file = static_cast<const t4::RawFile *>(zone.ResolveRaw(asset.header));
                if (file)
                {
                    text = zone.Resolve(file->buffer);
                    length = file->len;
                }
            }
            if (asset.type == t4::ASSET_TYPE_CLIPMAP || asset.type == t4::ASSET_TYPE_CLIPMAP_PVS)
            {
                const auto *clip = static_cast<const t4::clipMap_t *>(zone.ResolveRaw(asset.header));
                const auto *entities = clip ? zone.Resolve(clip->mapEnts) : nullptr;
                if (entities)
                {
                    text = zone.Resolve(entities->entityString);
                    length = entities->numEntityChars;
                }
            }
            if (text && length > 0)
                CollectAssetReferences(names, {text, static_cast<size_t>(length)}, animTree);
        }
    }

    // Mods can ship their override scripts in a mounted IWD instead of a fastfile.
    for (auto filter : {std::string("*.gsc"), std::string("*.csc"), std::string("*.atr")})
    {
        int count = 0;
        const char **files = FS_ListFilteredFiles(fs_searchpaths, "", nullptr, filter.data(), FS_LIST_PURE_ONLY, &count);
        for (int i = 0; i < count; ++i)
        {
            int handle = 0;
            const int length = FS_FOpenFileReadCurrentThread(files[i], &handle);
            if (!handle)
                continue;
            if (length > 0)
            {
                std::string text(static_cast<size_t>(length), '\0');
                auto *bytes = reinterpret_cast<unsigned char *>(text.data());
                if (FS_Read(bytes, length, handle) == static_cast<unsigned int>(length))
                    CollectAssetReferences(names, text, filter == "*.atr");
            }
            FS_FCloseFile(handle);
        }
        if (files)
            FS_FreeFileList(files);
    }

    const int before = base.linked;
    LoadReferencedAssets(base, names, materials, images);
    if (base.linked != before)
        Com_Printf(10, "t4: recovered %d referenced assets from common.ff\n", base.linked - before);

    // Some shared trap, perk and weapon assets are shipped in other zones.
    for (const char *zone : {"nazi_zombie_factory", "nazi_zombie_sumpf", "nazi_zombie_prototype", "common_mp"})
    {
        if (!I_stricmp(zone, map.zoneName))
            continue;
        const auto path = directory / (std::string(zone) + ".ff");
        auto source = std::make_unique<t4::Zone>();
        if (!source->Load(path.string().c_str()))
            continue;
        source->ReleaseStream();
        auto dependency = std::make_unique<Conv>(*source, map.store, map.zoneName, map.linkedAssets);
        dependency->dependenciesOnly = true;
        LoadReferencedAssets(*dependency, names, materials, images);
        if (dependency->linked || !dependency->soundAliases.empty())
            map.store->dependencyZones.push_back(std::move(source));
        if (dependency->linked)
        {
            Com_Printf(10, "t4: recovered %d referenced assets from '%s.ff'\n", dependency->linked, zone);
        }
        if (!dependency->soundAliases.empty())
            soundSources.push_back(std::move(dependency));
    }
}

static void LoadBaseDependencies(Conv &mapZone, std::vector<std::unique_ptr<Conv>> &soundSources)
{
    ZoneStore &store = *mapZone.store;
    const char *zoneName = mapZone.zoneName;
    const CustomMapInfo *map = Com_CustomMaps_Active();
    if (!map || map->zoneVersion != kWorldAtWarZoneVersion || I_stricmp(map->map, zoneName))
        return;
    std::string language(Win_GetLanguage());
    for (char &ch : language)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    const char *staged = FS_StagedT4DataPath();
    if (!*staged)
        return;
    const auto zones = std::filesystem::path(staged) / "zone";
    auto directory = zones / language;
    std::error_code ec;
    if (language != "english" && !std::filesystem::is_regular_file(directory / "common.ff", ec))
        directory = zones / "english";
    const auto path = directory / "common.ff";
    auto source = std::make_unique<t4::Zone>();
    if (!source->Load(path.string().c_str()))
    {
        Com_PrintWarning(10, "t4: could not load staged dependencies from '%s': %s. Build with World at War data to supply this bundle.\n",
                         path.string().c_str(), source->error().c_str());
        return;
    }
    source->ReleaseStream();
    store.baseZone = std::move(source);
    auto baseSource = std::make_unique<Conv>(*store.baseZone, &store, zoneName, mapZone.linkedAssets);
    Conv &base = *baseSource;
    base.dependenciesOnly = true;
    for (const auto &asset : base.z.assets())
    {
        if (!asset.name || !*asset.name || Conv::Placeholder(asset.name))
            continue;
        if (asset.type == t4::ASSET_TYPE_RAWFILE && !I_stricmp(asset.name, "animtrees/generic_human.atr"))
        {
            if (!Conv::FindExisting(ASSET_TYPE_RAWFILE, "t4compat/generic_human.atr").data)
                ConvertAsset(base, asset);
            continue;
        }
        // _utility and _spawner share the WaW spawn callback list. Mixing in the
        // native utility leaves the list empty, skipping each zombie's setup.
        const bool legacyGameplayScript = asset.type == t4::ASSET_TYPE_RAWFILE
            && (!I_stricmp(asset.name, "maps/_spawner.gsc") || !I_stricmp(asset.name, "maps/_vehicle.gsc")
                || !I_stricmp(asset.name, "maps/_utility.gsc")
                || !I_stricmp(asset.name, "maps/_collectibles.gsc") || !I_stricmp(asset.name, "maps/_collectibles_game.gsc"));
        XAssetType type;
        if (asset.type == t4::ASSET_TYPE_XANIMPARTS)
            type = ASSET_TYPE_XANIMPARTS;
        else if (asset.type == t4::ASSET_TYPE_WEAPON)
            type = ASSET_TYPE_WEAPON;
        else if (asset.type == t4::ASSET_TYPE_LOCALIZE_ENTRY
                 && (!I_strnicmp(asset.name, "WEAPON_", 7) || !I_strnicmp(asset.name, "ZOMBIE_", 7)))
            type = ASSET_TYPE_LOCALIZE_ENTRY;
        else if (asset.type == t4::ASSET_TYPE_RAWFILE
                 && (!I_strnicmp(asset.name, "aitype/", 7) || legacyGameplayScript))
            type = ASSET_TYPE_RAWFILE;
        else
            continue;
        const auto *existing = DB_FindXAssetEntry(type, asset.name);
        if (legacyGameplayScript && existing && existing->entry.zoneIndex && !T4_IsZone(existing->entry.zoneIndex))
        {
            // These scripts are used by the legacy maps in place of the engine's versions.
            base.dependenciesOnly = false;
            ConvertAsset(base, asset);
            base.dependenciesOnly = true;
        }
        else if (!existing || !existing->entry.zoneIndex)
            ConvertAsset(base, asset);
    }
    Com_Printf(10, "t4: loaded %d base dependencies from '%s'\n", base.linked, path.string().c_str());
    soundSources.push_back(std::move(baseSource));
    LoadBaseReferencedAssets(mapZone, base, directory, soundSources);
}
} // namespace t4conv

using namespace t4conv;

unsigned int T4_ZoneFileVersion(void *zoneFile)
{
    unsigned char header[12] = {};
    OVERLAPPED ov{};
    DWORD read = 0;
    if (!ReadFile(zoneFile, header, sizeof(header), &read, &ov) || read != sizeof(header))
        return 0;
    if (memcmp(header, "IWff", 4))
        return 0;
    unsigned int version;
    memcpy(&version, header + 8, 4);
    return version;
}

void T4_LoadZoneFile(void *zoneFile, const char *zoneName, unsigned int zoneIndex)
{
    const int start = Sys_Milliseconds();
    const DWORD size = GetFileSize(zoneFile, nullptr);
    std::vector<uint8_t> file(size);
    OVERLAPPED ov{};
    DWORD read = 0;
    if (!size || !ReadFile(zoneFile, file.data(), size, &read, &ov) || read != size)
        Com_Error(ERR_DROP, "World at War zone '%s' could not be read", zoneName);

    auto store = std::make_unique<ZoneStore>();
    store->zone = std::make_unique<t4::Zone>();
    if (!store->zone->LoadFromMemory(file.data(), file.size()))
        Com_Error(ERR_DROP, "World at War zone '%s' does not parse: %s", zoneName, store->zone->error().c_str());
    file.clear();
    file.shrink_to_fit();
    store->zone->ReleaseStream();

    // Map data and its dependencies share one engine zone. Delayed overrides
    // may be absent from database lookups until the whole zone is published.
    LinkedAssets linkedAssets;
    Conv c(*store->zone, store.get(), zoneName, linkedAssets);
    ZoneStore *kept = store.get();
    g_stores[zoneIndex] = std::move(store);
    g_legacyZonesLoaded.store(true, std::memory_order_relaxed);
    Com_Printf(16, "t4: loading World at War zone '%s' (%d assets)\n", zoneName, (int)kept->zone->assets().size());
    for (const t4::ZoneAsset &asset : kept->zone->assets())
        ConvertAsset(c, asset);
    std::vector<std::unique_ptr<Conv>> soundSources;
    LoadBaseDependencies(c, soundSources);
    FinishSoundBank(c, soundSources);
    // Shared script helpers for both VMs. The compiler uses the stub for unresolved calls.
    constexpr char helpers[] =
        "t4_stub()\n{\n}\n"
        "vector_scale(vec, scale)\n"
        "{\n"
        "    return (vec[0] * scale, vec[1] * scale, vec[2] * scale);\n"
        "}\n";
    ConvertRawFileText(c, "t4compat/stub.gsc", helpers, 0);
    std::string clientHelpers = helpers;
    clientHelpers +=
        "realwait(seconds)\n{\n    wait seconds;\n}\n"
        "playlocalsound(clientNum, alias)\n{\n    return PlaySound(clientNum, alias);\n}\n";
    ConvertRawFileText(c, "t4compat/stub.csc", clientHelpers.c_str(), 0);
    FinishZone(c);
    if (kept->world)
        g_importedWorld.store(kept->world, std::memory_order_relaxed);
    Com_Printf(10, "t4: loaded '%s' in %i ms: %d assets linked (%d materials, %d techsets, %d images), %d warnings\n",
        zoneName, Sys_Milliseconds() - start, c.linked, c.materials, c.techsets, c.images, c.warnings);
}

bool T4_IsWorldAtWarVisionText(const char *text)
{
    if (!text)
        return false;
    const bool engineKeys = I_stristr(text, "r_sCurve") || I_stristr(text, "r_bloom") || I_stristr(text, "r_filmSaturation");
    const bool wawKeys = I_stristr(text, "r_glow") || I_stristr(text, "r_filmBrightness") || I_stristr(text, "r_filmDesaturation")
                         || I_stristr(text, "r_filmTweak");
    return wawKeys && !engineKeys;
}

bool T4_ScriptCompatActive()
{
    return g_legacyZonesLoaded.load(std::memory_order_relaxed);
}

const char *T4_FindBaseRawFile(const char *name, int &length)
{
    for (const auto &[index, store] : g_stores)
    {
        const auto *source = store->baseZone.get();
        if (!source)
            continue;
        for (const auto &asset : source->assets())
        {
            if (asset.type != t4::ASSET_TYPE_RAWFILE || !asset.name || I_stricmp(asset.name, name))
                continue;
            const auto *file = static_cast<const t4::RawFile *>(source->ResolveRaw(asset.header));
            if (file && file->len >= 0 && file->len < INT_MAX)
            {
                length = file->len;
                return source->Resolve(file->buffer);
            }
        }
    }
    return nullptr;
}

bool T4_IsZone(unsigned int zoneIndex)
{
    return g_stores.contains(zoneIndex);
}

bool T4_IsImportedWorld(const GfxWorld *world)
{
    return world && g_importedWorld.load(std::memory_order_relaxed) == world;
}

void T4_UnloadZone(unsigned int zoneIndex)
{
    if (const auto unloaded = g_stores.find(zoneIndex); unloaded != g_stores.end())
    {
        const GfxWorld *world = unloaded->second->world;
        if (world)
            g_importedWorld.compare_exchange_strong(world, nullptr, std::memory_order_relaxed);
        g_stores.erase(unloaded);
    }
    g_legacyZonesLoaded.store(!g_stores.empty(), std::memory_order_relaxed);
}
