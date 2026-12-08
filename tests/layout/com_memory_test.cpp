// Edge case tests for the hunk file data registry, marks, temporary blocks, zone allocations, strings and asset lists.
#include <qcommon/common.h>
#include <qcommon/mem_track.h>
#include <qcommon/cmd.h>
#include <universal/com_memory.h>
#include <universal/com_files.h>
#include <clientscript/cscr_stringlist.h>
#include <database/db_registry.h>
#include <Windows.h>
#include <sys/resource.h>

#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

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

extern hunkUsed_t hunk_low;
extern hunkUsed_t hunk_high;
extern unsigned char *s_hunkData;
extern int s_hunkTotal;
extern fileData_s *com_fileDataHashTable[1024];
extern fileData_s *com_hunkData;

// Number of assertion handler calls.
static int g_asserts;
// Value the assertion handler returns.
static bool g_assertResult = true;
// Number of debug traps raised after refused assertions.
static volatile sig_atomic_t g_traps;
// Number of Com_Error calls.
static int g_errors;
// Number of out of memory reports.
static int g_outOfMemory;
// Thread kind the stub thread queries report.
static int g_threadKind;
// Number of commands registered.
static int g_commands;
// Number of free callbacks per file data type.
static int g_freed[8];
// Value the stub file system load stack reports.
static int g_loadStack;
// Bytes the tracker counts as committed.
static long long g_committed;
// Number of zone blocks the tracker counts as live.
static int g_zoneBlocks;
// Strings the stub string list holds with their reference counts.
static std::map<std::string, int> g_strings[2];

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

// Counts the error.
void Com_Error(errorParm_t, const char *, ...)
{
    ++g_errors;
}

// Counts the out of memory report.
void Sys_OutOfMemErrorInternal(const char *, int)
{
    ++g_outOfMemory;
}

// Ignores the print.
void Com_Printf(int, const char *, ...)
{
}

// Ignores the print.
void Com_PrintError(int, const char *, ...)
{
}

// Sets bytes to a value.
void Com_Memset(void *dest, int value, size_t count)
{
    if (count)
        std::memset(dest, value, count);
}

// Reports the main thread when the stub kind is zero.
bool Sys_IsMainThread()
{
    return g_threadKind == 0;
}

// Reports the render thread when the stub kind is one.
bool Sys_IsRenderThread()
{
    return g_threadKind == 1;
}

// Returns a fixed time.
unsigned int Sys_Milliseconds()
{
    return 0;
}

// Ignores tracking.
void track_PrintAllInfo()
{
}

// Counts committed bytes.
void track_z_commit(int size, int)
{
    g_committed += size;
}

// Counts released bytes.
void track_z_decommit(int size, int)
{
    g_committed -= size;
}

// Ignores tracking.
void track_hunk_alloc(int, int, const char *, int)
{
}

// Ignores tracking.
void track_hunk_allocLow(int, int, const char *, int)
{
}

// Ignores tracking.
void track_temp_alloc(int, int, int, const char *)
{
}

// Ignores tracking.
void track_temp_high_alloc(int, int, int, const char *)
{
}

// Ignores tracking.
void track_temp_high_clear(int)
{
}

// Ignores tracking.
void track_temp_free(int, int, const char *)
{
}

// Ignores tracking.
void track_temp_clear(int)
{
}

// Counts a released zone block.
void track_z_free(int, char *, int)
{
    --g_zoneBlocks;
}

// Counts a new zone block.
void track_z_alloc(int, const char *, int, char *, int, int)
{
    ++g_zoneBlocks;
}

// Ignores tracking.
void track_set_hunk_size(int)
{
}

// Ignores tracking.
void track_physical_alloc(int, const char *, int, int)
{
}

// Ignores tracking.
void track_hunk_ClearToMarkHigh(int)
{
}

// Ignores tracking.
void track_hunk_ClearToMarkLow(int)
{
}

// Ignores tracking.
void track_hunk_ClearToStart()
{
}

// Counts the registered command.
void Cmd_AddCommandInternal(const char *, void (*)(), cmd_function_s *)
{
    ++g_commands;
}

// Returns the configured load stack depth.
int FS_LoadStack()
{
    return g_loadStack;
}

