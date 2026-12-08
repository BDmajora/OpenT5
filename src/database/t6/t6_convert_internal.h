#pragma once
// mod (T6 maps): shared state of the Black Ops II asset converter (t6_convert*.cpp). Not for other code.

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "t6_zone.h"

#include <database/database.h>

struct GfxImage;
struct Material;
struct XModel;
struct FxEffectDef;
struct PhysPreset;
struct MapEnts;
struct GfxWorld;

namespace t6conv
{
// What the engine zone keeps until it unloads: the parsed Black Ops II zones (converted assets point into them) and
// the converter's own allocations.
struct ZoneStore
{
    std::vector<std::unique_ptr<t6::Zone>> zones;
    std::vector<std::unique_ptr<uint8_t[]>> allocs;
    const GfxWorld *world = nullptr;
};

using LinkedAssets = std::unordered_map<std::string, XAssetHeader>[ASSET_TYPE_COUNT];

int NextMemoKind();

struct Conv
{
    t6::Zone &z;
    ZoneStore *store;
    const char *zoneName;  // the engine zone (the map) being loaded
    const char *mapName;   // the engine map the world assets are named for
    LinkedAssets &linked;
    int warnings = 0;
    int converted[t6::ASSET_TYPE_COUNT] = {};
    std::unordered_map<uint64_t, void *> memo;
    std::vector<int> scriptStrings; // zone index -> engine script string (-1: not converted yet)

    Conv(t6::Zone &zone, ZoneStore *s, const char *zone_, const char *map, LinkedAssets &l)
        : z(zone), store(s), zoneName(zone_), mapName(map), linked(l) {}

    void Warn(const char *fmt, ...);
    void *AllocRaw(size_t bytes);
    template <typename T>
    T *Alloc(size_t count = 1)
    {
        return (T *)AllocRaw(sizeof(T) * (count ? count : 1));
    }
    const char *CopyString(const char *s);

    void *ResolveRaw(uint32_t handle) const { return z.ResolveRaw(handle); }
    template <typename T>
    T *Resolve(t6::T6Ptr<T> p) const
    {
        return z.Resolve(p);
    }
    const char *Str(t6::T6Ptr<const char> p) const { return p.v ? z.String(p) : nullptr; }
    const char *Str(t6::T6Ptr<char> p) const { return p.v ? z.String(p) : nullptr; }

    template <typename T>
    static int Kind()
    {
        static const int kind = NextMemoKind();
        return kind;
    }
    template <typename T>
    T *Memo(uint32_t handle) const
    {
        auto it = memo.find(((uint64_t)Kind<T>() << 32) | handle);
        return it == memo.end() ? nullptr : (T *)it->second;
    }
    template <typename T>
    T *Remember(uint32_t handle, T *value)
    {
        memo[((uint64_t)Kind<T>() << 32) | handle] = value;
        return value;
    }

    // An array whose element layout is the same in both games: used in place (the zone outlives the asset).
    template <typename D, typename S>
    D *Same(t6::T6Ptr<S> p) const
    {
        static_assert(sizeof(D) == sizeof(S), "layouts differ");
        return (D *)ResolveRaw(p.v);
    }
    template <typename S>
    long IndexIn(uint32_t elem, uint32_t base, size_t count) const
    {
        const uint8_t *e = (const uint8_t *)ResolveRaw(elem);
        const uint8_t *b = (const uint8_t *)ResolveRaw(base);
        if (!e || !b || e < b || (size_t)(e - b) % sizeof(S) || (size_t)(e - b) / sizeof(S) >= count)
            return -1;
        return (long)((e - b) / sizeof(S));
    }

    static XAssetHeader FindExisting(XAssetType type, const char *name);
    static XAssetHeader FindOrDefault(XAssetType type, const char *name);
    XAssetHeader Link(XAssetType type, void *asset, const char *name);

    uint16_t ScriptString(uint16_t index);
    // the engine's BSP name for this map (maps/<map>.d3dbsp): world assets are linked under it
    const char *BspName();
    std::string bspName;

    // assets other converters will provide; for now the engine's asset of the same name (or its default)
    ::XModel *Model(t6::T6Ptr<t6::XModel> ptr);
    Material *MaterialPtr(t6::T6Ptr<t6::Material> ptr);
    const FxEffectDef *Fx(t6::T6Ptr<t6::FxEffectDef> ptr);
    PhysPreset *Preset(t6::T6Ptr<t6::PhysPreset> ptr);
};

// t6_convert_world.cpp
void ConvertClipMap(Conv &c, const t6::clipMap_t *src);
void ConvertComWorld(Conv &c, const t6::ComWorld *src);
void ConvertGameWorld(Conv &c, const t6::PathData &src, const char *name);
void ConvertAddonMapEnts(Conv &c, const t6::AddonMapEnts *src);
// t6_convert_gfxworld.cpp
void ConvertGfxWorld(Conv &c, const t6::GfxWorld *src);
} // namespace t6conv
