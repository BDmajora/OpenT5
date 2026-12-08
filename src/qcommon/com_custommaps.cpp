// mod: custom Zombies maps and mods beside the executable (com_custommaps.h).
#include "com_custommaps.h"

#include <qcommon/common.h>
#include <qcommon/cmd.h>
#include <universal/com_files.h>
#include <universal/dvar.h>
#include <universal/q_shared.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;

namespace
{
constexpr int kMaxMaps = 256;
constexpr int kMaxMods = 128;

std::vector<CustomMapInfo> g_maps;
std::vector<CustomModInfo> g_mods;
char g_active[64];
bool g_scanned; // the folders were read at least once (Refresh); lookups before that scan once
// fs_game before a launch from the front end changed it; g_restorePending says whether to put it back.
char g_savedGameDir[256];
bool g_restorePending;

bool IEquals(const std::string &a, const char *b)
{
    const size_t n = strlen(b);
    if (a.size() != n)
        return false;
    for (size_t i = 0; i < n; ++i)
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i]))
            return false;
    return true;
}

bool IEndsWith(const std::string &s, const char *suffix)
{
    const size_t n = strlen(suffix);
    return s.size() >= n && IEquals(s.substr(s.size() - n), suffix);
}

// The child of `dir` whose name matches `name` ignoring case (Linux folders made on Windows: "Mods", "Zone").
bool FindChild(const fs::path &dir, const char *name, fs::path *out)
{
    std::error_code ec;
    const fs::path exact = dir / name;
    if (fs::exists(exact, ec))
    {
        *out = exact;
        return true;
    }
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
    {
        if (IEquals(it->path().filename().string(), name))
        {
            *out = it->path();
            return true;
        }
    }
    return false;
}

// Every child of `dir` whose name matches `name` ignoring case (a Linux folder can hold "mods" and "Mods").
std::vector<fs::path> MatchingChildren(const fs::path &dir, const char *name)
{
    std::vector<fs::path> found;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
        if (IEquals(it->path().filename().string(), name))
            found.push_back(it->path());
    std::sort(found.begin(), found.end());
    return found;
}

bool ValidName(const std::string &name)
{
    if (name.empty() || name.size() >= 64)
        return false;
    for (char c : name)
        if (!isalnum((unsigned char)c) && c != '_' && c != '-')
            return false;
    return true;
}

std::string ReadSmallFile(const fs::path &path)
{
    std::string text;
    FILE *f = fopen(path.string().c_str(), "rb");
    if (!f)
        return text;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0 && text.size() < 65536)
        text.append(buf, n);
    fclose(f);
    return text;
}

// The string value of "key" in a flat JSON object (case-insensitive key; \" \\ \n escapes), or "".
std::string JsonString(const std::string &json, const char *key)
{
    const std::string quoted = std::string("\"") + key + "\"";
    size_t at = 0;
    while (at < json.size())
    {
        size_t k = std::string::npos;
        for (size_t i = at; i + quoted.size() <= json.size(); ++i)
        {
            if (IEquals(json.substr(i, quoted.size()), quoted.c_str()))
            {
                k = i;
                break;
            }
        }
        if (k == std::string::npos)
            return "";
        size_t p = k + quoted.size();
        while (p < json.size() && isspace((unsigned char)json[p]))
            ++p;
        if (p >= json.size() || json[p] != ':')
        {
            at = k + 1;
            continue;
        }
        ++p;
        while (p < json.size() && isspace((unsigned char)json[p]))
            ++p;
        if (p >= json.size() || json[p] != '"')
            return "";
        std::string value;
        for (++p; p < json.size() && json[p] != '"'; ++p)
        {
            char c = json[p];
            if (c == '\\' && p + 1 < json.size())
            {
                c = json[++p];
                if (c == 'n')
                    c = '\n';
                else if (c == 't')
                    c = ' ';
            }
            if (c == '\r')
                continue;
            value.push_back(c);
        }
        return value;
    }
    return "";
}