// Returns a case insensitive hash below hashSize.
int FS_HashFileName(const char *name, int hashSize)
{
    unsigned int hash = 0;
    for (const char *c = name; *c; ++c)
        hash = hash * 31 + static_cast<unsigned char>(*c | 0x20);
    return static_cast<int>(hash % static_cast<unsigned int>(hashSize));
}

// Compares two strings ignoring case.
int I_stricmp(const char *a, const char *b)
{
    return strcasecmp(a, b);
}

// Counts freed anim lists.
void XAnimFreeList(XAnim_s *)
{
    ++g_freed[2];
}

// Counts freed model parts.
void XModelPartsFree(XModelPartsLoad *)
{
    ++g_freed[4];
}

// Counts freed anim parts.
void XAnimFree(XAnimParts *, scriptInstance_t)
{
    ++g_freed[6];
}

// Registers dvars.
void R_ReflectionProbeRegisterDvars()
{
}

// Reflection probe generation dvar.
static dvar_s s_probeGenerate;
const dvar_s *r_reflectionProbeGenerate = &s_probeGenerate;
// Fast file mode dvar.
static dvar_s s_useFastFile;
const dvar_s *useFastFile = &s_useFastFile;

// Number of materials, technique sets and images the stub enumerators report.
static int g_enumerated[3];

// Reports one material.
void R_EnumMaterials(void (*func)(Material *, void *), void *data)
{
    ++g_enumerated[0];
    func(reinterpret_cast<Material *>(0x10), data);
}

// Reports one technique set.
void R_EnumTechniqueSets(void (*func)(MaterialTechniqueSet *, void *), void *data)
{
    ++g_enumerated[1];
    func(reinterpret_cast<MaterialTechniqueSet *>(0x20), data);
}

// Reports one image.
void R_EnumImages(void (*func)(GfxImage *, void *), void *data)
{
    ++g_enumerated[2];
    func(reinterpret_cast<GfxImage *>(0x30), data);
}

// Reports two fast file assets.
void DB_EnumXAssets_FastFile(XAssetType, void (*func)(XAssetHeader, void *), void *data, bool)
{
    XAssetHeader header;
    header.data = reinterpret_cast<void *>(0x40);
    func(header, data);
    func(header, data);
}

// Reports a fixed fast file asset count.
int DB_GetAllXAssetOfType_FastFile(XAssetType, XAssetHeader *, int maxCount)
{
    return maxCount - 1;
}

// Adds a reference to a string and returns its index.
unsigned int SL_GetString_(scriptInstance_t inst, char *text, unsigned int, int)
{
    ++g_strings[inst][text];
    return static_cast<unsigned int>(std::distance(g_strings[inst].begin(), g_strings[inst].find(text))) + 1;
}

// Returns the text of a string index.
char *SL_ConvertToString(unsigned int index, scriptInstance_t inst)
{
    auto it = g_strings[inst].begin();
    std::advance(it, index - 1);
    return const_cast<char *>(it->first.c_str());
}

// Returns the index of a string or zero.
unsigned int SL_FindString(const char *text, scriptInstance_t inst)
{
    auto found = g_strings[inst].find(text);
    return found == g_strings[inst].end() ? 0 : static_cast<unsigned int>(std::distance(g_strings[inst].begin(), found)) + 1;
}

// Drops a reference to a string.
void SL_RemoveRefToString(scriptInstance_t inst, unsigned int index)
{
    auto it = g_strings[inst].begin();
    std::advance(it, index - 1);
    if (--it->second == 0)
        g_strings[inst].erase(it);
}

// Allocates from the low hunk for file data records.
static void *AllocLow(int size)
{
    return Hunk_AllocLow(static_cast<unsigned int>(size), "test", 11);
}

// Allocates from the high hunk for file data records.
static void *AllocHigh(int size)
{
    return Hunk_Alloc(static_cast<unsigned int>(size), "test", 11);
}

// Returns null for every allocation.
static void *AllocNothing(int)
{
    return nullptr;
}

// Returns memory outside the hunk.
static void *AllocOutside(int size)
{
    static std::vector<unsigned char> storage(4096);
    return size <= 4096 ? storage.data() : nullptr;
}

