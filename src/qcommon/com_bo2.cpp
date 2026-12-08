// mod (T6 maps): the staged Black Ops II data beside the executable. See com_bo2.h.
#include "com_bo2.h"

#include <universal/dvar.h>

#include <string>
#include <sys/stat.h>

namespace
{
std::string g_dir;
std::string g_zoneDir;
bool g_scanned;

bool IsDir(const std::string &path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool IsFile(const std::string &path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

void Scan()
{
    g_scanned = true;
    g_dir.clear();
    g_zoneDir.clear();
    std::string base = ".";
    if (const dvar_s *basepath = Dvar_FindVar("fs_basepath"))
        if (basepath->current.string && *basepath->current.string)
            base = basepath->current.string;
    const std::string dir = base + "/bo2";
    if (IsDir(dir + "/zone"))
    {
        g_dir = dir;
        g_zoneDir = dir + "/zone";
    }
}
} // namespace

const char *Com_BlackOps2_Dir()
{
    if (!g_scanned)
        Scan();
    return g_dir.c_str();
}

void Com_BlackOps2_Refresh()
{
    Scan();
}

const char *Com_BlackOps2_ZoneDir()
{
    if (!g_scanned)
        Scan();
    return g_zoneDir.c_str();
}

bool Com_BlackOps2_HasZone(const char *zone)
{
    if (!g_scanned)
        Scan();
    return !g_zoneDir.empty() && zone && *zone && IsFile(g_zoneDir + "/" + zone + ".t6z");
}