// The text a folder carries about itself (workshop.json / mod.json / description.txt).
void ReadInfo(const fs::path &folder, std::string *title, std::string *description)
{
    fs::path file;
    if (FindChild(folder, "workshop.json", &file))
    {
        const std::string json = ReadSmallFile(file);
        *title = JsonString(json, "Title");
        *description = JsonString(json, "Description");
    }
    if (title->empty() && FindChild(folder, "mod.json", &file))
    {
        const std::string json = ReadSmallFile(file);
        *title = JsonString(json, "title");
        if (title->empty())
            *title = JsonString(json, "name");
        *description = JsonString(json, "description");
    }
    if (title->empty() && FindChild(folder, "description.txt", &file))
    {
        std::string text = ReadSmallFile(file);
        text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
        const size_t nl = text.find('\n');
        *title = text.substr(0, nl);
        if (nl != std::string::npos)
            *description = text.substr(nl + 1);
    }
    if (title->empty() && FindChild(folder, "README.md", &file))
    {
        // "# <name> - <summary>" then a paragraph: the name is the title, the summary and paragraph the description
        std::string text = ReadSmallFile(file);
        text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
        text.erase(std::remove(text.begin(), text.end(), '`'), text.end());
        if (text.compare(0, 2, "# ") == 0)
        {
            const size_t nl = text.find('\n');
            std::string heading = text.substr(2, nl == std::string::npos ? std::string::npos : nl - 2);
            const size_t dash = heading.find(" - ");
            *title = heading.substr(0, dash);
            std::string summary = dash == std::string::npos ? std::string() : heading.substr(dash + 3);
            const size_t paren = summary.find(" (");
            if (paren != std::string::npos)
                summary.erase(paren);
            std::string paragraph;
            size_t at = nl == std::string::npos ? text.size() : nl + 1;
            while (at < text.size() && text[at] == '\n')
                ++at;
            while (at < text.size() && text[at] != '\n' && text[at] != '#')
            {
                size_t end = text.find('\n', at);
                if (end == std::string::npos)
                    end = text.size();
                if (!paragraph.empty())
                    paragraph += ' ';
                paragraph += text.substr(at, end - at);
                at = end + 1;
            }
            *description = summary.empty() ? paragraph : summary + (paragraph.empty() ? "" : ". " + paragraph);
            if (!title->empty())
                (*title)[0] = (char)toupper((unsigned char)(*title)[0]);
        }
    }
    while (!title->empty() && isspace((unsigned char)title->back()))
        title->pop_back();
    while (!description->empty() && isspace((unsigned char)description->back()))
        description->pop_back();
}

// <name>.ff files in `dir` (not in subfolders).
std::vector<std::string> FastFiles(const fs::path &dir)
{
    std::vector<std::string> names;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
    {
        std::error_code fec;
        if (!it->is_regular_file(fec))
            continue;
        const std::string file = it->path().filename().string();
        if (!IEndsWith(file, ".ff"))
            continue;
        names.push_back(file.substr(0, file.size() - 3));
    }
    std::sort(names.begin(), names.end());
    return names;
}

bool IsLocalizedCopy(const std::string &name, const std::vector<std::string> &all)
{
    // en_<map>.ff, fr_<map>.ff, ...: a two- or three-letter language prefix in front of another zone of the folder
    const size_t us = name.find('_');
    if (us != 2 && us != 3)
        return false;
    const std::string rest = name.substr(us + 1);
    for (const std::string &other : all)
        if (IEquals(other, rest.c_str()))
            return true;
    return false;
}

bool IStartsWith(const std::string &s, const char *prefix)
{
    const size_t n = strlen(prefix);
    return s.size() >= n && IEquals(s.substr(0, n), prefix);
}

bool IsMapZone(const std::string &name, const std::vector<std::string> &all)
{
    if (!ValidName(name) || IEquals(name, "mod") || IEquals(name, "mod_ex") || IEndsWith(name, "_load")
        || IEndsWith(name, "_patch") || IStartsWith(name, "localized_")) // World at War's localized zones
        return false;
    return !IsLocalizedCopy(name, all);
}

// A mod folder name: anything a path and the fs_game dvar can hold ("Nuketown Remastered 1.2" included).
bool ValidFolder(const std::string &name)
{
    if (name.empty() || name.size() >= 64)
        return false;
    for (char c : name)
        if ((unsigned char)c < 0x20 || c == ';' || c == '"' || c == '\\' || c == '/')
            return false;
    return true;
}

// The fastfile header: "IWffu100" (or "IWff0100") and a little-endian version. 0 when the file is not a fastfile.
unsigned int ZoneVersion(const fs::path &file)
{
    unsigned char header[12] = {};
    FILE *f = fopen(file.string().c_str(), "rb");
    if (!f)
        return 0;
    const size_t got = fread(header, 1, sizeof(header), f);
    fclose(f);
    if (got != sizeof(header) || memcmp(header, "IWff", 4))
        return 0;
    return header[8] | (header[9] << 8) | (header[10] << 16) | ((unsigned int)header[11] << 24);
}

