#pragma once

// mod: custom Zombies maps and mods (the World at War / BO3 style "mods" folder beside the executable).
//
// Folders searched, beside the executable (fs_basepath) first, then in the profile folder (fs_homepath):
//   mods/<name>/                 a mod (T4 / BO1 mod tools layout). Every <map>.ff in it, or in its zone/ folder, other
//                                than mod.ff, <x>_load.ff, <x>_patch.ff and localized copies (en_<x>.ff), is a map. A
//                                mod without a map is a gameplay mod (the Mods page stacks those through fs_mods).
//   usermaps/<map>/              a map (retail BO1 PC / BO3 layout): <map>.ff in the folder or in its zone/ folder.
// World at War mod tools folders (mod.arena lists the map: { map "<name>" longname "<title>" gametype "zom" }) are
// read the same way. Their zones are converted by the World at War importer.
// Optional text shown in the menus: workshop.json ("Title", "Description": BO3), mod.json ("title"/"name",
// "description"), description.txt (first line = title, the rest = description: T4) or README.md ("# <title> - <summary>"
// and its first paragraph).
//
// A map from mods/<name> is started with fs_game mods/<name> (SV_SpawnServer's FS_Restart puts the folder and its
// .iwd files on the search path; its mod.ff loads with the level), a usermap with fs_usermapdir <map> (its .iwd
// files are added by DB_AddUserMapDir). The front end puts fs_game back when it loads again.

#include <stddef.h>

struct CustomMapInfo
{
    char map[64];           // zone / map name (what "map <name>" takes)
    char title[96];         // display name
    char description[512];
    char folder[64];        // folder name under mods/ or usermaps/
    char gameDir[80];       // "mods/<folder>" for a mod's map, "" for a usermap
    char dir[512];          // absolute folder that holds <map>.ff
    char root[512];         // absolute folder that holds mods/ or usermaps/
    bool isMod;             // from mods/<folder>
    bool hasModFF;          // the folder has a mod.ff
    unsigned int zoneVersion; // the map .ff's format version (Black Ops PC 0x1D9, World at War PC 0x183)
    bool playable;          // a supported fastfile version
    char game[32];          // the game the map was built for ("Black Ops", "World at War", ...)
};

constexpr unsigned int kBlackOpsZoneVersion = 0x1D9;  // BO1 PC fastfile header version
constexpr unsigned int kWorldAtWarZoneVersion = 0x183; // WaW PC fastfile header version

struct CustomModInfo
{
    char name[64];          // folder name under mods/
    char title[96];
    char description[512];
    char root[512];
    int mapCount;           // maps this mod folder carries
    bool hasModFF;
};

// Scans the folders again (cheap: two directory levels). Returns the map count.
int Com_CustomMaps_Refresh();
int Com_CustomMaps_Count();
const CustomMapInfo *Com_CustomMaps_Get(int index);
const CustomMapInfo *Com_CustomMaps_Find(const char *mapName);
int Com_CustomMods_Count();
const CustomModInfo *Com_CustomMods_Get(int index);

// Find a custom zone in the active map's folder first, then in other custom map folders.
// Shared names mod, mod_ex and localized_common only search the active map.
bool Com_CustomMaps_ZonePath(const char *zoneName, char *path, size_t size);
bool Com_CustomMaps_HasPatch(const char *mapName);
// The map being loaded (DB_AddUserMapDir); "" or null clears it.
void Com_CustomMaps_SetActive(const char *mapName);
const CustomMapInfo *Com_CustomMaps_Active();
// Whether the map is a custom map (not a retail zone).
bool Com_CustomMaps_IsCustom(const char *mapName);

// The front end's launcher: sets fs_game for a mod's map (remembering the previous value) and starts the level.
// Com_CustomMaps_RestoreGameDir puts fs_game back when the front end loads.
void Com_CustomMaps_PrepareLaunch(const char *mapName);
void Com_CustomMaps_RestoreGameDir();
void Com_CustomMaps_RegisterCommands();
