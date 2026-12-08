#include <qcommon/common.h>
#include <qcommon/mem_track.h>
#include <universal/com_memory.h>
#include <Windows.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

extern hunkUsed_t hunk_low;
extern hunkUsed_t hunk_high;
extern unsigned char *s_hunkData;
extern int s_hunkTotal;

namespace
{
constexpr int page = 4096;
int committed;
unsigned int touchedSum;
struct Drop {};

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
void Sys_OutOfMemErrorInternal(const char *, int) { std::abort(); }
void Com_Error(errorParm_t code, const char *, ...)
{
    Check(code == ERR_DROP, "recoverable allocation error");
    throw Drop{};
}
bool Sys_IsMainThread() { return true; }
bool Sys_IsRenderThread() { return false; }
void track_PrintAllInfo() {}
void track_z_commit(int size, int) { committed += size; }
void track_z_decommit(int size, int) { committed -= size; }
void track_hunk_alloc(int, int, const char *, int) {}
void track_hunk_allocLow(int, int, const char *, int) {}
void track_temp_alloc(int, int, int, const char *) {}
void track_temp_high_alloc(int, int, int, const char *) {}
void track_temp_high_clear(int) {}
void track_temp_free(int, int, const char *) {}
void track_z_free(int, char *, int) { std::abort(); }
void track_z_alloc(int, const char *, int, char *, int, int) { std::abort(); }
void Com_Memset(void *, int, size_t) { std::abort(); }
void Com_PrintError(int, const char *, ...) { std::abort(); }
unsigned int Sys_Milliseconds() { return 0; }
void Com_Printf(int, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    va_arg(args, unsigned int);
    touchedSum = va_arg(args, unsigned int);
    va_end(args);
}

static void CheckVirtualMemory()
{
    auto *base = static_cast<char *>(Z_VirtualReserve(5 * page));
    Check(base, "reserve five pages");
    Z_VirtualCommit(base, 3 * page, 11);
    Check(committed == 3 * page, "commit accounting uses the native query structure");
    Z_VirtualCommit(base + 2 * page, 2 * page, 11);
    Check(committed == 4 * page, "a repeated commit only counts newly committed pages");
    Z_VirtualDecommit(base + page, 2 * page, 11);
    Check(committed == 2 * page, "decommit from the middle of a region");
    Z_VirtualDecommit(base + 2 * page, page, 11);
    Check(committed == 2 * page, "a repeated decommit has no accounting effect");
    Z_VirtualDecommit(base + 3 * page, 3 * page, 11);
    Check(committed == 2 * page, "a failed decommit leaves the accounting intact");
    Z_VirtualFree(base, 11);
    Check(committed == 0, "release counts the committed islands in the reservation");
}

template<class Allocate>
static void CheckRejectedAllocation(Allocate allocate)
{
    const auto low = hunk_low;
    const auto high = hunk_high;
    const int bytes = committed;
    bool dropped = false;
    try
    {
        allocate();
    }
    catch (const Drop &)
    {
        dropped = true;
    }
    Check(dropped, "reject an allocation larger than the shared arena");
    Check(hunk_low.permanent == low.permanent && hunk_low.temp == low.temp &&
          hunk_high.permanent == high.permanent && hunk_high.temp == high.temp && committed == bytes,
          "a rejected allocation leaves both cursors and page accounting intact");
}

static void CheckHunkMemory()
{
    s_hunkTotal = 4 * page;
    s_hunkData = static_cast<unsigned char *>(Z_VirtualReserve(s_hunkTotal));
    Check(s_hunkData, "reserve shared hunk");
    auto *low = Hunk_AllocLowAlign(33, 32, "low", 11);
    auto *high = Hunk_AllocAlign(17, 64, "high", 11);
    Check(low == s_hunkData, "allocate from the low arena");
    Check(high == s_hunkData + s_hunkTotal - 64,
          "align the high allocation");
    const unsigned int lowWord = 17, highWord = 23;
    memcpy(low, &lowWord, sizeof(lowWord));
    memcpy(high, &highWord, sizeof(highWord));
    Com_TouchMemory();
    Check(touchedSum == lowWord + highWord, "touch both permanent arenas without reading the unused gap");
    CheckRejectedAllocation([] { Hunk_AllocAlign(std::numeric_limits<unsigned>::max(), 64, "large", 11); });
    CheckRejectedAllocation([] { Hunk_AllocLowAlign(std::numeric_limits<unsigned>::max(), 32, "large", 11); });
    CheckRejectedAllocation([] { Hunk_AllocateTempMemoryHigh(std::numeric_limits<int>::max(), "large"); });
    CheckRejectedAllocation([] { Hunk_AllocateTempMemory(std::numeric_limits<int>::max(), "large"); });
    CheckRejectedAllocation([] { Hunk_AllocateTempMemoryHigh(-1, "negative"); });
    CheckRejectedAllocation([] { Hunk_AllocateTempMemory(-1, "negative"); });
    CheckRejectedAllocation([] { Hunk_AllocAlign(32, 0, "bad alignment", 11); });
    CheckRejectedAllocation([] { Hunk_AllocLowAlign(32, 3, "bad alignment", 11); });
    Check(!Z_TryMallocGarbage(-1, "negative", 11) &&
          !Z_TryMallocGarbage(std::numeric_limits<int>::max(), "oversized", 11),
          "the heap allocator rejects unrepresentable sizes before allocating");

    const int oldLow = hunk_low.temp;
    auto *temp = reinterpret_cast<char *>(Hunk_AllocateTempMemory(page, "temporary"));
    Check(temp == reinterpret_cast<char *>(s_hunkData + 64) && committed == 3 * page,
          "valid temporary allocation commits through the next page after a rejected request");
    temp[page - 1] = 1;
    Hunk_FreeTempMemory(temp);
    Check(hunk_low.temp == oldLow && committed == 2 * page, "freeing temporary memory restores its cursor and pages");
    Z_VirtualFree(s_hunkData, 11);
    Check(committed == 0, "release the entire hunk");
}

static void CheckSharedPage()
{
    s_hunkTotal = page;
    s_hunkData = static_cast<unsigned char *>(Z_VirtualReserve(s_hunkTotal));
    hunk_low = hunk_high = {};
    auto *high = static_cast<unsigned char *>(Hunk_AllocateTempMemoryHigh(32, "high"));
    auto *low = reinterpret_cast<char *>(Hunk_AllocateTempMemory(32, "low"));
    high[0] = 23;
    Hunk_FreeTempMemory(low);
    Check(committed == page && high[0] == 23, "freeing low temporary memory keeps the high arena's page");
    low = reinterpret_cast<char *>(Hunk_AllocateTempMemory(32, "low"));
    low[0] = 42;
    Hunk_ClearTempMemoryHigh();
    Check(committed == page && low[0] == 42, "clearing high temporary memory keeps the low arena's page");
    Hunk_FreeTempMemory(low);
    Check(committed == 0, "the final temporary block releases the shared page");
    Z_VirtualFree(s_hunkData, 11);
}

int main()
{
    CheckVirtualMemory();
    CheckHunkMemory();
    CheckSharedPage();
    std::puts("PASS: virtual page accounting and hunk allocation bounds");
}
