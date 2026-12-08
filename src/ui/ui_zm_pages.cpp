// mod: the Zombies front end's own pages (data/main/ui/zm_maps.menu, zm_lobby.menu): the map list and the lobby in
// between (START GAME and the game settings). The .menu files hold the look; these console commands fill the dvars
// their rows show and act on a row (menus run them with execnow):
//   bo1_zm_maps                 build the map list and show the first category
//   bo1_zm_cat <0|1|2|3>        show a category: 0 World at War maps, 1 Black Ops maps, 2 custom maps,
//                               3 Black Ops II maps (read from the Black Ops II install, qcommon/com_bo2.h)
//   bo1_zm_page                 the current category's next page (categories with more maps than rows)
//   bo1_zm_focus <row>          the highlighted row: title, description, preview, source of that map
//   bo1_zm_pick <row>           choose the row's map for the lobby (ui_load_level, ui_mapname)
//   bo1_zm_start                lobby START GAME: fs_game for a custom map's mod folder
//   bo1_zm_fov <step>           field of view (bo1_mod_fov) in the lobby, 65-120 wrapping
// Row dvars: ui_zm_row<N> (map), ui_zm_rowtitle<N> (label, "" hides the row); ui_zm_cat (shown category),
// ui_zm_catname, ui_zm_catpages, ui_zm_page; selection: ui_zm_sel_title / _desc / _preview / _source; lobby:
// ui_zm_lobby_title / _desc / _preview / _source / _playable ("1" when the engine can start the map).
#include "ui_main.h"
#include "ui_shared.h"

#include <database/db_registry.h>
#include <qcommon/cmd.h>
#include <qcommon/com_bo2.h>
#include <qcommon/com_custommaps.h>
#include <qcommon/common.h>
#include <universal/com_files.h>
#include <universal/dvar.h>
#include <universal/q_shared.h>
#include <win32/win_common.h>

#include <string>
#include <vector>