const char *GameForVersion(unsigned int version)
{
    switch (version)
    {
    case kBlackOpsZoneVersion: return "Black Ops";
    case kWorldAtWarZoneVersion: return "World at War";
    case 0x5: case 0x1: return "Call of Duty 4";
    default: return "an unknown game";
    }
}

// mod.arena (the World at War / Black Ops mod tools' map list): { map "<name>" longname "<title>" gametype "zom ..." }
// entries; the Zombies ones (gametype has "zom"), in file order.
std::vector<std::pair<std::string, std::string>> ArenaZombieMaps(const fs::path &folder)
{
    std::vector<std::pair<std::string, std::string>> maps;
    fs::path file;
    if (!FindChild(folder, "mod.arena", &file))
        return maps;
    const std::string text = ReadSmallFile(file);
    std::vector<std::string> tokens;
    for (size_t i = 0; i < text.size();)
    {
        const char c = text[i];
        if (isspace((unsigned char)c)) { ++i; continue; }
        if (c == '/' && i + 1 < text.size() && text[i + 1] == '/') { while (i < text.size() && text[i] != '\n') ++i; continue; }
        if (c == '{' || c == '}') { tokens.emplace_back(1, c); ++i; continue; }
        std::string token;
        if (c == '"')
        {
            for (++i; i < text.size() && text[i] != '"'; ++i)
                token.push_back(text[i]);
            ++i;
        }
        else
            while (i < text.size() && !isspace((unsigned char)text[i]) && text[i] != '{' && text[i] != '}')
                token.push_back(text[i++]);
        tokens.push_back(token);
    }
    std::string map, longname, gametype;
    for (size_t i = 0; i < tokens.size(); ++i)
    {
        if (tokens[i] == "{") { map.clear(); longname.clear(); gametype.clear(); continue; }
        if (tokens[i] == "}")
        {
            std::string lower = gametype;
            for (char &ch : lower) ch = (char)tolower((unsigned char)ch);
            if (!map.empty() && lower.find("zom") != std::string::npos)
                maps.emplace_back(map, longname);
            continue;
        }
        if (i + 1 >= tokens.size())
            break;
        if (IEquals(tokens[i], "map")) map = tokens[++i];
        else if (IEquals(tokens[i], "longname")) longname = tokens[++i];
        else if (IEquals(tokens[i], "gametype")) gametype = tokens[++i];
    }
    return maps;
}

void Copy(char *dest, size_t size, const std::string &value)
{
    I_strncpyz(dest, value.c_str(), (int)size);
}

bool Known(const char *map)
{
    for (const CustomMapInfo &info : g_maps)
        if (!I_stricmp(info.map, map))
            return true;
    return false;
}

void AddMap(const fs::path &root, const fs::path &dir, const std::string &folder, const std::string &map, bool isMod,
    const std::string &title, const std::string &description, bool hasModFF)
{
    if ((int)g_maps.size() >= kMaxMaps || Known(map.c_str()))
        return; // the first root wins (beside the executable before the profile folder)
    CustomMapInfo info{};
    Copy(info.map, sizeof(info.map), map);
    Copy(info.title, sizeof(info.title), title.empty() ? map : title);
    Copy(info.description, sizeof(info.description), description);
    Copy(info.folder, sizeof(info.folder), folder);
    if (isMod)
        Copy(info.gameDir, sizeof(info.gameDir), "mods/" + folder);
    Copy(info.dir, sizeof(info.dir), dir.string());
    Copy(info.root, sizeof(info.root), root.string());
    info.isMod = isMod;
    info.hasModFF = hasModFF;
    fs::path file;
    const std::string ff = map + ".ff";
    info.zoneVersion = FindChild(dir, ff.c_str(), &file) ? ZoneVersion(file) : 0;
    // mod (T4 maps): World at War zones (0x183) are converted on load (database/t4)
    info.playable = info.zoneVersion == kBlackOpsZoneVersion || info.zoneVersion == kWorldAtWarZoneVersion;
    Copy(info.game, sizeof(info.game), GameForVersion(info.zoneVersion));
    g_maps.push_back(info);
}