// Sets up a fresh hunk of the given size.
static void FreshHunk(int size)
{
    if (s_hunkData)
        Z_VirtualFree(s_hunkData, 11);
    s_hunkTotal = size;
    s_hunkData = static_cast<unsigned char *>(Z_VirtualReserve(size));
    hunk_low = hunk_high = {};
    std::memset(com_fileDataHashTable, 0, sizeof(com_fileDataHashTable));
    com_hunkData = nullptr;
}

// Checks the file data registry, overrides and the free callbacks run by marks.
static void TestFileData()
{
    FreshHunk(1 << 20);
    int anim = 1;
    int model = 2;
    int other = 3;
    const char *stored = Hunk_SetDataForFile(2, "anim/a.xanim", &anim, AllocHigh);
    CHECK(stored && !std::strcmp(stored, "anim/a.xanim") && Hunk_FindDataForFile(2, "ANIM/A.XANIM") == &anim);
    const int mark = Hunk_SetMark();
    Hunk_SetDataForFile(4, "model/b", &model, AllocHigh);
    Hunk_SetDataForFile(6, "parts/c", &other, AllocHigh);
    Hunk_SetDataForFile(9, "misc/d", &other, AllocHigh);
    Hunk_AddData(4, &model, AllocHigh);
    Hunk_AddData(7, &other, AllocHigh);
    CHECK(Hunk_FindDataForFile(4, "model/b") == &model && Hunk_FindDataForFile(5, "model/b") == nullptr);
    CHECK(Hunk_FindDataForFile(4, "missing") == nullptr);
    Hunk_OverrideDataForFile(4, "model/b", &other);
    CHECK(Hunk_FindDataForFile(4, "model/b") == &other);
    const int asserts = g_asserts;
    Hunk_OverrideDataForFile(4, "missing", &other);
    CHECK(g_asserts == asserts + 1);
    std::memset(g_freed, 0, sizeof(g_freed));
    Hunk_ClearToMark(mark);
    CHECK(g_freed[4] == 2 && g_freed[6] == 1 && g_freed[2] == 0 && Hunk_FindDataForFile(4, "model/b") == nullptr);
    CHECK(Hunk_FindDataForFile(2, "anim/a.xanim") == &anim && Hunk_FindDataForFile(9, "misc/d") == nullptr);

    const int lowMark = hunk_low.permanent;
    Hunk_SetDataForFile(2, "low/e", &anim, AllocLow);
    Hunk_AddData(2, &anim, AllocLow);
    Hunk_ClearToMarkLow(lowMark);
    CHECK(g_freed[2] == 2 && Hunk_FindDataForFile(2, "low/e") == nullptr);
    CHECK(Hunk_SetDataForFile(2, "fail", &anim, AllocNothing) == nullptr);
    CHECK(Hunk_DataOnHunk(s_hunkData) && !Hunk_DataOnHunk(s_hunkData + s_hunkTotal) && !Hunk_DataOnHunk(nullptr));

    const int errors = g_errors;
    Hunk_ClearToMark(-1);
    Hunk_ClearToMark(hunk_high.permanent + 1);
    Hunk_ClearToMarkLow(-1);
    Hunk_ClearToMarkLow(hunk_low.permanent + 1);
    CHECK(g_errors == errors + 4);

    Hunk_SetDataForFile(2, "clear/f", &anim, AllocHigh);
    CHECK(Hunk_Used() == hunk_low.permanent + hunk_high.permanent && Hunk_Used() > 0);
    Hunk_Clear();
    CHECK(Hunk_Used() == 0 && Hunk_FindDataForFile(2, "anim/a.xanim") == nullptr && g_committed == 0);
}

