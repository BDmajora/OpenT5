// Regression test for the custom maps / mods scanner (src/qcommon/com_custommaps.cpp): folder layouts (mods/<name>/,
// mods/<name>/zone/, usermaps/<map>/[zone/]), zone filtering (mod.ff, _load, _patch, localized copies), the text a
// folder carries (workshop.json, description.txt, README.md), name order, the first root winning, zone lookup for
// the active map and the fs_game launch / restore. The engine functions the scanner calls are stubbed below.
#include <qcommon/com_custommaps.h>
#include <qcommon/cmd.h>
#include <universal/com_files.h>
#include <universal/dvar.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <strings.h>
#include <unistd.h>

namespace fs = std::filesystem;

// --- stubs
static dvar_t s_basepath, s_homepath, s_game;
static std::string s_basepathText, s_homepathText, s_gameText;
const dvar_t *fs_basepath = &s_basepath;
const dvar_t *fs_homepath = &s_homepath;
const dvar_t *fs_gameDirVar = &s_game;

void Com_Printf(int, const char *, ...) {}
void Com_PrintWarning(int, const char *, ...) {}
void I_strncpyz(char *dest, const char *src, int destsize)
{
    strncpy(dest, src, destsize - 1);
    dest[destsize - 1] = 0;
}
int I_stricmp(const char *a, const char *b) { return strcasecmp(a, b); }
const char *Dvar_GetString(const char *) { return ""; }
void Dvar_SetStringByName(const char *name, char *value)
{
    if (!strcmp(name, "fs_game"))
    {
        s_gameText = value;
        s_game.current.string = s_gameText.c_str();
    }
}
int Cmd_Argc() { return 0; }
const char *Cmd_Argv(int) { return ""; }
void Cmd_AddCommandInternal(const char *, void (*)(), cmd_function_s *) {}

// --- test helpers
static int s_failures;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++s_failures; } } while (0)

static void Touch(const fs::path &path, const std::string &text = "x")
{
    fs::create_directories(path.parent_path());
    std::ofstream(path) << text;
}

// A fastfile header: "IWffu100" and the version (Black Ops 0x1D9, World at War 0x183).
static void TouchZone(const fs::path &path, unsigned int version = kBlackOpsZoneVersion)
{
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    const unsigned char header[12] = { 'I', 'W', 'f', 'f', 'u', '1', '0', '0', (unsigned char)version,
        (unsigned char)(version >> 8), 0, 0 };
    out.write((const char *)header, sizeof(header));
}