void ScanRoot(const fs::path &root)
{
    std::error_code ec;
    for (const fs::path &mods : MatchingChildren(root, "mods"))
    {
        if (!fs::is_directory(mods, ec))
            continue;
        for (fs::directory_iterator it(mods, ec), end; !ec && it != end; it.increment(ec))
        {
            std::error_code dec;
            if (!it->is_directory(dec))
                continue;
            const std::string folder = it->path().filename().string();
            if (!ValidFolder(folder) || folder[0] == '_')
                continue; // mods/_stack is the hook chain, not a mod
            std::string title, description;
            ReadInfo(it->path(), &title, &description);
            int maps = 0;
            bool hasModFF = false;
            // the folder itself, then its zone/ folder(s) (BO3 layout)
            std::vector<fs::path> dirs{ it->path() };
            for (const fs::path &zone : MatchingChildren(it->path(), "zone"))
                if (fs::is_directory(zone, dec))
                    dirs.push_back(zone);
            for (const fs::path &dir : dirs)
                for (const std::string &name : FastFiles(dir))
                    if (IEquals(name, "mod"))
                        hasModFF = true;
            // mod.arena names the folder's Zombies maps and their titles (mod tools); without one, every map-like
            // zone is a map
            const auto arena = ArenaZombieMaps(it->path());
            for (const fs::path &dir : dirs)
            {
                const std::vector<std::string> names = FastFiles(dir);
                for (const std::string &name : names)
                {
                    std::string mapTitle = title;
                    if (!arena.empty())
                    {
                        bool listed = false;
                        for (const auto &entry : arena)
                        {
                            if (!IEquals(entry.first, name.c_str()))
                                continue;
                            listed = true;
                            // a localization key (MENU_LEVEL_...) is no title; the folder's text or name is
                            if (mapTitle.empty() && !entry.second.empty() && entry.second.find('_') == std::string::npos)
                                mapTitle = entry.second;
                        }
                        if (!listed || !ValidName(name))
                            continue;
                    }
                    else if (!IsMapZone(name, names))
                        continue;
                    if (mapTitle.empty() && folder != name)
                        mapTitle = folder;
                    AddMap(root, dir, folder, name, true, mapTitle, description, hasModFF);
                    ++maps;
                }
            }
            if ((int)g_mods.size() < kMaxMods)
            {
                bool known = false;
                for (const CustomModInfo &mod : g_mods)
                    known = known || !I_stricmp(mod.name, folder.c_str());
                if (!known)
                {
                    CustomModInfo mod{};
                    Copy(mod.name, sizeof(mod.name), folder);
                    Copy(mod.title, sizeof(mod.title), title.empty() ? folder : title);
                    Copy(mod.description, sizeof(mod.description), description);
                    Copy(mod.root, sizeof(mod.root), root.string());
                    mod.mapCount = maps;
                    mod.hasModFF = hasModFF;
                    g_mods.push_back(mod);
                }
            }
        }
    }
    for (const fs::path &usermaps : MatchingChildren(root, "usermaps"))
    {
        if (!fs::is_directory(usermaps, ec))
            continue;
        for (fs::directory_iterator it(usermaps, ec), end; !ec && it != end; it.increment(ec))
        {
            std::error_code dec;
            if (!it->is_directory(dec))
                continue;
            const std::string folder = it->path().filename().string();
            if (!ValidName(folder))
                continue;
            const std::string ff = folder + ".ff";
            fs::path dir = it->path(), file;
            if (!FindChild(dir, ff.c_str(), &file))
            {
                bool found = false;
                for (const fs::path &zone : MatchingChildren(it->path(), "zone"))
                    if (!found && FindChild(zone, ff.c_str(), &file))
                    {
                        dir = zone;
                        found = true;
                    }
                if (!found)
                    continue;
            }
            std::string title, description;
            ReadInfo(it->path(), &title, &description);
            fs::path modFF;
            AddMap(root, dir, folder, folder, false, title, description, FindChild(dir, "mod.ff", &modFF));
        }
    }
}

std::vector<fs::path> Roots()
{
    std::vector<fs::path> roots;
    const dvar_t *paths[] = { fs_basepath, fs_homepath };
    for (const dvar_t *dvar : paths)
    {
        if (!dvar || !dvar->current.string || !*dvar->current.string)
            continue;
        std::error_code ec;
        fs::path p = fs::weakly_canonical(fs::path(dvar->current.string), ec);
        if (ec)
            p = fs::path(dvar->current.string);
        if (std::find(roots.begin(), roots.end(), p) == roots.end())
            roots.push_back(p);
    }
    return roots;
}