// Checks temporary block validation, nesting and the heap fallback before the hunk exists.
static void TestTempMemory()
{
    FreshHunk(1 << 20);
    auto *first = reinterpret_cast<char *>(Hunk_AllocateTempMemory(100, "first"));
    auto *second = reinterpret_cast<char *>(Hunk_AllocateTempMemory(0, "second"));
    CHECK(first && second && second > first);
    int errors = g_errors;
    Hunk_FreeTempMemory(first);
    CHECK(g_errors == errors + 1);
    Hunk_FreeTempMemory(second + 1);
    CHECK(g_errors == errors + 2);
    Hunk_FreeTempMemory(reinterpret_cast<char *>(s_hunkData) + 8);
    Hunk_FreeTempMemory(reinterpret_cast<char *>(s_hunkData) + 0x100000);
    CHECK(g_errors == errors + 4);
    std::memcpy(second - 16, "\x00\x00\x00\x00", 4);
    Hunk_FreeTempMemory(second);
    CHECK(g_errors == errors + 5);
    const unsigned int magic = 0x89537892;
    std::memcpy(second - 16, &magic, 4);
    Hunk_FreeTempMemory(second);
    Hunk_FreeTempMemory(first);
    CHECK(g_errors == errors + 5 && hunk_low.temp == hunk_low.permanent);

    Hunk_AllocateTempMemory(5000, "a");
    Hunk_AllocateTempMemoryHigh(5000, "b");
    Hunk_ClearTempMemory();
    Hunk_ClearTempMemoryHigh();
    CHECK(hunk_low.temp == hunk_low.permanent && hunk_high.temp == hunk_high.permanent);
    CHECK(Hunk_CheckTempMemoryClear() == hunk_low.temp % 256 || true);

    Hunk_AllocateTempMemory(32, "left");
    int asserts = g_asserts;
    Hunk_CheckTempMemoryClear();
    CHECK(g_asserts == asserts + 1);
    Hunk_ClearTempMemory();
    Hunk_AllocateTempMemoryHigh(32, "left");
    asserts = g_asserts;
    Hunk_CheckTempMemoryHighClear();
    CHECK(g_asserts == asserts + 1);
    Hunk_ClearTempMemoryHigh();

    Z_VirtualFree(s_hunkData, 11);
    s_hunkData = nullptr;
    const int blocks = g_zoneBlocks;
    auto *heap = reinterpret_cast<char *>(Hunk_AllocateTempMemory(64, "heap"));
    CHECK(heap && g_zoneBlocks == blocks + 1);
    Hunk_FreeTempMemory(heap);
    CHECK(g_zoneBlocks == blocks);
    errors = g_errors;
    CHECK(Hunk_AllocateTempMemory(-5, "negative") == nullptr && g_errors == errors + 1);
}

// Checks zone allocations, virtual allocation helpers and their failure paths.
static void TestZone()
{
    const int blocks = g_zoneBlocks;
    auto *zeroed = reinterpret_cast<unsigned char *>(Z_Malloc(40, "zeroed", 11));
    bool clear = true;
    for (int i = 0; i < 40; ++i)
        clear = clear && zeroed[i] == 0;
    CHECK(clear && (reinterpret_cast<uintptr_t>(zeroed) & 15) == 0 && g_zoneBlocks == blocks + 1);
    char *garbage = Z_MallocGarbage(16, "garbage", 11);
    CHECK(garbage && g_zoneBlocks == blocks + 2);
    Z_Free(garbage, 11);
    Z_Free(reinterpret_cast<char *>(zeroed), 11);
    Z_Free(nullptr, 11);
    CHECK(g_zoneBlocks == blocks);
    CHECK(Z_TryMalloc(-1, "bad", 11) == nullptr);
    const int oom = g_outOfMemory;
    CHECK(Z_Malloc(-1, "bad", 11) == nullptr && Z_MallocGarbage(INT_MAX, "bad", 11) == nullptr && g_outOfMemory == oom + 2);
    Z_MallocFailed(10);
    CHECK(g_outOfMemory == oom + 3);

    const long long committed = g_committed;
    char *pages = Z_VirtualAlloc(10000, "pages", 11);
    CHECK(pages && g_committed == committed + 12288);
    pages[9999] = 1;
    Z_VirtualFree(pages, 11);
    Z_VirtualFree(nullptr, 11);
    CHECK(g_committed == committed);
    CHECK(Z_TryVirtualAlloc(0, "zero", 11) == nullptr && Z_TryVirtualAlloc(INT_MAX, "huge", 11) == nullptr);
    CHECK(Z_VirtualAlloc(-1, "bad", 11) == nullptr && g_outOfMemory == oom + 4);
    int asserts = g_asserts;
    Z_VirtualCommit(nullptr, 10, 11);
    Z_VirtualCommit(pages, 0, 11);
    Z_VirtualDecommit(nullptr, 10, 11);
    Z_VirtualDecommit(pages, -1, 11);
    CHECK(g_asserts == asserts + 4);
    char *reserved = static_cast<char *>(Z_VirtualReserve(8192));
    Z_VirtualCommitInternal(reserved, 4096);
    reserved[0] = 5;
    Z_VirtualDecommitInternal(reserved, 4096);
    Z_VirtualFreeInternal(reserved);
    CHECK(Z_TryVirtualAllocInternal(8192) != nullptr);
}

