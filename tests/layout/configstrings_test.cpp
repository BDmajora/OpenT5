#include <database/database.h>
#include <qcommon/common.h>
#include <universal/com_constantconfigstrings.h>
#include <universal/com_stringtable.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace
{
constexpr int checksum = 241;
StringTable table{};
int lookups;
bool missing;

void Check(bool valid, const char *message)
{
    if (!valid)
    {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}
}

bool Com_IsZombieMap(const char *name) { return name && strncmp(name, "zombie", 6) == 0; }
bool Com_IsSPFrontEndLevel(const char *name) { return name && strcmp(name, "frontend") == 0; }
bool Assert_MyHandler(const char *, int, int, const char *, ...) { std::abort(); }
void Com_DPrintf(int, const char *, ...) {}

int Com_sprintf(char *output, unsigned int size, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    const int result = std::vsnprintf(output, size, format, args);
    va_end(args);
    return result;
}

void StringTable_GetAsset(const char *name, XAssetHeader *asset)
{
    Check(strcmp(name, "mp/configStrings/configStrings_pc_mp_fixture_tdm.csv") == 0,
          "only multiplayer loads a table with the established asset name");
    ++lookups;
    asset->stringTable = missing ? nullptr : &table;
}

int StringTable_Checksum(const StringTable *value, unsigned int)
{
    Check(value == &table, "checksum uses the loaded table");
    return checksum;
}

const char *StringTable_GetColumnValueForRow(const StringTable *, int, int column)
{
    return column ? "value" : "42";
}

int main()
{
    const char *singlePlayer[] = {"zombie_fixture", "zombietron", "frontend"};
    for (const char *map : singlePlayer)
    {
        CCS_LoadConstantConfigStrings("mp_fixture", "tdm");
        Check(CCS_GetChecksum() == checksum && CCS_GetConfigStringNum(0) == 42,
              "multiplayer loads and reads its constant table");
        const int before = lookups;
        CCS_LoadConstantConfigStrings(map, "tdm");
        Check(lookups == before && CCS_GetChecksum() == 0 && CCS_GetConfigStringNum(0) == 0 &&
              *CCS_GetConfigStringValue(0) == '\0', "single-player clears the old multiplayer table without an asset request");
    }
    CCS_LoadConstantConfigStrings("mp_fixture", "tdm");
    missing = true;
    CCS_LoadConstantConfigStrings("mp_fixture", "tdm");
    Check(CCS_GetChecksum() == 0, "a missing asset clears the previous checksum");
    std::puts("PASS: config-string table selection and transitions");
}