bool FileIn(const char *dir, const char *zoneName, char *path, size_t size)
{
    fs::path file;
    const std::string ff = std::string(zoneName) + ".ff";
    if (!FindChild(fs::path(dir), ff.c_str(), &file))
        return false;
    std::error_code ec;
    if (!fs::is_regular_file(file, ec))
        return false;
    I_strncpyz(path, file.string().c_str(), (int)size);
    return true;
}

// The folder of a mod's mod.ff (beside its maps, or the mod folder when they are in zone/).
bool ModFFPath(const CustomMapInfo &info, char *path, size_t size)
{
    if (FileIn(info.dir, "mod", path, size))
        return true;
    const fs::path parent = fs::path(info.dir).parent_path();
    return FileIn(parent.string().c_str(), "mod", path, size);
}

bool ZoneOfMap(const CustomMapInfo &info, const char *zoneName, char *path, size_t size)
{
    if (!info.playable)
        return false; // another game's fastfiles: loading them would fail deep in the zone loader
    if (!I_stricmp(zoneName, "mod"))
        return info.hasModFF && ModFFPath(info, path, size);
    const bool overlay = !I_stricmp(zoneName, "mod_ex");
    if (overlay || !I_stricmp(zoneName, "localized_common"))
    {
        if (info.zoneVersion != kWorldAtWarZoneVersion || (overlay && !info.isMod))
            return false;
        if (FileIn(info.dir, zoneName, path, size) && ZoneVersion(path) == kWorldAtWarZoneVersion)
            return true;
        const fs::path dir(info.dir);
        return IEquals(dir.filename().string(), "zone")
            && FileIn(dir.parent_path().string().c_str(), zoneName, path, size)
            && ZoneVersion(path) == kWorldAtWarZoneVersion;
    }
    if (FileIn(info.dir, zoneName, path, size))
        return true;
    if (info.zoneVersion == kWorldAtWarZoneVersion && IStartsWith(zoneName, "en_")
        && !I_stricmp(zoneName + 3, info.map))
    {
        const std::string localized = std::string("localized_") + info.map;
        return FileIn(info.dir, localized.c_str(), path, size) && ZoneVersion(path) == info.zoneVersion;
    }
    return false;
}

void CustomMaps_List_f()
{
    Com_CustomMaps_Refresh();
    Com_Printf(16, "%d custom map(s), %d mod folder(s)\n", (int)g_maps.size(), (int)g_mods.size());
    for (const CustomMapInfo &info : g_maps)
        Com_Printf(16, "  map %-24s %-28s %s%s (%s, zone 0x%X%s)\n", info.map, info.title, info.isMod ? "mods/" : "usermaps/",
            info.folder, info.game, info.zoneVersion, info.playable ? "" : ", not playable");
    for (const CustomModInfo &mod : g_mods)
        Com_Printf(16, "  mod %-24s %-28s %d map(s)%s\n", mod.name, mod.title, mod.mapCount, mod.hasModFF ? ", mod.ff" : "");
}

// bo1_prepmap: before the front end starts ui_load_level (lobby START GAME), point fs_game at a mod map's folder.
void CustomMaps_PrepMap_f()
{
    const char *map = Cmd_Argc() > 1 ? Cmd_Argv(1) : Dvar_GetString("ui_load_level");
    Com_CustomMaps_PrepareLaunch(map);
}

cmd_function_s g_listCmd;
cmd_function_s g_prepCmd;
} // namespace

int Com_CustomMaps_Refresh()
{
    g_maps.clear();
    g_mods.clear();
    g_scanned = true;
    for (const fs::path &root : Roots())
        ScanRoot(root);
    // shown in name order whatever order the file system lists folders in
    const auto byTitle = [](const auto &a, const auto &b) { return I_stricmp(a.title, b.title) < 0; };
    std::stable_sort(g_maps.begin(), g_maps.end(), byTitle);
    std::stable_sort(g_mods.begin(), g_mods.end(), byTitle);
    return (int)g_maps.size();
}

int Com_CustomMaps_Count()
{
    return (int)g_maps.size();
}

const CustomMapInfo *Com_CustomMaps_Get(int index)
{
    return index >= 0 && index < (int)g_maps.size() ? &g_maps[index] : nullptr;
}

