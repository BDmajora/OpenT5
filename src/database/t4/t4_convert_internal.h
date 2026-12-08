#pragma once
// mod (T4 maps): shared state of the World at War asset converter (t4_convert*.cpp). Not for other code.

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "t4_zone.h"

#include <database/database.h>

struct GfxImage;
struct Material;
struct XModel;
struct FxEffectDef;
struct PhysPreset;
struct XModelPieces;
struct GfxLightDef;
struct WeaponDef;
struct MapEnts;
struct MaterialTechniqueSet;
struct water_t;

namespace t4conv
{
constexpr int kBo1TechCount = 130;

// Technique slots of a converted technique set: from[engine slot] = the World at War slot it came from (-1: none).
struct TechsetMap
{
    int from[kBo1TechCount];
};

// What a loaded World at War zone keeps until the engine unloads it.
struct ZoneStore
{
    std::unique_ptr<t4::Zone> zone;
    std::unique_ptr<t4::Zone> baseZone;
    const GfxWorld *world = nullptr;
    std::vector<std::unique_ptr<t4::Zone>> dependencyZones;
    std::vector<std::unique_ptr<uint8_t[]>> allocs;
    std::vector<std::pair<::WeaponDef *, int>> weaponAnimTypes;
    std::unordered_set<std::string> referencedSounds;
    // Earlier mod and patch zones can leave references for the level's dependency pass.
    std::vector<std::pair<XAssetType, std::string>> pendingDefaults;
};

int NextMemoKind();
std::string AssetNameKey(std::string_view name);

using LinkedAssets = std::unordered_map<std::string, XAssetHeader>[ASSET_TYPE_COUNT];

struct Conv
{
    t4::Zone &z;
    ZoneStore *store;
    const char *zoneName;
    int warnings = 0;
    int linked = 0;
    int materials = 0;
    int techsets = 0;
    int images = 0;
    bool dependenciesOnly = false;
    bool keepEngineImages = false; // converting the textures of a material that shadows an engine material
    std::unordered_map<uint64_t, void *> memo;
    LinkedAssets &linkedAssets;
    std::unordered_map<uint32_t, const TechsetMap *> techMaps;
    std::vector<const t4::snd_alias_list_t *> soundAliases;
    // placeholders that got a named default entry: FinishZone reports those no asset replaced
    std::vector<std::pair<XAssetType, std::string>> &pendingDefaults;

    Conv(t4::Zone &zone, ZoneStore *s, const char *name, LinkedAssets &assets)
        : z(zone), store(s), zoneName(name), linkedAssets(assets), pendingDefaults(s->pendingDefaults) {}

    void Warn(const char *fmt, ...);

    // zero-filled memory that lives as long as the zone
    void *AllocRaw(size_t bytes);
    template <typename T>
    T *Alloc(size_t count = 1)
    {
        return (T *)AllocRaw(sizeof(T) * count);
    }
    const char *CopyString(const char *s);

    void *ResolveRaw(uint32_t handle) const { return z.ResolveRaw(handle); }
    template <typename T>
    T *Resolve(t4::T4Ptr<T> p) const
    {
        return z.Resolve(p);
    }
    const char *Str(t4::T4Ptr<const char> p) const { return p.v ? z.String(p) : nullptr; }
    const char *Str(t4::T4Ptr<char> p) const { return p.v ? z.String(p) : nullptr; }

    // one converted copy per zone allocation and engine type
    template <typename T>
    static int Kind()
    {
        static const int kind = NextMemoKind();
        return kind;
    }
    template <typename T>
    void *Memo(uint32_t handle) const
    {
        auto it = memo.find(((uint64_t)Kind<T>() << 32) | handle);
        return it == memo.end() ? nullptr : it->second;
    }
    template <typename T>
    T *Remember(uint32_t handle, T *value)
    {
        memo[((uint64_t)Kind<T>() << 32) | handle] = value;
        return value;
    }

    // ",name" -> "name" (an asset WaW's own base zones would have supplied), else null
    static const char *Placeholder(const char *name);
    static XAssetHeader FindExisting(XAssetType type, const char *name);
    static XAssetHeader FindOrDefault(XAssetType type, const char *name, const char *fallbackName = nullptr);
    XAssetHeader FindInZone(XAssetType type, const char *name) const;
    // DB_AddXAsset, or the asset already loaded under this name when the engine cannot override it
    XAssetHeader Link(XAssetType type, void *asset, const char *name);

    GfxImage *Image(t4::T4Ptr<t4::GfxImage> ptr, int textureSemantic = 0);
    Material *MaterialPtr(t4::T4Ptr<t4::Material> ptr);
    water_t *Water(t4::T4Ptr<t4::water_t> ptr);
    ::MapEnts *MapEntsPtr(t4::T4Ptr<t4::MapEnts> ptr);
    MaterialTechniqueSet *TechniqueSet(t4::T4Ptr<t4::MaterialTechniqueSet> ptr, const TechsetMap **map);

    // t4_convert_world.cpp / t4_convert_model.cpp
    ::XModel *Model(t4::T4Ptr<t4::XModel> ptr);
    const FxEffectDef *Fx(t4::T4Ptr<t4::FxEffectDef> ptr);
    PhysPreset *Preset(t4::T4Ptr<t4::PhysPreset> ptr);
    GfxLightDef *LightDef(t4::T4Ptr<t4::GfxLightDef> ptr);

    // a zone script string (index into its list) as an engine script string (SL, user 4 like a loaded zone's)
    uint16_t ScriptString(uint16_t index);
    std::vector<int> scriptStrings; // -1: not converted yet

    // An asset's name: its own, or the real one of a placeholder (",name").
    template <typename T>
    const char *NameOf(t4::T4Ptr<T> p) const
    {
        const char *n = Str(p);
        const char *real = Placeholder(n);
        return real ? real : n;
    }

    // An array whose element layout is the same in both games: used in place (the zone memory lives as long as the
    // converted asset).
    template <typename D, typename S>
    D *Same(t4::T4Ptr<S> p) const
    {
        static_assert(sizeof(D) == sizeof(S), "layouts differ");
        return (D *)ResolveRaw(p.v);
    }
    // index of `elem` in the array starting at `base` (both zone handles), -1 when outside
    template <typename S>
    long IndexIn(uint32_t elem, uint32_t base, size_t count) const
    {
        const uint8_t *e = (const uint8_t *)ResolveRaw(elem);
        const uint8_t *b = (const uint8_t *)ResolveRaw(base);
        if (!e || !b || e < b || (size_t)(e - b) % sizeof(S) || (size_t)(e - b) / sizeof(S) >= count)
            return -1;
        return (long)((e - b) / sizeof(S));
    }
};

extern std::unordered_map<unsigned int, std::unique_ptr<ZoneStore>> g_stores;

// t4_convert_world.cpp: everything but the material system and the simple assets
void ConvertWorldAsset(Conv &c, const t4::ZoneAsset &asset);
void ConvertAnim(Conv &c, const t4::XAnimParts &src);
void ConvertWeapon(Conv &c, const t4::WeaponDef &src);
void FinishSoundBank(Conv &c, const std::vector<std::unique_ptr<Conv>> &dependencies);
// after the last asset of a zone
void FinishZone(Conv &c);
} // namespace t4conv