namespace
{
constexpr int kRows = 12;       // rows on one page of the map list
constexpr int kCategories = 4;  // World at War, Black Ops, custom, Black Ops II (the tabs show 0, 1, 3, 2)
constexpr int kBlackOps2 = 3;
constexpr size_t kTitleChars = 22; // a row label longer than this is shortened (row width, font scale 0.4)

const char *const kCategoryNames[kCategories] = { "WORLD AT WAR", "BLACK OPS", "CUSTOM MAPS", "BLACK OPS II" };

struct MapEntry
{
    std::string map;
    std::string title;
    std::string description;
    std::string source; // shown under the preview
    bool playable = true;
};

struct RetailMap
{
    const char *map;
    const char *title;
    const char *description;
    int category;
};

// The retail Zombies maps, World at War's first, each list in release order; shown when their zone is installed.
const RetailMap kRetailMaps[] = {
    { "zombie_cod5_prototype", "Nacht der Untoten", "The original bunker. No perks, no power: boards, the box and the horde.", 0 },
    { "zombie_cod5_asylum", "Verr\xFC" "ckt" /* code page 1252 */, "A haunted German asylum split in two until the power is on.", 0 },
    { "zombie_cod5_sumpf", "Shi No Numa", "A Japanese swamp research facility with Hellhounds and the Wunderwaffe DG-2.", 0 },
    { "zombie_cod5_factory", "Der Riese", "The Group 935 factory: teleporters, Pack-a-Punch and Hellhounds.", 0 },
    { "zombie_theater", "Kino der Toten", "A derelict German theater. Restore the power, link the teleporter and survive the horde.", 1 },
    { "zombie_pentagon", "\"Five\"", "The Pentagon, 1963. Kennedy, Nixon, Castro and McNamara against the undead, with Thief rounds and DEFCON portals.", 1 },
    { "zombietron", "Dead Ops Arcade", "A top-down twin-stick arcade shooter. Collect power-ups, rescue the gems and fight through the rooms.", 1 },
    { "zombie_cosmodrome", "Ascension", "A Soviet launch facility. Lunar landers, space monkeys and the Gersh Device.", 1 },
    { "zombie_coast", "Call of the Dead", "A frozen lighthouse shore haunted by George A. Romero, with the V-R11 and the Scavenger.", 1 },
    { "zombie_temple", "Shangri-La", "A lost temple in the jungle. Napalm and shrieker zombies, geysers and the 31-79 JGb215.", 1 },
    { "zombie_moon", "Moon", "Griffin Station on the moon. Low gravity, the P.E.S. and the Wave Gun, with Area 51 to start.", 1 },
};

// Black Ops II maps: the zone that has to be in the Black Ops II install, the engine map name and its title. The
// engine reads these zones itself (src/database/t6); the converter for the rest of the map is still being built,
// so a map is listed with its state and START GAME stays off until it can load.
struct BlackOps2Map
{
    const char *zone;  // bo2/zone/<zone>.t6z, staged by the build
    const char *map;
    const char *title;
    const char *description;
};
const BlackOps2Map kBlackOps2Maps[] = {
    { "zm_transit", "zm_transit_town", "Town", "Survival in Green Run's town square, with the lava pit in the street." },
};

std::vector<MapEntry> g_lists[kCategories];
int g_category;
int g_page;
int g_focusRow = -1;

void SetDvar(const char *name, const char *value)
{
    if (const dvar_s *dvar = Dvar_FindVar(name))
        Dvar_SetString((dvar_s *)dvar, value);
    else
        _Dvar_RegisterString(strdup(name), value, 0x4000, "mod: Zombies front-end page text"); // the dvar keeps the name
}

bool MaterialExists(const char *name)
{
    Sys_EnterCriticalSection(CRITSECT_DBHASH);
    const bool present = DB_FindXAssetEntry(ASSET_TYPE_MATERIAL, name) != nullptr;
    Sys_LeaveCriticalSection(CRITSECT_DBHASH);
    return present;
}

// preview_<map> when the front end carries it; else a plain dark panel (the TV static the retail pages use flickers).
std::string PreviewFor(const std::string &map)
{
    const std::string preview = "preview_" + map;
    if (MaterialExists(preview.c_str()))
        return preview;
    return MaterialExists("black") ? std::string("black") : std::string("white");
}

int ArgInt(int index, int fallback)
{
    return Cmd_Argc() > index ? atoi(Cmd_Argv(index)) : fallback;
}

// Titles are shown in capitals like the retail list (code page 1252: a-z and the accented lower case letters).
std::string Upper(const std::string &text)
{
    std::string out = text;
    for (char &c : out)
    {
        const unsigned char u = (unsigned char)c;
        if ((u >= 'a' && u <= 'z') || (u >= 0xE0 && u <= 0xFE && u != 0xF7))
            c = (char)(u - 32);
    }
    return out;
}

std::string RowLabel(const std::string &title)
{
    std::string label = Upper(title);
    if (label.size() > kTitleChars)
        label = label.substr(0, kTitleChars - 2) + "..";
    return label;
}

const std::vector<MapEntry> &List()
{
    return g_lists[g_category];
}

int PageCount()
{
    const int count = (int)List().size();
    return count ? (count + kRows - 1) / kRows : 1;
}

const MapEntry *RowEntry(int row)
{
    const int index = g_page * kRows + row;
    return row >= 0 && row < kRows && index >= 0 && index < (int)List().size() ? &List()[index] : nullptr;
}

void ShowSelection(const MapEntry *entry, const char *prefix)
{
    SetDvar(va("%s_title", prefix), entry ? Upper(entry->title).c_str() : "");
    SetDvar(va("%s_desc", prefix), entry ? entry->description.c_str() : "");
    SetDvar(va("%s_preview", prefix), PreviewFor(entry ? entry->map : std::string()).c_str());
    SetDvar(va("%s_source", prefix), entry ? entry->source.c_str() : "");
}

void FillPage()
{
    const int pages = PageCount();
    if (g_page >= pages)
        g_page = 0;
    for (int row = 0; row < kRows; ++row)
    {
        const MapEntry *entry = RowEntry(row);
        SetDvar(va("ui_zm_row%d", row), entry ? entry->map.c_str() : "");
        SetDvar(va("ui_zm_rowtitle%d", row), entry ? RowLabel(entry->title).c_str() : "");
    }
    SetDvar("ui_zm_cat", va("%d", g_category));
    SetDvar("ui_zm_catname", kCategoryNames[g_category]);
    SetDvar("ui_zm_catpages", va("%d", pages));
    SetDvar("ui_zm_page", pages > 1 ? va("MORE MAPS  %d / %d", g_page + 1, pages) : "");
    SetDvar("ui_zm_empty", List().empty() ? (g_category == 2
        ? "No custom maps found. Put a map in mods/<name>/ or usermaps/<map>/ beside the game."
        : g_category == kBlackOps2
        ? "No Black Ops II maps were converted by the build. Put the Black Ops II install beside openbo1 as \"Call of Duty Black Ops II\" (or set BO1_BO2_DATA_DIR) and rebuild."
        : "None of these maps are installed.") : "");
    g_focusRow = 0;
    ShowSelection(RowEntry(0), "ui_zm_sel");
}

void BuildMapList()
{
    for (std::vector<MapEntry> &list : g_lists)
        list.clear();
    for (const RetailMap &retail : kRetailMaps)
    {
        if (!DB_FileExists(retail.map, FFD_DEFAULT))
            continue;
        MapEntry entry;
        entry.map = retail.map;
        entry.title = retail.title;
        entry.description = retail.description;
        entry.source = "TREYARCH";
        g_lists[retail.category].push_back(entry);
    }
    Com_BlackOps2_Refresh();
    for (const BlackOps2Map &bo2 : kBlackOps2Maps)
    {
        if (!Com_BlackOps2_HasZone(bo2.zone))
            continue;
        MapEntry entry;
        entry.map = bo2.map;
        entry.title = bo2.title;
        entry.description = std::string(bo2.description) +
            " Its zones and textures load; the conversion for this engine is in progress, so it cannot start yet.";
        entry.source = "BLACK OPS II - TREYARCH";
        entry.playable = false;
        g_lists[kBlackOps2].push_back(entry);
    }
    Com_CustomMaps_Refresh();
    int custom = 0;
    for (int i = 0; i < Com_CustomMaps_Count(); ++i)
    {
        const CustomMapInfo *info = Com_CustomMaps_Get(i);
        if (Com_IsSPFrontEndLevel(info->map))
            continue;
        MapEntry entry;
        entry.map = info->map;
        entry.title = info->title;
        entry.playable = info->playable;
        const std::string where = std::string(info->isMod ? "mods/" : "usermaps/") + info->folder;
        if (info->playable)
        {
            entry.description = info->description[0] ? info->description : "A custom Zombies map.";
            entry.source = "CUSTOM MAP - " + where;
        }
        else
        {
            entry.description = std::string("This map was built for ") + info->game
                + ". Its files are in that game's format, which this Black Ops engine cannot load. "
                  "It needs to be rebuilt with the Black Ops mod tools.";
            entry.source = Upper(info->game) + " MAP - " + where;
        }
        g_lists[2].push_back(entry);
        ++custom;
    }
    Com_Printf(13, "bo1_zm: map list %d World at War, %d Black Ops, %d Black Ops II, %d custom\n",
        (int)g_lists[0].size(), (int)g_lists[1].size(), (int)g_lists[kBlackOps2].size(), custom);
}

void Maps_f()
{
    BuildMapList();
    g_category = 0;
    while (g_category < kCategories - 1 && g_lists[g_category].empty())
        ++g_category;
    g_page = 0;
    FillPage();
}

void Category_f()
{
    const int category = ArgInt(1, 0);
    if (category < 0 || category >= kCategories)
        return;
    g_category = category;
    g_page = 0;
    FillPage();
}

void Page_f()
{
    g_page = (g_page + 1) % PageCount();
    FillPage();
}

void Focus_f()
{
    g_focusRow = ArgInt(1, 0);
    ShowSelection(RowEntry(g_focusRow), "ui_zm_sel");
}

void Pick_f()
{
    const MapEntry *entry = RowEntry(ArgInt(1, g_focusRow));
    if (!entry)
        return;
    SetDvar("ui_load_level", entry->map.c_str());
    SetDvar("ui_mapname", entry->map.c_str());
    ShowSelection(entry, "ui_zm_lobby");
    SetDvar("ui_zm_lobby_playable", entry->playable ? "1" : "0");
    Com_Printf(13, "bo1_zm: lobby map %s (%s)\n", entry->map.c_str(), entry->source.c_str());
}

void Start_f()
{
    const char *map = Dvar_GetString("ui_load_level");
    Com_CustomMaps_PrepareLaunch(map);
    Com_Printf(13, "bo1_zm: starting %s (fs_game '%s')\n", map, fs_gameDirVar ? fs_gameDirVar->current.string : "");
}

void Fov_f()
{
    const dvar_s *fov = Dvar_FindVar("bo1_mod_fov");
    if (!fov)
        return;
    float value = fov->current.value < 65.0f ? 65.0f : fov->current.value;
    value += (float)ArgInt(1, 5);
    if (value > 120.0f)
        value = 65.0f;
    if (value < 65.0f)
        value = 120.0f;
    Dvar_SetFloat((dvar_s *)fov, value);
    Com_ModFov_SaveShared(value);
}

cmd_function_s g_cmds[8];
} // namespace

void UI_ZmPages_RegisterCommands()
{
    static bool registered;
    if (registered)
        return;
    registered = true;
    Cmd_AddCommandInternal("bo1_zm_maps", Maps_f, &g_cmds[0]);
    Cmd_AddCommandInternal("bo1_zm_cat", Category_f, &g_cmds[1]);
    Cmd_AddCommandInternal("bo1_zm_page", Page_f, &g_cmds[2]);
    Cmd_AddCommandInternal("bo1_zm_focus", Focus_f, &g_cmds[3]);
    Cmd_AddCommandInternal("bo1_zm_pick", Pick_f, &g_cmds[4]);
    Cmd_AddCommandInternal("bo1_zm_start", Start_f, &g_cmds[5]);
    Cmd_AddCommandInternal("bo1_zm_fov", Fov_f, &g_cmds[6]);
    // the page dvars exist before a menu paints them
    Maps_f();
    SetDvar("ui_zm_lobby_playable", "1");
}
