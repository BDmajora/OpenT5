#include <stringed/stringed_hooks.h>
#include "db_assetnames.h"
#include "db_registry.h"

#include <gfx_d3d/r_material.h>

#include <xanim/xmodel.h>
#include <universal/q_shared.h>

#include <physics/physpreset_load_obj.h>
#include <physics/physconstraints_load_obj.h>
#include <glass/glass.h>
#include "db_load.h"
#include <bgame/bg_weapons.h>
#include <bgame/bg_local.h>
#include <gfx_d3d/r_bsp_load_obj.h>
#include <bgame/bg_emblems.h>
#include <qcommon/com_bsp.h>
#include <gfx_d3d/r_extracam.h>
#include <sound/snd_bank.h>
#include <game/g_bsp.h>
#include <qcommon/cm_load_obj.h>
#include <ui/ui_shared.h>
#include <cgame/cg_effects_load_obj.h>
#include <ddl/ddl_api.h>
#include <physics/destructible.h>

const char *(__cdecl *DB_XAssetGetNameHandler[43])(const XAssetHeader *) =
{
  &DB_DDLGetName,
  &DB_DDLGetName,
  &DB_DDLGetName,
  &DB_DDLGetName,
  &DB_DDLGetName,
  &DB_DDLGetName,
  &DB_DDLGetName,
  &DB_DDLGetName,
  &DB_ImageGetName,
  &DB_DDLGetName,
  &DB_DDLGetName,
  &DB_DDLGetName,
  &DB_DDLGetName,
  &DB_DDLGetName,
  &DB_DDLGetName,
  &DB_DDLGetName,
  &DB_DDLGetName,
  &DB_DDLGetName,
  &DB_DDLGetName,
  NULL,
  &DB_DDLGetName,
  &DB_DDLGetName,
  &DB_DDLGetName,
  &DB_LocalizeEntryGetName,
  &DB_DDLGetName,
  NULL,
  NULL,
  &DB_DDLGetName,
  &DB_DDLGetName,
  &DB_DDLGetName,
  NULL,
  NULL,
  NULL,
  NULL,
  NULL,
  NULL,
  &DB_DDLGetName,
  &DB_DDLGetName,
  &DB_DDLGetName,
  &DB_DDLGetName,
  &DB_DDLGetName,
  &DB_DDLGetName,
  &DB_GetEmblemSetName
};

const char *g_assetNames[43] =
{
  "xmodelpieces",
  "physpreset",
  "physconstraints",
  "destructibledef",
  "xanim",
  "xmodel",
  "material",
  "techset",
  "image",
  "sound",
  "sound_patch",
  "col_map_sp",
  "col_map_mp",
  "com_map",
  "game_map_sp",
  "game_map_mp",
  "map_ents",
  "gfx_map",
  "lightdef",
  "ui_map",
  "font",
  "menufile",
  "menu",
  "localize",
  "weapon",
  "weapondef",
  "weaponvariant",
  "snddriverglobals",
  "fx",
  "impactfx",
  "aitype",
  "mptype",
  "mpbody",
  "mphead",
  "character",
  "xmodelalias",
  "rawfile",
  "stringtable",
  "packindex",
  "xGlobals",
  "ddl",
  "glasses",
  "emblemset"
};

void(__cdecl *DB_XAssetSetNameHandler[43])(XAssetHeader *, const char *) =
{
  &DB_DDLSetname,
  &DB_DDLSetname,
  &DB_DDLSetname,
  &DB_DDLSetname,
  &DB_DDLSetname,
  &DB_DDLSetname,
  &DB_DDLSetname,
  &DB_DDLSetname,
  (void(*)(XAssetHeader*, const char*))&DB_ImageSetName,
  &DB_DDLSetname,
  NULL,
  &DB_DDLSetname,
  &DB_DDLSetname,
  &DB_DDLSetname,
  &DB_DDLSetname,
  &DB_DDLSetname,
  &DB_DDLSetname,
  &DB_DDLSetname,
  &DB_DDLSetname,
  NULL,
  &DB_DDLSetname,
  &DB_DDLSetname,
  &DB_DDLSetname,
  &DB_LocalizeEntrySetName,
  &DB_DDLSetname,
  NULL,
  NULL,
  &DB_DDLSetname,
  &DB_DDLSetname,
  &DB_DDLSetname,
  NULL,
  NULL,
  NULL,
  NULL,
  NULL,
  NULL,
  &DB_DDLSetname,
  &DB_DDLSetname,
  &DB_DDLSetname,
  &DB_DDLSetname,
  &DB_DDLSetname,
  NULL,
  NULL
};