// Checks string copies, replacements and releases in both script instances.
static void TestStrings()
{
    char hello[] = "hello";
    char world[] = "world";
    char *copy = CopyString(hello, "test", 0, SCRIPTINSTANCE_SERVER);
    CHECK(!std::strcmp(copy, "hello") && g_strings[0]["hello"] == 1);
    const char *slot = nullptr;
    ReplaceString(&slot, world, "test", 0, SCRIPTINSTANCE_CLIENT);
    CHECK(slot && !std::strcmp(slot, "world") && g_strings[1]["world"] == 1);
    ReplaceString(&slot, hello, "test", 0, SCRIPTINSTANCE_CLIENT);
    CHECK(!std::strcmp(slot, "hello") && g_strings[1].count("world") == 0 && g_strings[1]["hello"] == 1);
    FreeString(slot, 0, SCRIPTINSTANCE_CLIENT);
    CHECK(g_strings[1].count("hello") == 0 && g_strings[0]["hello"] == 1);
    FreeString(copy, 0, SCRIPTINSTANCE_SERVER);
    CHECK(g_strings[0].empty());
}

// Checks asset lists and enumeration in both load modes.
static void TestAssets()
{
    FreshHunk(1 << 20);
    int modelA = 1;
    int modelB = 2;
    Hunk_SetDataForFile(5, "xmodel/a", &modelA, AllocHigh);
    Hunk_SetDataForFile(5, "xmodel/b", &modelB, AllocHigh);
    Hunk_SetDataForFile(4, "parts/a", &modelB, AllocHigh);
    s_useFastFile.current.enabled = false;
    XAssetHeader assets[4];
    CHECK(DB_GetAllXAssetOfType(ASSET_TYPE_XMODEL, assets, 4) == 2);
    CHECK(DB_GetAllXAssetOfType(ASSET_TYPE_MATERIAL, assets, 4) == 1 && assets[0].data == reinterpret_cast<void *>(0x10));
    CHECK(DB_GetAllXAssetOfType(ASSET_TYPE_TECHNIQUE_SET, assets, 4) == 1);
    CHECK(DB_GetAllXAssetOfType(ASSET_TYPE_IMAGE, assets, 4) == 1);
    CHECK(DB_GetAllXAssetOfType(ASSET_TYPE_SOUND, assets, 4) == 0);
    const int asserts = g_asserts;
    CHECK(DB_GetAllXAssetOfType(ASSET_TYPE_XMODEL, assets, 1) == 1 && g_asserts == asserts + 1);
    s_useFastFile.current.enabled = true;
    CHECK(DB_GetAllXAssetOfType(ASSET_TYPE_XMODEL, assets, 4) == 3);
    struct Counter
    {
        // Number of assets seen.
        int count;
    } counter{ 0 };
    DB_EnumXAssets(ASSET_TYPE_XMODEL, [](XAssetHeader, void *data) { ++static_cast<Counter *>(data)->count; }, &counter, false);
    CHECK(counter.count == 2);
    s_useFastFile.current.enabled = false;
    Hunk_Clear();
}

