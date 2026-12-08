// Edge case tests for the constant config string table loader and checksum validation.
#include <universal/com_constantconfigstrings.h>
#include <universal/com_stringtable.h>
#include <database/database.h>
#include <qcommon/common.h>
#include <qcommon/com_gamemodes.h>

#include <csignal>
#include <cstdio>
#include <cstring>
#include <string>

// Number of failed checks.
static int g_failures;
// Number of checks run.
static int g_checks;

#define CHECK(cond)                                                                                  \
    do                                                                                               \
    {                                                                                                \
        ++g_checks;                                                                                  \
        if (!(cond))                                                                                 \
        {                                                                                            \
            ++g_failures;                                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                     \
        }                                                                                            \
    } while (0)

// Number of Com_Error calls.
static int g_errors;
// Text of the last Com_Error call.
static std::string g_lastError;
// Number of Com_PrintError calls.
static int g_printErrors;
// Value the assertion handler returns.
static bool g_assertResult = true;
// Number of assertion handler calls.
static int g_asserts;
// Number of debug traps raised after refused assertions.
static volatile sig_atomic_t g_traps;
// Whether the stub game mode is system link.
static bool g_systemLink;
// Whether the stub game mode is an online game.
static bool g_online;
// Name of the last table requested.
static std::string g_requested;
// Whether the stub asset lookup finds a table.
static bool g_tableExists = true;
// Stub table handed out by the asset lookup.
static StringTable g_table;

// Counts the error and records its text.
void Com_Error(errorParm_t, const char *fmt, ...)
{
    ++g_errors;
    g_lastError = fmt;
}

// Counts the print.
void Com_PrintError(int, const char *, ...)
{
    ++g_printErrors;
}

// Ignores the print.
void Com_DPrintf(int, const char *, ...)
{
}

// Counts the assertion and returns the configured result.
bool Assert_MyHandler(const char *, int, int, const char *, ...)
{
    ++g_asserts;
    return g_assertResult;
}

// Counts a debug trap and resumes after it.
static void CountTrap(int)
{
    ++g_traps;
}

// Returns whether mode is the stub system link mode.
bool Com_GameMode_IsGameMode(eGameModes mode)
{
    return mode == GAMEMODE_SYSTEMLINK && g_systemLink;
}

// Returns the stub online flag.
bool Com_GameMode_IsOnlineGame()
{
    return g_online;
}

// Returns whether name starts with zombie.
bool Com_IsZombieMap(const char *name)
{
    return name && !std::strncmp(name, "zombie", 6);
}

// Returns whether name is the front end.
bool Com_IsSPFrontEndLevel(const char *name)
{
    return name && !std::strcmp(name, "frontend");
}

// Formats into dest.
int Com_sprintf(char *dest, unsigned int size, const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    const int result = std::vsnprintf(dest, size, fmt, args);
    va_end(args);
    return result;
}

// Records the requested name and returns the stub table when it exists.
void StringTable_GetAsset(const char *filename, XAssetHeader *header)
{
    g_requested = filename;
    header->stringTable = g_tableExists ? &g_table : nullptr;
}

// Returns a checksum derived from the initial value.
int StringTable_Checksum(const StringTable *table, unsigned int initialCrc)
{
    return table == &g_table ? static_cast<int>(1234 + initialCrc) : -1;
}

// Returns the row number for column zero and a value text for column one.
const char *StringTable_GetColumnValueForRow(const StringTable *, int row, int column)
{
    static char text[32];
    if (column == 0)
        std::snprintf(text, sizeof(text), "%d", row * 10);
    else
        std::snprintf(text, sizeof(text), "value%d", row);
    return text;
}

// Checks every checksum agreement case and its error.
static void TestChecksums()
{
    int errors = g_errors;
    CCS_ValidateChecksums(0, 0);
    CCS_ValidateChecksums(55, 55);
    CHECK(g_errors == errors);
    for (int mode = 0; mode < 4; ++mode)
    {
        g_systemLink = mode & 1;
        g_online = (mode & 2) != 0;
        CCS_ValidateChecksums(1, 2);
        CHECK(g_errors == ++errors && g_lastError == "EXE_CONFIGSTRINGMISMATCH");
        CCS_ValidateChecksums(0, 2);
        CHECK(g_errors == ++errors && g_lastError == "EXE_CONFIGSTRINGMISMATCH2");
        CCS_ValidateChecksums(3, 0);
        CHECK(g_errors == ++errors && g_lastError == "EXE_CONFIGSTRINGMISMATCH3");
    }
    CCS_ValidateChecksums(-1, 1);
    CHECK(g_errors == ++errors);
}

// Checks loading, clearing and reading the table through every guard.
static void TestLoading()
{
    CCS_ClearConstantConfigStrings();
    CHECK(CCS_GetChecksum() == 0 && !std::strcmp(CCS_GetConfigStringValue(3), "") && CCS_GetConfigStringNum(3) == 0);
    CCS_LoadConstantConfigStrings("mp_nuked", "tdm");
    CHECK(g_requested == "mp/configStrings/configStrings_pc_mp_nuked_tdm.csv");
    CHECK(CCS_GetChecksum() == 1234 && !std::strcmp(CCS_GetConfigStringValue(3), "value3") && CCS_GetConfigStringNum(3) == 30);
    CCS_LoadConstantConfigStrings("zombie_theater", "zom");
    CHECK(CCS_GetChecksum() == 0 && CCS_GetConfigStringNum(1) == 0);
    CCS_LoadConstantConfigStrings("mp_nuked", "tdm");
    CCS_LoadConstantConfigStrings("frontend", "");
    CHECK(CCS_GetChecksum() == 0);
    g_tableExists = false;
    CCS_LoadConstantConfigStrings("mp_missing", "dm");
    CHECK(CCS_GetChecksum() == 0 && !std::strcmp(CCS_GetConfigStringValue(0), ""));
    g_tableExists = true;
    std::string longName(400, 'm');
    CCS_LoadConstantConfigStrings(longName.c_str(), "dm");
    CHECK(g_requested.size() == 255 && CCS_GetChecksum() == 1234);
    int asserts = g_asserts;
    CCS_LoadConstantConfigStrings("", "dm");
    CHECK(CCS_GetChecksum() == 0 && g_asserts == asserts + 1);
    CCS_LoadConstantConfigStrings("mp_nuked", "");
    CHECK(CCS_GetChecksum() == 0 && g_asserts == asserts + 2);
    CCS_LoadConstantConfigStrings(nullptr, "dm");
    CCS_LoadConstantConfigStrings("mp_nuked", nullptr);
    CHECK(CCS_GetChecksum() == 0 && g_asserts == asserts + 4);

    std::signal(SIGTRAP, CountTrap);
    g_assertResult = false;
    const int traps = g_traps;
    CCS_LoadConstantConfigStrings(nullptr, nullptr);
    CCS_LoadConstantConfigStrings("", "");
    CHECK(g_traps == traps + 4 && CCS_GetChecksum() == 0);
    g_assertResult = true;
    std::signal(SIGTRAP, SIG_DFL);
}

// Runs every test and returns nonzero on failure.
int main()
{
    TestChecksums();
    TestLoading();
    if (g_failures)
    {
        std::fprintf(stderr, "ccs_test: %d of %d checks failed\n", g_failures, g_checks);
        return 1;
    }
    std::printf("PASS: constant config strings (%d checks)\n", g_checks);
    return 0;
}