LAYOUT32_ASSERT(sizeof(RawFile) == 12);
int __cdecl DB_SizeofXAsset_RawFile_()
{
    return sizeof(RawFile); // 12 in the 32-bit build
}

LAYOUT32_ASSERT(sizeof(PhysPreset) == 84);
int __cdecl DB_SizeofXAsset_PhysPreset_()
{
    return sizeof(PhysPreset); // 84 in the 32-bit build
}

LAYOUT32_ASSERT(sizeof(PhysConstraints) == 2696);
int __cdecl DB_SizeofXAsset_PhysConstraints_()
{
    return sizeof(PhysConstraints); // 2696 in the 32-bit build
}

LAYOUT32_ASSERT(sizeof(DestructibleDef) == 24);
//int __cdecl SV_GetMaxAttachCount()
int __cdecl DB_SizeofXAsset_DestructibleDef_()
{
    return sizeof(DestructibleDef); // 24 in the 32-bit build
}

LAYOUT32_ASSERT(sizeof(Font_s) == 24);
int __cdecl DB_SizeofXAsset_Font_s_()
{
    return sizeof(Font_s); // 24 in the 32-bit build
}

LAYOUT32_ASSERT(sizeof(XAnimParts) == 104);
//int __cdecl PM_MediumLandingForSurface()
int __cdecl DB_SizeofXAsset_XAnimParts_()
{
    return sizeof(XAnimParts); // 104 in the 32-bit build
}

LAYOUT32_ASSERT(sizeof(XModel) == 252);
int __cdecl DB_SizeofXAsset_XModel_()
{
    return sizeof(XModel); // 252 in the 32-bit build
}

// (for some reason the intellisense size is wrong unless it's right next to the struct definition)
int __cdecl DB_SizeofXAsset_Material_()
{
    return sizeof(Material); // 192 in the 32-bit build
}

LAYOUT32_ASSERT(sizeof(MaterialTechniqueSet) == 528);
int __cdecl DB_SizeofXAsset_MaterialTechniqueSet_()
{
    return sizeof(MaterialTechniqueSet); // 528 in the 32-bit build
}

LAYOUT32_ASSERT(sizeof(SndDriverGlobals) == 52);
int __cdecl DB_SizeofXAsset_SndDriverGlobals_()
{
    return sizeof(SndDriverGlobals); // 52 in the 32-bit build
}

LAYOUT32_ASSERT(sizeof(XGlobals) == 40);
int __cdecl DB_SizeofXAsset_XGlobals_()
{
    return sizeof(XGlobals); // 40 in the 32-bit build
}

LAYOUT32_ASSERT(sizeof(StringTable) == 20);
int __cdecl DB_SizeofXAsset_StringTable_()
{
    return sizeof(StringTable); // 20 in the 32-bit build
}

LAYOUT32_ASSERT(sizeof(clipMap_t) == 332);
int __cdecl DB_SizeofXAsset_clipMap_t_()
{
    return sizeof(clipMap_t); // 332 in the 32-bit build
}

LAYOUT32_ASSERT(sizeof(ComWorld) == 64);
int __cdecl DB_SizeofXAsset_ComWorld_()
{
    return sizeof(ComWorld); // 64 in the 32-bit build
}

LAYOUT32_ASSERT(sizeof(EmblemSet) == 44);
int __cdecl DB_SizeofXAsset_EmblemSet_()
{
    return sizeof(EmblemSet); // 44 in the 32-bit build
}

LAYOUT32_ASSERT(sizeof(GfxWorld) == 1084);
int __cdecl DB_SizeofXAsset_GfxWorld_()
{
    return sizeof(GfxWorld); // 1084 in the 32-bit build
}

LAYOUT32_ASSERT(sizeof(GfxLightDef) == 16);
int __cdecl DB_SizeofXAsset_GfxLightDef_()
{
    return sizeof(GfxLightDef); // 16 in the 32-bit build
}

LAYOUT32_ASSERT(sizeof(menuDef_t) == 400);
int __cdecl DB_SizeofXAsset_menuDef_t_()
{
    return sizeof(menuDef_t); // 400 in the 32-bit build
}

LAYOUT32_ASSERT(sizeof(XAnimTree_s) == 8);
//int __cdecl XAnimTreeSize()
//{
//    return 8;
//}

LAYOUT32_ASSERT(sizeof(WeaponVariantDef) == 228);
int __cdecl DB_SizeofXAsset_WeaponVariantDef_()
{
    return sizeof(WeaponVariantDef); // 228 in the 32-bit build
}