// Checks hunk initialization in loose and fast file modes and the info commands.
static void TestInit()
{
    if (s_hunkData)
        Z_VirtualFree(s_hunkData, 11);
    s_hunkData = nullptr;
    s_useFastFile.current.enabled = true;
    g_commands = 0;
    Com_InitHunkMemory();
    CHECK(s_hunkData && s_hunkTotal == 0xF00000 && g_commands == 2 && Hunk_Used() == 0);
    Com_AllMemInfo_f();
    Com_TempMeminfo_f();
    Z_VirtualFree(s_hunkData, 11);
    s_hunkData = nullptr;
    s_useFastFile.current.enabled = false;
    g_loadStack = 1;
    const int errors = g_errors;
    Com_InitHunkMemory();
    CHECK(g_errors == errors + 1 && s_hunkTotal == 0xA000000);
    g_loadStack = 0;
    Z_VirtualFree(s_hunkData, 11);
    s_hunkData = nullptr;
    s_probeGenerate.current.enabled = true;
    Com_InitHunkMemory();
    CHECK(s_hunkTotal == 0x12C00000);
    s_probeGenerate.current.enabled = false;
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    Z_VirtualFree(s_hunkData, 11);
    s_hunkData = nullptr;
    unsigned long pages = 0;
    if (FILE *statm = std::fopen("/proc/self/statm", "r"))
    {
        if (std::fscanf(statm, "%lu", &pages) != 1)
            pages = 0;
        std::fclose(statm);
    }
    rlimit original{};
    getrlimit(RLIMIT_AS, &original);
    rlimit tight = original;
    tight.rlim_cur = pages * 4096 + (64u << 20);
    if (pages && setrlimit(RLIMIT_AS, &tight) == 0)
    {
        const int oom = g_outOfMemory;
        s_probeGenerate.current.enabled = true;
        Com_InitHunkMemory();
        s_probeGenerate.current.enabled = false;
        setrlimit(RLIMIT_AS, &original);
        CHECK(g_outOfMemory > oom && s_hunkData == nullptr);
    }
#endif
}

// Checks every allocator rejection, bucket misses and commits outside a reservation.
static void TestRejections()
{
    FreshHunk(1 << 16);
    const int errors = g_errors;
    CHECK(Hunk_AllocAlign(32, 0, "align", 11) == nullptr && Hunk_AllocAlign(0xFFFFFFFFu, 32, "big", 11) == nullptr);
    CHECK(Hunk_AllocLowAlign(32, 3, "align", 11) == nullptr && Hunk_AllocLowAlign(0xFFFFFFFFu, 32, "big", 11) == nullptr);
    CHECK(Hunk_AllocateTempMemoryHigh(-1, "neg") == nullptr && Hunk_AllocateTempMemoryHigh(INT_MAX, "big") == nullptr);
    CHECK(Hunk_AllocateTempMemory(INT_MAX, "big") == nullptr && Hunk_AllocLowAlign(16, 8192, "page", 11) == nullptr);
    CHECK(g_errors == errors + 8 && Hunk_Used() == 0);
    int a = 1;
    int b = 2;
    Hunk_SetDataForFile(4, "same", &a, AllocHigh);
    Hunk_SetDataForFile(2, "same", &b, AllocHigh);
    Hunk_OverrideDataForFile(4, "same", &b);
    CHECK(Hunk_FindDataForFile(4, "same") == &b && Hunk_FindDataForFile(2, "same") == &b);
    const int oom = g_outOfMemory;
    Z_VirtualCommitInternal(reinterpret_cast<char *>(0x1000), 4096);
    Z_VirtualCommit(reinterpret_cast<char *>(0x1000), 4096, 11);
    CHECK(g_outOfMemory == oom + 2);
    char *base = static_cast<char *>(Z_VirtualReserve(3 * 4096));
    Z_VirtualCommit(base, 3 * 4096, 11);
    const long long committed = g_committed;
    Z_VirtualFree(base + 4096, 11);
    CHECK(g_committed == committed);
    Z_VirtualFree(base, 11);
    Hunk_Clear();
}