const CustomMapInfo *Com_CustomMaps_Find(const char *mapName)
{
    if (!mapName || !*mapName)
        return nullptr;
    for (const CustomMapInfo &info : g_maps)
        if (!I_stricmp(info.map, mapName))
            return &info;
    return nullptr;
}

int Com_CustomMods_Count()
{
    return (int)g_mods.size();
}

const CustomModInfo *Com_CustomMods_Get(int index)
{
    return index >= 0 && index < (int)g_mods.size() ? &g_mods[index] : nullptr;
}

bool Com_CustomMaps_ZonePath(const char *zoneName, char *path, size_t size)
{
    if (!zoneName || !*zoneName || !path || !size)
        return false;
    if (!g_scanned)
        Com_CustomMaps_Refresh();
    if (const CustomMapInfo *active = Com_CustomMaps_Active())
        if (ZoneOfMap(*active, zoneName, path, size))
            return true;
    if (!I_stricmp(zoneName, "mod") || !I_stricmp(zoneName, "mod_ex") || !I_stricmp(zoneName, "localized_common"))
        return false; // Shared zone names are scoped to the active map.
    for (const CustomMapInfo &info : g_maps)
        if (ZoneOfMap(info, zoneName, path, size))
            return true;
    return false;
}

bool Com_CustomMaps_HasPatch(const char *mapName)
{
    if (!g_scanned)
        Com_CustomMaps_Refresh();
    const CustomMapInfo *map = Com_CustomMaps_Find(mapName);
    if (!map || !map->playable)
        return false;
    const std::string patch = std::string(map->map) + "_patch";
    char path[sizeof(map->dir) + 64];
    return FileIn(map->dir, patch.c_str(), path, sizeof(path)) && ZoneVersion(path) == map->zoneVersion;
}

void Com_CustomMaps_SetActive(const char *mapName)
{
    if (mapName && *mapName && !Com_CustomMaps_Find(mapName))
        Com_CustomMaps_Refresh();
    I_strncpyz(g_active, mapName && Com_CustomMaps_Find(mapName) ? mapName : "", sizeof(g_active));
}

const CustomMapInfo *Com_CustomMaps_Active()
{
    return g_active[0] ? Com_CustomMaps_Find(g_active) : nullptr;
}

bool Com_CustomMaps_IsCustom(const char *mapName)
{
    if (!mapName || !*mapName)
        return false;
    if (!g_scanned)
        Com_CustomMaps_Refresh();
    return Com_CustomMaps_Find(mapName) != nullptr;
}

void Com_CustomMaps_PrepareLaunch(const char *mapName)
{
    Com_CustomMaps_Refresh();
    const CustomMapInfo *info = Com_CustomMaps_Find(mapName);
    if (info && !info->playable)
    {
        Com_PrintWarning(16, "custom maps: %s is a %s map (fastfile version 0x%X); this engine loads Black Ops maps (0x%X)\n",
            info->map, info->game, info->zoneVersion, kBlackOpsZoneVersion);
        return;
    }
    const char *current = fs_gameDirVar ? fs_gameDirVar->current.string : "";
    const char *wanted = info && info->isMod ? info->gameDir : (g_restorePending ? g_savedGameDir : current);
    if (!I_stricmp(current, wanted))
        return;
    if (!g_restorePending)
    {
        I_strncpyz(g_savedGameDir, current, sizeof(g_savedGameDir));
        g_restorePending = true;
    }
    Com_Printf(16, "custom maps: fs_game '%s' -> '%s' for %s\n", current, wanted, mapName ? mapName : "");
    Dvar_SetStringByName("fs_game", (char *)wanted);
}

void Com_CustomMaps_RestoreGameDir()
{
    if (!g_restorePending)
        return;
    g_restorePending = false;
    if (fs_gameDirVar && I_stricmp(fs_gameDirVar->current.string, g_savedGameDir))
    {
        Com_Printf(16, "custom maps: fs_game back to '%s'\n", g_savedGameDir);
        Dvar_SetStringByName("fs_game", g_savedGameDir);
    }
}

void Com_CustomMaps_RegisterCommands()
{
    static bool registered;
    if (registered)
        return;
    registered = true;
    Cmd_AddCommandInternal("bo1_custommaps", CustomMaps_List_f, &g_listCmd);
    Cmd_AddCommandInternal("bo1_prepmap", CustomMaps_PrepMap_f, &g_prepCmd);
}