LAYOUT32_ASSERT(sizeof(FxEffectDef) == 60);
int __cdecl DB_SizeofXAsset_FxEffectDef_()
{
    return sizeof(FxEffectDef); // 60 in the 32-bit build
}

LAYOUT32_ASSERT(sizeof(PackIndex) == 28);
int __cdecl DB_SizeofXAsset_PackIndex_()
{
    return sizeof(PackIndex); // 28 in the 32-bit build
}

LAYOUT32_ASSERT(sizeof(Glasses) == 56);
int __cdecl DB_SizeofXAsset_Glasses_()
{
    return sizeof(Glasses); // 56 in the 32-bit build
}

// The size of the struct each asset type's header points to: what DB_CloneXAssetInternal and DB_SwapXAsset copy.
// The 32-bit executable's table pointed several types at one shared function (identical code folding: types with the same
// 32-bit size, e.g. a 12-byte RawFile and XModelPieces). Natively those sizes differ, so every type names its own struct;
// a shared entry gave LocalizeEntry another type's size and the copy dropped its `name`.
template <class T>
static int __cdecl DB_SizeofAsset()
{
    return (int)sizeof(T);
}

int(__cdecl *DB_GetXAssetSizeHandler[43])() =
{
    &DB_SizeofAsset<XModelPieces>,          // ASSET_TYPE_XMODELPIECES
    &DB_SizeofAsset<PhysPreset>,            // ASSET_TYPE_PHYSPRESET
    &DB_SizeofAsset<PhysConstraints>,       // ASSET_TYPE_PHYSCONSTRAINTS
    &DB_SizeofAsset<DestructibleDef>,       // ASSET_TYPE_DESTRUCTIBLEDEF
    &DB_SizeofAsset<XAnimParts>,            // ASSET_TYPE_XANIMPARTS
    &DB_SizeofAsset<XModel>,                // ASSET_TYPE_XMODEL
    &DB_SizeofAsset<Material>,              // ASSET_TYPE_MATERIAL
    &DB_SizeofAsset<MaterialTechniqueSet>,  // ASSET_TYPE_TECHNIQUE_SET
    &DB_SizeofAsset<GfxImage>,              // ASSET_TYPE_IMAGE
    &DB_SizeofAsset<SndBank>,               // ASSET_TYPE_SOUND
    &DB_SizeofAsset<SndPatch>,              // ASSET_TYPE_SOUND_PATCH
    &DB_SizeofAsset<clipMap_t>,             // ASSET_TYPE_CLIPMAP
    &DB_SizeofAsset<clipMap_t>,             // ASSET_TYPE_CLIPMAP_PVS
    &DB_SizeofAsset<ComWorld>,              // ASSET_TYPE_COMWORLD
    &DB_SizeofAsset<GameWorldSp>,           // ASSET_TYPE_GAMEWORLD_SP
    &DB_SizeofAsset<GameWorldMp>,           // ASSET_TYPE_GAMEWORLD_MP
    &DB_SizeofAsset<MapEnts>,               // ASSET_TYPE_MAP_ENTS
    &DB_SizeofAsset<GfxWorld>,              // ASSET_TYPE_GFXWORLD
    &DB_SizeofAsset<GfxLightDef>,           // ASSET_TYPE_LIGHT_DEF
    NULL,                                   // ASSET_TYPE_UI_MAP (unused)
    &DB_SizeofAsset<Font_s>,                // ASSET_TYPE_FONT
    &DB_SizeofAsset<MenuList>,              // ASSET_TYPE_MENULIST
    &DB_SizeofAsset<menuDef_t>,             // ASSET_TYPE_MENU
    &DB_SizeofAsset<LocalizeEntry>,         // ASSET_TYPE_LOCALIZE_ENTRY
    &DB_SizeofAsset<WeaponVariantDef>,      // ASSET_TYPE_WEAPON: the weapon variant asset (the original table's entry 24)
    NULL,                                   // ASSET_TYPE_WEAPONDEF (unused)
    NULL,                                   // ASSET_TYPE_WEAPON_VARIANT (unused)
    &DB_SizeofAsset<SndDriverGlobals>,      // ASSET_TYPE_SNDDRIVER_GLOBALS
    &DB_SizeofAsset<FxEffectDef>,           // ASSET_TYPE_FX
    &DB_SizeofAsset<FxImpactTable>,         // ASSET_TYPE_IMPACT_FX
    NULL,                                   // ASSET_TYPE_AITYPE (unused)
    NULL,                                   // ASSET_TYPE_MPTYPE (unused)
    NULL,                                   // ASSET_TYPE_MPBODY (unused)
    NULL,                                   // ASSET_TYPE_MPHEAD (unused)
    NULL,                                   // ASSET_TYPE_CHARACTER (unused)
    NULL,                                   // ASSET_TYPE_XMODELALIAS (unused)
    &DB_SizeofAsset<RawFile>,               // ASSET_TYPE_RAWFILE
    &DB_SizeofAsset<StringTable>,           // ASSET_TYPE_STRINGTABLE
    &DB_SizeofAsset<PackIndex>,             // ASSET_TYPE_PACK_INDEX
    &DB_SizeofAsset<XGlobals>,              // ASSET_TYPE_XGLOBALS
    &DB_SizeofAsset<ddlRoot_t>,             // ASSET_TYPE_DDL
    &DB_SizeofAsset<Glasses>,               // ASSET_TYPE_GLASSES
    &DB_SizeofAsset<EmblemSet>,             // ASSET_TYPE_EMBLEMSET
};
static_assert(sizeof(DB_GetXAssetSizeHandler) / sizeof(DB_GetXAssetSizeHandler[0]) == ASSET_TYPE_COUNT, "one size per asset type");