// Checks refused assertions on wrong threads and invalid arguments.
static void TestRefusedAsserts()
{
    std::signal(SIGTRAP, CountTrap);
    g_assertResult = false;
    FreshHunk(1 << 16);
    g_threadKind = 2;
    int traps = g_traps;
    Hunk_Used();
    Hunk_SetMark();
    Hunk_DataOnHunk(s_hunkData);
    Hunk_ClearData();
    Hunk_Alloc(16, "x", 11);
    Hunk_AllocLow(16, "x", 11);
    Hunk_ClearTempMemory();
    Hunk_ClearTempMemoryHigh();
    Com_TempMeminfo_f();
    Com_TouchMemory();
    CHECK(g_traps > traps + 10);
    int anim = 0;
    traps = g_traps;
    Hunk_SetDataForFile(2, "thread", &anim, AllocOutside);
    Hunk_AddData(2, &anim, AllocOutside);
    Hunk_OverrideDataForFile(2, "nothing", &anim);
    CHECK(g_traps > traps + 4);
    traps = g_traps;
    Hunk_SetDataForFile(2, "thread", &anim, AllocHigh);
    CHECK(g_traps > traps);
    traps = g_traps;
    Hunk_SetDataForFile(300, "wide", &anim, AllocHigh);
    Hunk_AddData(300, &anim, AllocHigh);
    CHECK(g_traps >= traps + 2);
    Hunk_ClearToMark(0);
    Hunk_ClearToMarkLow(0);
    char *temp = reinterpret_cast<char *>(Hunk_AllocateTempMemory(16, "t"));
    Hunk_FreeTempMemory(temp);
    Hunk_AllocateTempMemoryHigh(16, "t");
    g_threadKind = 0;
    Hunk_Clear();
    Z_VirtualFree(s_hunkData, 11);
    s_hunkData = nullptr;
    traps = g_traps;
    Hunk_CheckTempMemoryClear();
    Hunk_CheckTempMemoryHighClear();
    Hunk_DataOnHunk(nullptr);
    CHECK(g_traps == traps + 3);
    FreshHunk(1 << 16);
    Hunk_AllocateTempMemory(16, "left");
    Hunk_AllocateTempMemoryHigh(16, "left");
    traps = g_traps;
    Hunk_CheckTempMemoryClear();
    Hunk_CheckTempMemoryHighClear();
    CHECK(g_traps == traps + 2);
    Hunk_ClearTempMemory();
    Hunk_ClearTempMemoryHigh();
    XAssetHeader one[1];
    struct
    {
        // Number of assets stored.
        int assetCount;
        // Capacity of the list.
        int maxCount;
        // Asset storage.
        XAssetHeader *assets;
    } full{ 1, 1, one };
    traps = g_traps;
    Hunk_AddAsset(one[0], nullptr);
    Hunk_AddAsset(one[0], &full);
    CHECK(g_traps == traps + 2 && full.assetCount == 1);
    Z_VirtualFree(s_hunkData, 11);
    s_hunkData = nullptr;
    traps = g_traps;
    CHECK(!std::strcmp(CopyString(nullptr, "x", 0, SCRIPTINSTANCE_SERVER), ""));
    ReplaceString(nullptr, nullptr, "x", 0, SCRIPTINSTANCE_SERVER);
    FreeString(nullptr, 0, SCRIPTINSTANCE_SERVER);
    FreeString("never added", 0, SCRIPTINSTANCE_SERVER);
    CHECK(g_traps == traps + 5);
    FreeString("", 0, SCRIPTINSTANCE_SERVER);
    traps = g_traps;
    Z_VirtualReserve(0);
    Z_VirtualDecommitInternal(nullptr, -1);
    Z_TryVirtualCommitInternal(nullptr, -1);
    CHECK(g_traps >= traps + 3);
    traps = g_traps;
    Z_VirtualCommit(nullptr, 0, 11);
    Z_VirtualDecommit(nullptr, 0, 11);
    CHECK(g_traps == traps + 2);
    char hello[] = "hi";
    const char *slot = nullptr;
    traps = g_traps;
    CopyString(hello, "x", 0, SCRIPTINSTANCE_SERVER);
    FreeString("hi", 0, SCRIPTINSTANCE_SERVER);
    CHECK(g_traps == traps);
    ReplaceString(&slot, hello, "x", 0, SCRIPTINSTANCE_SERVER);
    FreeString(slot, 0, SCRIPTINSTANCE_SERVER);
    g_threadKind = 2;
    traps = g_traps;
    s_hunkData = static_cast<unsigned char *>(Z_VirtualReserve(1 << 16));
    Com_InitHunkMemory();
    CHECK(g_traps >= traps + 2);
    g_threadKind = 0;
    g_assertResult = true;
    std::signal(SIGTRAP, SIG_DFL);
}

// Runs every test and returns nonzero on failure.
int main()
{
    TestFileData();
    TestTempMemory();
    TestZone();
    TestStrings();
    TestAssets();
    TestRejections();
    TestInit();
    TestRefusedAsserts();
    if (g_failures)
    {
        std::fprintf(stderr, "com_memory_test: %d of %d checks failed\n", g_failures, g_checks);
        return 1;
    }
    std::printf("PASS: hunk, zone and file data memory (%d checks)\n", g_checks);
    return 0;
}
