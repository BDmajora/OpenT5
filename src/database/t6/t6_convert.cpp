// mod (T6 maps): Black Ops II zones in the engine. See t6_convert.h.
#include "t6_convert.h"

#include "t6_zone.h"

#include <qcommon/cmd.h>
#include <qcommon/com_bo2.h>
#include <qcommon/common.h>
#include <win32/win_common.h>
#include <win32/win_shared.h>

#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{
struct ZoneStore
{
    std::unique_ptr<t6::Zone> zone;
};
std::unordered_map<unsigned int, std::unique_ptr<ZoneStore>> g_stores;

// Prints what a parsed zone holds, by asset type, and the converters' results.
void PrintSummary(const char *zoneName, const t6::Zone &zone, const int converted[t6::ASSET_TYPE_COUNT])
{
    std::map<int, int> counts;
    for (const t6::ZoneAsset &a : zone.assets())
        ++counts[a.type];
    std::string line;
    for (const auto &kv : counts)
    {
        char part[64];
        if (converted)
            snprintf(part, sizeof(part), " %s %d/%d", t6::AssetTypeName(kv.first), converted[kv.first], kv.second);
        else
            snprintf(part, sizeof(part), " %s %d", t6::AssetTypeName(kv.first), kv.second);
        line += part;
    }
    Com_Printf(16, "t6: zone '%s' (%s): %d assets, %d script strings;%s\n", zoneName,
               zone.fileInfo().zoneName.c_str(), (int)zone.assets().size(), (int)zone.scriptStrings().size(),
               line.c_str());
    for (const auto &kv : zone.stalePointers())
        Com_Printf(16, "t6:   %u stale %s pointer(s) cleared\n", kv.second, kv.first.c_str());
}

void ZoneInfo_f()
{
    if (Cmd_Argc() < 2)
    {
        Com_Printf(0, "usage: bo2_zoneinfo <zone>   (a Black Ops II zone the build converted into %s)\n",
                   *Com_BlackOps2_ZoneDir() ? Com_BlackOps2_ZoneDir() : "none found");
        return;
    }
    const char *name = Cmd_Argv(1);
    if (!Com_BlackOps2_HasZone(name))
    {
        Com_PrintError(16, "bo2_zoneinfo: no converted zone '%s' in %s\n", name,
                       *Com_BlackOps2_ZoneDir() ? Com_BlackOps2_ZoneDir() : "none found");
        return;
    }
    const std::string path = std::string(Com_BlackOps2_ZoneDir()) + "/" + name + ".t6z";
    const int start = Sys_Milliseconds();
    t6::Zone zone;
    if (!zone.Load(path.c_str()))
    {
        Com_PrintError(16, "bo2_zoneinfo: %s: %s\n", path.c_str(), zone.error().c_str());
        return;
    }
    PrintSummary(name, zone, nullptr);
    for (int b = 0; b < t6::kBlockCount; ++b)
        if (zone.blockSize(b))
            Com_Printf(16, "t6:   block %s %u of %zu bytes\n", t6::BlockName(b), zone.blockUsed(b), zone.blockSize(b));
    Com_Printf(16, "t6:   parsed in %d ms\n", Sys_Milliseconds() - start);
}

cmd_function_s g_zoneInfoCmd;
} // namespace

unsigned int T6_ZoneFileVersion(void *zoneFile)
{
    unsigned char header[12] = {};
    OVERLAPPED ov{};
    DWORD read = 0;
    if (!ReadFile(zoneFile, header, sizeof(header), &read, &ov) || read != sizeof(header))
        return 0;
    if (!memcmp(header, "T6ZS", 4))
        return t6::kZoneVersionPC; // staged by the build (tools/t6_stage.cpp)
    if (memcmp(header, "TAff", 4) && memcmp(header, "TAsv", 4) && memcmp(header, "ABff", 4))
        return 0;
    unsigned int version;
    memcpy(&version, header + 8, 4);
    return version;
}

void *T6_OpenZoneFile(const char *zoneName, char *filename, size_t size)
{
    if (!Com_BlackOps2_HasZone(zoneName))
        return INVALID_HANDLE_VALUE;
    Com_sprintf(filename, (int)size, "%s/%s.t6z", Com_BlackOps2_ZoneDir(), zoneName);
    return CreateFileA(filename, 0x80000000, 1u, nullptr, 3u, 0x60000000u, nullptr);
}

void T6_LoadZoneFile(void *zoneFile, const char *zoneName, unsigned int zoneIndex)
{
    const int start = Sys_Milliseconds();
    const DWORD size = GetFileSize(zoneFile, nullptr);
    std::vector<uint8_t> file(size);
    OVERLAPPED ov{};
    DWORD read = 0;
    if (!size || !ReadFile(zoneFile, file.data(), size, &read, &ov) || read != size)
        Com_Error(ERR_DROP, "Black Ops II zone '%s' could not be read", zoneName);
    std::vector<uint8_t> stream;
    std::string error;
    t6::FastFileInfo info;
    const bool staged = size >= 4 && !memcmp(file.data(), "T6ZS", 4);
    if (!(staged ? t6::DecodeStagedZone(file.data(), file.size(), stream, error, &info)
                 : t6::DecodeFastFile(file.data(), file.size(), stream, error, &info)))
        Com_Error(ERR_DROP, "Black Ops II zone '%s' does not decode: %s", zoneName, error.c_str());
    file.clear();
    file.shrink_to_fit();

    auto store = std::make_unique<ZoneStore>();
    store->zone = std::make_unique<t6::Zone>();
    if (!store->zone->LoadStream(std::move(stream), &info))
        Com_Error(ERR_DROP, "Black Ops II zone '%s' does not parse: %s", zoneName, store->zone->error().c_str());
    store->zone->ReleaseStream();

    // No asset type has a converter yet: the zone is parsed and kept (for the converters being written), and reported.
    int converted[t6::ASSET_TYPE_COUNT] = {};
    PrintSummary(zoneName, *store->zone, converted);
    Com_Printf(16, "t6: zone '%s' parsed in %d ms; nothing in it is converted for this engine yet\n", zoneName,
               Sys_Milliseconds() - start);
    g_stores[zoneIndex] = std::move(store);
}

void T6_UnloadZone(unsigned int zoneIndex)
{
    g_stores.erase(zoneIndex);
}

bool T6_IsZone(unsigned int zoneIndex)
{
    return g_stores.contains(zoneIndex);
}

void T6_RegisterCommands()
{
    static bool registered;
    if (registered)
        return;
    registered = true;
    Cmd_AddCommandInternal("bo2_zoneinfo", ZoneInfo_f, &g_zoneInfoCmd);
}