const char *__cdecl DB_ImageGetName(const XAssetHeader *header)
{
    return header->image->name;
}

void __cdecl DB_ImageSetName(XAssetHeader *header, const char *name)
{
    //header->xmodelPieces[3].pieces = name;
    header->image->name = name;
}

const char *__cdecl DB_LocalizeEntryGetName(const XAssetHeader *header)
{
    return header->localize->name;
}

void __cdecl DB_LocalizeEntrySetName(XAssetHeader *header, const char *name)
{
    header->localize->name = name;
}

void __cdecl DB_DDLSetname(XAssetHeader *header, const char *name)
{
    header->xmodelPieces->name = name;
}

const char *__cdecl DB_DDLGetName(const XAssetHeader *header)
{
    return header->xmodelPieces->name;
}

const char *__cdecl DB_GetEmblemSetName(const XAssetHeader *header)
{
    return "emblemset";
}

const char *__cdecl DB_GetXAssetHeaderName(int type, const XAssetHeader *header)
{
    const char *v2; // eax
    const char *name; // [esp+0h] [ebp-4h]

    if ( !header
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\database\\db_assetnames.cpp", 687, 0, "%s", "header") )
    {
        __debugbreak();
    }
    if ( !DB_XAssetGetNameHandler[type]
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\database\\db_assetnames.cpp",
                    688,
                    0,
                    "%s",
                    "DB_XAssetGetNameHandler[type]") )
    {
        __debugbreak();
    }
    if ( !header->xmodelPieces
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\database\\db_assetnames.cpp", 689, 0, "%s", "header->data") )
    {
        __debugbreak();
    }
    name = DB_XAssetGetNameHandler[type](header);
    if ( !name )
    {
        v2 = va("Name \"%s\" not found for asset type %s\n", 0, g_assetNames[type]);
        if ( !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\database\\db_assetnames.cpp",
                        691,
                        0,
                        "%s\n\t%s",
                        "name",
                        v2) )
            __debugbreak();
    }
    return name;
}

const char *__cdecl DB_GetXAssetName(const XAsset *asset)
{
    if ( !asset
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\database\\db_assetnames.cpp", 698, 0, "%s", "asset") )
    {
        __debugbreak();
    }
    return DB_GetXAssetHeaderName(asset->type, &asset->header);
}

void __cdecl DB_SetXAssetName(XAsset *asset, const char *name)
{
    if ( !DB_XAssetSetNameHandler[asset->type]
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\database\\db_assetnames.cpp",
                    705,
                    0,
                    "%s",
                    "DB_XAssetSetNameHandler[asset->type]") )
    {
        __debugbreak();
    }
    DB_XAssetSetNameHandler[asset->type](&asset->header, name);
}

int __cdecl DB_GetXAssetTypeSize(int type)
{
    if ( !DB_GetXAssetSizeHandler[type]
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\database\\db_assetnames.cpp",
                    712,
                    0,
                    "%s",
                    "DB_GetXAssetSizeHandler[type]") )
    {
        __debugbreak();
    }
    return DB_GetXAssetSizeHandler[type]();
}

const char *__cdecl DB_GetXAssetTypeName(unsigned int type)
{
    if ( type > 0x2A
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\database\\db_assetnames.cpp",
                    718,
                    0,
                    "%s",
                    "type >= 0 && type < ASSET_TYPE_COUNT") )
    {
        __debugbreak();
    }
    return g_assetNames[type];
}

