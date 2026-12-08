#include <qcommon/common.h>
#include <qcommon/mem_track.h>
#include <universal/physicalmemory.h>
#include <Windows.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <limits>

extern bool g_physicalMemoryInit;
extern PhysicalMemory g_mem;

namespace
{
int trackedRelease;
double totalFreedMiB;
struct OutOfMemory {};
struct InvalidAllocation {};

void Check(bool valid, const char *message)
{
    if (!valid)
    {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}
}

bool Assert_MyHandler(const char *, int, int, const char *, ...) { std::abort(); }
void Com_Error(errorParm_t, const char *, ...) { throw InvalidAllocation{}; }
void Com_PrintError(int, const char *, ...) {}
void Com_Printf(int, const char *, ...) {}
void Sys_OutOfMemErrorInternal(const char *, int) { throw OutOfMemory{}; }
char *GetCommandLineA() { std::abort(); }
const char *I_stristr(const char *, const char *) { std::abort(); }
void *VirtualAlloc(void *, SIZE_T, DWORD, DWORD) { std::abort(); }
void track_PrintInfo() { std::abort(); }
void track_flush_physical_alloc(const char *, unsigned char) {}
void track_physical_alloc(int size, const char *, int, int) { trackedRelease = size; }
void tlPrintf(const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    totalFreedMiB = va_arg(arguments, double);
    va_end(arguments);
}

static void CheckAllocationBounds()
{
    alignas(64) unsigned char storage[257]{};
    PMem_InitPhysicalMemory(&g_mem, "fixture", storage + 1, 256);
    g_physicalMemoryInit = true;
    constexpr unsigned huge = (std::numeric_limits<unsigned>::max)();
    for (unsigned arena = 0; arena < 2; ++arena)
    {
        bool rejected = false;
        try
        {
            _PMem_AllocNamed(huge, 1, 0, arena, "oversized", TRACK_TEMP);
        }
        catch (const OutOfMemory &)
        {
            rejected = true;
        }
        Check(rejected, "reject a request that wraps 32-bit arena arithmetic");
        Check(g_mem.prim[0].pos == 0 && g_mem.prim[1].pos == 256, "failure preserves both arena cursors");
        Check(PMem_GetOverAllocatedSize() == (std::numeric_limits<int>::max)(), "saturate the error's legacy byte count");
    }

    auto *low = _PMem_AllocNamed(17, 16, 0, 0, "low", TRACK_TEMP);
    auto *high = _PMem_AllocNamed(31, 32, 0, 1, "high", TRACK_TEMP);
    Check(low == storage + 16 && high == storage + 224, "align the returned pointers in both directions");
    Check(g_mem.prim[0].pos == 32 && g_mem.prim[1].pos == 223, "include alignment padding in both arena cursors");
    Check(PMem_GetOverAllocatedSize() == 0, "a valid allocation clears the prior shortage");

    bool rejected = false;
    try
    {
        _PMem_AllocNamed(8, 3, 0, 0, "bad alignment", TRACK_TEMP);
    }
    catch (const InvalidAllocation &)
    {
        rejected = true;
    }
    Check(rejected, "reject a non-power-of-two alignment");
    auto *exact = _PMem_AllocNamed(191, 1, 0, 0, "exact fit", TRACK_TEMP);
    Check(exact == low + 17 && g_mem.prim[0].pos == g_mem.prim[1].pos, "allow an exact fit between the arenas");
}

static void CheckAllocationStack()
{
    PhysicalMemoryPrim arena{};
    arena.pos = 96;
    arena.allocListCount = ARRAY_COUNT(arena.allocList);
    bool rejected = false;
    try
    {
        PMem_BeginAllocInPrim(&arena, "overflow", TRACK_TEMP);
    }
    catch (const InvalidAllocation &)
    {
        rejected = true;
    }
    Check(rejected && arena.pos == 96 && !arena.allocName && arena.allocListCount == ARRAY_COUNT(arena.allocList),
          "a full allocation stack rejects a new group without modifying the arena");

    rejected = false;
    try
    {
        PMem_FreeIndex(&arena, arena.allocListCount, 0);
    }
    catch (const InvalidAllocation &)
    {
        rejected = true;
    }
    Check(rejected && arena.pos == 96, "reject an out-of-range free before dereferencing its record");
}

int main()
{
    CheckAllocationBounds();
    CheckAllocationStack();
    PhysicalMemoryPrim low{};
    low.pos = 160;
    low.allocListCount = 3;
    low.allocList[0] = {"first", 0};
    low.allocList[1] = {"second", 64};
    low.allocList[2] = {"third", 128};
    PMem_FreeIndex(&low, 2, 0);
    Check(low.pos == 128 && low.allocListCount == 2 && low.allocList[1].name,
          "reclaiming the top allocation preserves the previous live allocation");
    Check(trackedRelease == -32, "the low arena reports a negative tracking delta");

    PhysicalMemoryPrim high{};
    high.pos = 768;
    high.allocListCount = 2;
    high.allocList[0] = {"held", 1024};
    high.allocList[1] = {"release", 896};
    PMem_FreeIndex(&high, 1, 1);
    Check(high.pos == 896 && high.allocListCount == 1, "reclaim to the previous high arena cursor");
    Check(trackedRelease == -128 && totalFreedMiB == 160.0 / 1048576.0,
          "the high arena releases bytes and adds them to the cumulative total");

    high.pos = 0;
    high.allocList[0] = {"large", 3u << 30};
    PMem_FreeIndex(&high, 0, 1);
    Check(high.pos == 3u << 30 && high.allocListCount == 0 && totalFreedMiB == 3072.0 + 160.0 / 1048576.0,
          "cumulative accounting survives a release larger than 2 GiB");

    std::puts("PASS: physical memory allocation and release on both arenas");
}