static bool Ends(const std::string &s, const std::string &suffix)
{
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

int main()
{
    const fs::path root = fs::temp_directory_path() / ("custommaps_test_" + std::to_string(getpid()));
    const fs::path base = root / "base", home = root / "home";
    fs::remove_all(root);

    // a mod with a map, its mod.ff, patch, load and localized zones, and a BO3 workshop.json
    TouchZone(base / "mods/mymod/nazi_zombie_x.ff");
    TouchZone(base / "mods/mymod/nazi_zombie_x_patch.ff");
    TouchZone(base / "mods/mymod/nazi_zombie_x_load.ff");
    TouchZone(base / "mods/mymod/en_nazi_zombie_x.ff");
    TouchZone(base / "mods/mymod/mod.ff");
    Touch(base / "mods/mymod/workshop.json", "{ \"Title\" : \"Castle \\\"X\\\"\", \"Description\": \"Line one\\nLine two\" }");
    // a gameplay mod (no map) described by a README.md
    Touch(base / "mods/gameplay/README.md", "# gameplay - faster rounds (NOT part of the original game)\n\nFirst line\nsecond line.\n\n## More\nignored\n");
    // the hook chain folder and a folder name a script path cannot hold are not mods
    Touch(base / "mods/_stack/maps/_hooks.gsc");
    TouchZone(base / "mods/bad;name/zombie_bad.ff");
    // a BO3-layout mod: maps in zone/, mod.ff beside them
    TouchZone(base / "mods/zonemod/zone/zm_zoned.ff");
    TouchZone(base / "mods/zonemod/zone/mod.ff");
    // a usermap in a folder made on Windows (case), map in zone/, T4 description.txt
    TouchZone(base / "UserMaps/zm_user/Zone/zm_user.ff");
    Touch(base / "UserMaps/zm_user/description.txt", "Abandoned Base\r\nA usermap.\r\n");
    // a usermap folder without its <map>.ff is not a map
    Touch(base / "usermaps/zm_empty/readme.txt");
    // a World at War mod tools folder: mod.arena names the map, localized_ zones are not maps, the zones are WaW's
    TouchZone(base / "mods/Nuketown Remastered 1.2/nuketown.ff", kWorldAtWarZoneVersion);
    TouchZone(base / "mods/Nuketown Remastered 1.2/nuketown_patch.ff", kWorldAtWarZoneVersion);
    TouchZone(base / "mods/Nuketown Remastered 1.2/localized_nuketown.ff", kWorldAtWarZoneVersion);
    TouchZone(base / "mods/Nuketown Remastered 1.2/localized_common.ff", kWorldAtWarZoneVersion);
    TouchZone(base / "mods/Nuketown Remastered 1.2/mod.ff", kWorldAtWarZoneVersion);
    TouchZone(base / "mods/Nuketown Remastered 1.2/Mod_Ex.FF", kWorldAtWarZoneVersion);
    TouchZone(base / "mods/mymod/mod_ex.ff", kWorldAtWarZoneVersion);
    TouchZone(base / "mods/mymod/localized_common.ff", kWorldAtWarZoneVersion);
    Touch(base / "mods/Nuketown Remastered 1.2/mod.arena",
        "{\n\tmap\t\"mak\"\n\tlongname\t\"MENU_LEVEL_MAK\"\n\tgametype\t\"cmp arc\"\n}\n"
        "{\n\tmap\t\"nuketown\"\n\tlongname\t\"Nuketown\"\n\tgametype\t\"zom\"\n}\n");
    // the profile folder: a duplicate (the executable's folder wins) and a map only there
    TouchZone(home / "mods/mymod/nazi_zombie_x.ff");
    TouchZone(home / "usermaps/zm_home/zm_home.ff");

    s_basepathText = base.string();
    s_homepathText = home.string();
    s_basepath.current.string = s_basepathText.c_str();
    s_homepath.current.string = s_homepathText.c_str();
    s_gameText = "";
    s_game.current.string = s_gameText.c_str();

    CHECK(Com_CustomMaps_Refresh() == 5);
    CHECK(Com_CustomMaps_Count() == 5);
    // name order: Abandoned Base, Castle "X", Nuketown, zm_home, zm_zoned
    CHECK(!strcmp(Com_CustomMaps_Get(0)->map, "zm_user"));
    CHECK(!strcmp(Com_CustomMaps_Get(1)->map, "nazi_zombie_x"));
    CHECK(!strcmp(Com_CustomMaps_Get(2)->map, "nuketown"));
    CHECK(!strcmp(Com_CustomMaps_Get(3)->map, "zm_home"));
    CHECK(!strcmp(Com_CustomMaps_Get(4)->map, "zm_zoned"));
    CHECK(!Com_CustomMaps_Get(5));
    const CustomMapInfo *waw = Com_CustomMaps_Find("nuketown");
    CHECK(waw && waw->playable && waw->zoneVersion == kWorldAtWarZoneVersion && !strcmp(waw->game, "World at War")
          && !strcmp(waw->title, "Nuketown") && !strcmp(waw->gameDir, "mods/Nuketown Remastered 1.2"));
    CHECK(!Com_CustomMaps_Find("localized_nuketown") && !Com_CustomMaps_Find("localized_common") && !Com_CustomMaps_Find("mak"));
    CHECK(Com_CustomMaps_Find("zm_user")->playable && Com_CustomMaps_Find("nazi_zombie_x")->playable);

    const CustomMapInfo *x = Com_CustomMaps_Find("NAZI_ZOMBIE_X");
    CHECK(x && !strcmp(x->title, "Castle \"X\"") && !strcmp(x->description, "Line one\nLine two"));
    CHECK(x && x->isMod && x->hasModFF && !strcmp(x->gameDir, "mods/mymod") && !strcmp(x->folder, "mymod"));
    CHECK(x && !strcmp(x->root, base.string().c_str())); // the executable's folder before the profile
    CHECK(!Com_CustomMaps_Find("nazi_zombie_x_patch") && !Com_CustomMaps_Find("en_nazi_zombie_x")
          && !Com_CustomMaps_Find("mod") && !Com_CustomMaps_Find("zombie_bad") && !Com_CustomMaps_Find("zm_empty"));

    const CustomMapInfo *user = Com_CustomMaps_Find("zm_user");
    CHECK(user && !user->isMod && !user->gameDir[0] && !strcmp(user->title, "Abandoned Base")
          && !strcmp(user->description, "A usermap."));
    const CustomMapInfo *zoned = Com_CustomMaps_Find("zm_zoned");
    CHECK(zoned && zoned->isMod && zoned->hasModFF && !strcmp(zoned->title, "zonemod")); // untitled: the folder's name
    CHECK(Com_CustomMaps_IsCustom("zm_home") && !Com_CustomMaps_IsCustom("zombie_theater") && !Com_CustomMaps_IsCustom(""));

    // mods: every mods/<name> folder (maps or not), titles from their text, in title order (Castle "X", Gameplay, zonemod)
    CHECK(Com_CustomMods_Count() == 4);
    CHECK(!strcmp(Com_CustomMods_Get(0)->name, "mymod") && !strcmp(Com_CustomMods_Get(0)->title, "Castle \"X\"")
          && Com_CustomMods_Get(0)->mapCount == 1 && Com_CustomMods_Get(0)->hasModFF);
    CHECK(!strcmp(Com_CustomMods_Get(1)->name, "gameplay") && !strcmp(Com_CustomMods_Get(1)->title, "Gameplay")
          && !strcmp(Com_CustomMods_Get(1)->description, "faster rounds. First line second line.")
          && Com_CustomMods_Get(1)->mapCount == 0 && !Com_CustomMods_Get(1)->hasModFF);
    CHECK(!strcmp(Com_CustomMods_Get(2)->name, "Nuketown Remastered 1.2") && Com_CustomMods_Get(2)->mapCount == 1);
    CHECK(!strcmp(Com_CustomMods_Get(3)->name, "zonemod") && Com_CustomMods_Get(3)->mapCount == 1);

    // zones: the map's own zones from any custom folder; mod.ff only for the active map
    char path[512];
    CHECK(Com_CustomMaps_ZonePath("nazi_zombie_x_patch", path, sizeof(path)) && Ends(path, "mods/mymod/nazi_zombie_x_patch.ff"));
    CHECK(Com_CustomMaps_ZonePath("en_nazi_zombie_x", path, sizeof(path)));
    CHECK(Com_CustomMaps_ZonePath("zm_user", path, sizeof(path)) && Ends(path, "zm_user/Zone/zm_user.ff"));
    CHECK(!Com_CustomMaps_ZonePath("mod", path, sizeof(path)));
    CHECK(!Com_CustomMaps_ZonePath("mod_ex", path, sizeof(path)) && !Com_CustomMaps_Find("mod_ex"));
    CHECK(!Com_CustomMaps_ZonePath("localized_common", path, sizeof(path)));
    CHECK(!Com_CustomMaps_ZonePath("zombie_theater", path, sizeof(path)));
    // a World at War map loads through the T4 zone converter (src/database/t4)
    CHECK(Com_CustomMaps_ZonePath("nuketown", path, sizeof(path)) && Ends(path, "mods/Nuketown Remastered 1.2/nuketown.ff"));
    CHECK(Com_CustomMaps_ZonePath("en_nuketown", path, sizeof(path))
          && Ends(path, "mods/Nuketown Remastered 1.2/localized_nuketown.ff"));
    CHECK(!Com_CustomMaps_ZonePath("fr_nuketown", path, sizeof(path)));
    CHECK(Com_CustomMaps_HasPatch("nuketown"));
    CHECK(Com_CustomMaps_HasPatch("nazi_zombie_x"));
    CHECK(!Com_CustomMaps_HasPatch("zm_user") && !Com_CustomMaps_HasPatch("zombie_theater"));
    Com_CustomMaps_SetActive("zm_zoned");
    CHECK(Com_CustomMaps_Active() && !strcmp(Com_CustomMaps_Active()->map, "zm_zoned"));
    CHECK(Com_CustomMaps_ZonePath("mod", path, sizeof(path)) && Ends(path, "mods/zonemod/zone/mod.ff"));
    Com_CustomMaps_SetActive("nazi_zombie_x");
    CHECK(Com_CustomMaps_ZonePath("mod", path, sizeof(path)) && Ends(path, "mods/mymod/mod.ff"));
    CHECK(!Com_CustomMaps_ZonePath("mod_ex", path, sizeof(path)));
    CHECK(!Com_CustomMaps_ZonePath("localized_common", path, sizeof(path)));
    Com_CustomMaps_SetActive("nuketown");
    CHECK(Com_CustomMaps_ZonePath("mod_ex", path, sizeof(path))
          && Ends(path, "mods/Nuketown Remastered 1.2/Mod_Ex.FF"));
    CHECK(Com_CustomMaps_ZonePath("localized_common", path, sizeof(path))
          && Ends(path, "mods/Nuketown Remastered 1.2/localized_common.ff"));
    Com_CustomMaps_SetActive("zm_user");
    CHECK(!Com_CustomMaps_ZonePath("mod", path, sizeof(path)));
    Com_CustomMaps_SetActive(nullptr);
    CHECK(!Com_CustomMaps_Active());

    // launch: a mod's map sets fs_game, a usermap or a retail map puts the previous value back
    s_gameText = "mods/sandbox";
    s_game.current.string = s_gameText.c_str();
    Com_CustomMaps_PrepareLaunch("nazi_zombie_x");
    CHECK(s_gameText == "mods/mymod");
    Com_CustomMaps_PrepareLaunch("zm_user");
    CHECK(s_gameText == "mods/sandbox");
    Com_CustomMaps_PrepareLaunch("zm_zoned");
    CHECK(s_gameText == "mods/zonemod");
    Com_CustomMaps_RestoreGameDir();
    CHECK(s_gameText == "mods/sandbox");
    Com_CustomMaps_RestoreGameDir(); // nothing pending: unchanged
    CHECK(s_gameText == "mods/sandbox");
    Com_CustomMaps_PrepareLaunch("zombie_theater"); // a retail map with nothing pending leaves fs_game alone
    CHECK(s_gameText == "mods/sandbox");
    Com_CustomMaps_PrepareLaunch("nuketown"); // a World at War map launches from its mod folder like any other
    CHECK(s_gameText == "mods/Nuketown Remastered 1.2");
    Com_CustomMaps_RestoreGameDir();
    CHECK(s_gameText == "mods/sandbox");

    // the folders can go away under it
    fs::remove_all(root);
    CHECK(Com_CustomMaps_Refresh() == 0 && Com_CustomMods_Count() == 0 && !Com_CustomMaps_Find("zm_user"));

    if (s_failures)
    {
        std::fprintf(stderr, "custommaps_test: %d failure(s)\n", s_failures);
        return 1;
    }
    std::printf("custommaps_test: PASS\n");
    return 0;
}
