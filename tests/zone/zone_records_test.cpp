// Edge case tests for 32-bit record expansion, offset mapping, delayed streams, stream bookkeeping and their errors.
#include <database/db_layout_tables.h>
#include <database/db_stream.h>
#include <database/db_stream_load.h>
#include <database/db_registry.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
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

extern unsigned int g_streamPosIndex;
extern unsigned int g_streamDelayIndex;
extern unsigned int g_streamPosStackIndex;
extern StreamDelayInfo g_streamDelayArray[4096];

// Bytes of the 32-bit image the stub reader serves.
static std::vector<unsigned char> g_file;
// Read position in the image.
static size_t g_filePos;
// Number of Com_Error calls.
static int g_errors;
// Text of the last Com_Error call.
static std::string g_lastError;

// Copies the next size bytes of the image or zeros past its end.
void DB_LoadXFileData(unsigned char *pos, int size)
{
    for (int i = 0; i < size; ++i)
        pos[i] = g_filePos < g_file.size() ? g_file[g_filePos++] : 0;
}

// Copies a terminated string from the image and returns its length with the terminator.
unsigned char *DB_LoadXFileDataNullTerminated(unsigned char *pos)
{
    unsigned char *start = pos;
    do
        DB_LoadXFileData(pos, 1);
    while (*pos++);
    return reinterpret_cast<unsigned char *>(pos - start);
}

// Lets execution continue after an assertion.
bool Assert_MyHandler(const char *, int, int, const char *, ...)
{
    return true;
}

// Counts the error and records its text.
void Com_Error(errorParm_t, const char *fmt, ...)
{
    ++g_errors;
    char text[512];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    g_lastError = text;
}

// Returns a script string id derived from the text.
unsigned int SL_GetString(char *text, unsigned int, scriptInstance_t)
{
    return 100 + static_cast<unsigned int>(std::strlen(text));
}

// Appends a little endian 32-bit value to the image.
static void Put32(uint32_t value)
{
    for (int i = 0; i < 4; ++i)
        g_file.push_back(static_cast<unsigned char>(value >> (8 * i)));
}

// Returns the fastfile offset of a 32-bit position in a block.
static uint32_t ZoneOffset(unsigned int block, unsigned int pos32)
{
    return ((block << 29) | pos32) + 1;
}

// Inner record: an int, a pointer and an MSVC long.
static const DbLayoutOp s_innerOps[] = {
    { DB_LAYOUT_COPY, 0, 0, 1, 4, 4, nullptr },
    { DB_LAYOUT_PTR, 4, 8, 1, 4, 8, nullptr },
    { DB_LAYOUT_COPY, 8, 16, 1, 4, 8, nullptr },
};
// Layout of the inner record.
static const DbLayout s_inner = { "Inner", 12, 24, s_innerOps, 3 };
// Outer record: a short, padding, two inner records, two pointers and a trailing byte array.
static const DbLayoutOp s_outerOps[] = {
    { DB_LAYOUT_COPY, 0, 0, 1, 2, 2, nullptr },
    { DB_LAYOUT_RECORD, 4, 8, 2, 12, 24, &s_inner },
    { DB_LAYOUT_PTR, 28, 56, 2, 4, 8, nullptr },
    { DB_LAYOUT_COPY, 36, 72, 4, 1, 1, nullptr },
};
// Layout of the outer record.
static const DbLayout s_outer = { "Outer", 40, 80, s_outerOps, 4 };

// Reads a value of type T at offset of native.
template <typename T>
static T At(const unsigned char *native, size_t offset)
{
    T value;
    std::memcpy(&value, native + offset, sizeof(value));
    return value;
}

// Builds a 32-bit outer record image with recognisable values.
static std::vector<unsigned char> OuterImage(int16_t tag, int32_t first, int32_t negativeLong)
{
    g_file.clear();
    g_filePos = 0;
    Put32(static_cast<uint16_t>(tag) | 0xAB0000u);
    Put32(static_cast<uint32_t>(first));
    Put32(0xFFFFFFFFu);
    Put32(static_cast<uint32_t>(negativeLong));
    Put32(7);
    Put32(ZoneOffset(4, 8));
    Put32(0x7FFFFFFFu);
    Put32(0xFFFFFFFEu);
    Put32(0);
    g_file.insert(g_file.end(), { 'a', 'b', 'c', 'd' });
    return g_file;
}

// Checks record expansion, sign extension, pointer widening, truncated heads and offset mapping.
static void TestLayouts()
{
    const std::vector<unsigned char> image = OuterImage(-2, 1234, -5);
    std::vector<unsigned char> native(s_outer.size64 * 2, 0xCC);
    std::vector<unsigned char> twice(image);
    twice.insert(twice.end(), image.begin(), image.end());
    DB_ExpandRecords(&s_outer, native.data(), twice.data(), 2);
    for (int r = 0; r < 2; ++r)
    {
        const unsigned char *rec = native.data() + r * s_outer.size64;
        CHECK(At<int16_t>(rec, 0) == -2 && At<uint16_t>(rec, 2) == 0);
        CHECK(At<int32_t>(rec, 8) == 1234 && At<uintptr_t>(rec, 16) == UINTPTR_MAX && At<int64_t>(rec, 24) == -5);
        CHECK(At<int32_t>(rec, 32) == 7 && At<uintptr_t>(rec, 40) == ZoneOffset(4, 8) && At<int64_t>(rec, 48) == 0x7FFFFFFF);
        CHECK(At<uintptr_t>(rec, 56) == static_cast<uintptr_t>(-2) && At<uintptr_t>(rec, 64) == 0);
        CHECK(!std::memcmp(rec + 72, "abcd", 4) && At<uint32_t>(rec, 76) == 0);
    }
    std::vector<unsigned char> head(s_outer.size64, 0xEE);
    DB_ExpandRecordHead(&s_outer, head.data(), image.data(), 20);
    CHECK(At<int16_t>(head.data(), 0) == -2 && head[8] == 0xEE && head[56] == 0xEE && head[72] == 0xEE);
    DB_ExpandRecordHead(&s_outer, head.data(), image.data(), 36);
    CHECK(At<int32_t>(head.data(), 8) == 1234 && At<uintptr_t>(head.data(), 64) == 0 && head[72] == 0xEE);
    DB_ExpandRecords(&s_outer, native.data(), image.data(), 0);

    CHECK(DB_MapRecordOffset(&s_outer, 0) == 0 && DB_MapRecordOffset(&s_outer, 1) == 1);
    CHECK(DB_MapRecordOffset(&s_outer, 2) == 2);
    CHECK(DB_MapRecordOffset(&s_outer, 4) == 8 && DB_MapRecordOffset(&s_outer, 8) == 16 && DB_MapRecordOffset(&s_outer, 12) == 24);
    CHECK(DB_MapRecordOffset(&s_outer, 16) == 32 && DB_MapRecordOffset(&s_outer, 20) == 40 && DB_MapRecordOffset(&s_outer, 26) == 50);
    CHECK(DB_MapRecordOffset(&s_outer, 28) == 56 && DB_MapRecordOffset(&s_outer, 32) == 64 && DB_MapRecordOffset(&s_outer, 39) == 75);
    CHECK(DB_MapRecordOffset(&s_outer, 40) == 80 && DB_MapRecordOffset(&s_outer, 48) == 96);
    CHECK(DB_MapRecordOffset(&s_inner, 13) == 25);
    CHECK(DB_WidenZonePointer(0) == 0 && DB_WidenZonePointer(0xFFFFFFFFu) == UINTPTR_MAX && DB_WidenZonePointer(5) == 5);
    unsigned char slot[8];
    const uint32_t low = 0xFFFFFFFEu;
    std::memset(slot, 0x55, 8);
    std::memcpy(slot, &low, 4);
    DB_RewidenPointer(slot);
    CHECK(At<uintptr_t>(slot, 0) == static_cast<uintptr_t>(-2));
}

// Native memory backing the seven test blocks.
static unsigned char s_blockMem[7][1 << 16];

// Starts a fresh stream over the test blocks.
static void FreshStreams(const unsigned int *sizes32)
{
    static XBlock blocks[7];
    for (int i = 0; i < 7; ++i)
    {
        blocks[i].data = s_blockMem[i];
        blocks[i].size = sizeof(s_blockMem[i]);
        std::memset(s_blockMem[i], 0xCC, sizeof(s_blockMem[i]));
    }
    DB_InitStreams(blocks, sizes32);
}

// Checks immediate, zero filled and delayed streams in each block and their errors.
static void TestStreams()
{
    const unsigned int sizes[7] = { 4096, 4096, 4096, 4096, 4096, 4096, 4096 };
    FreshStreams(sizes);
    g_file.clear();
    g_filePos = 0;
    for (uint32_t i = 0; i < 64; ++i)
        Put32(i + 1);

    DB_PushStreamPos(1);
    unsigned char *zero = DB_AllocStreamPos(3);
    Load_Stream(true, zero, 8);
    CHECK(At<uint64_t>(zero, 0) == 0 && g_filePos == 0);
    unsigned char *zeroRecords = DB_AllocStreamPos(3);
    Load_StreamRecords(true, zeroRecords, 12, &s_inner);
    CHECK(At<uint64_t>(zeroRecords, 0) == 0 && At<uint64_t>(zeroRecords, 16) == 0 && g_filePos == 0);
    DB_PopStreamPos();

    DB_PushStreamPos(2);
    unsigned char *delayedRaw = DB_AllocStreamPos(3);
    Load_Stream(true, delayedRaw, 4);
    unsigned char *delayedRecords = DB_AllocStreamPos(3);
    Load_StreamRecords(true, delayedRecords, 24, &s_inner);
    CHECK(g_streamDelayIndex == 2 && g_filePos == 0 && delayedRaw[0] == 0xCC);
    int errors = g_errors;
    Load_StreamHead(DB_GetStreamPos(), 12, 24, &s_inner);
    CHECK(g_errors == errors + 1 && g_lastError.find("runtime zone block 2") != std::string::npos);
    DB_PopStreamPos();

    DB_PushStreamPos(4);
    unsigned char *direct = DB_AllocStreamPos(3);
    Load_Stream(true, direct, 4);
    CHECK(At<uint32_t>(direct, 0) == 1);
    Load_Stream(false, direct, 4);
    Load_Stream(true, DB_GetStreamPos(), 0);
    CHECK(g_filePos == 4);
    unsigned char *records = DB_AllocStreamPos(3);
    Load_StreamRecords(true, records, 12, &s_inner);
    CHECK(At<int32_t>(records, 0) == 2 && At<uintptr_t>(records, 8) == 3 && At<int64_t>(records, 16) == 4);
    Load_StreamRecords(false, records, 12, &s_inner);
    Load_StreamRecords(true, DB_GetStreamPos(), 0, &s_inner);
    CHECK(g_filePos == 16);
    errors = g_errors;
    unsigned char *uneven = DB_AllocStreamPos(3);
    Load_StreamRecords(true, uneven, 14, &s_inner);
    CHECK(g_errors == errors + 1 && g_lastError.find("not a whole number of Inner") != std::string::npos);
    unsigned char *headPos = DB_AllocStreamPos(3);
    Load_StreamHead(headPos, 8, 16, &s_inner);
    CHECK(At<uintptr_t>(headPos, 8) != 0 && At<uint64_t>(headPos, 16) == 0xCCCCCCCCCCCCCCCCull);
    DB_PopStreamPos();

    const size_t beforeDelay = g_filePos;
    Load_DelayStream();
    CHECK(g_filePos == beforeDelay + 28);
    CHECK(delayedRaw[0] != 0xCC && At<int64_t>(delayedRecords + 24, 16) != static_cast<int64_t>(0xCCCCCCCCCCCCCCCCll));

    g_streamDelayIndex = 4096;
    errors = g_errors;
    DB_PushStreamPos(3);
    Load_Stream(true, DB_AllocStreamPos(0), 4);
    CHECK(g_errors == errors + 1 && g_streamDelayIndex == 4096);
    DB_PopStreamPos();
    g_streamDelayIndex = 0;
}

// Checks offset conversion, strings and bookkeeping errors.
static void TestOffsetsAndStrings()
{
    const unsigned int sizes[7] = {};
    FreshStreams(sizes);
    g_file.clear();
    g_filePos = 0;
    Put32(ZoneOffset(4, 0));
    Put32(ZoneOffset(4, 0));
    g_file.insert(g_file.end(), { 'n', 'a', 'm', 'e', 0 });
    g_file.insert(g_file.end(), { 'x', 0 });
    Put32(ZoneOffset(6, 100));

    DB_PushStreamPos(4);
    unsigned char *first = DB_AllocStreamPos(3);
    DB_LoadStream(true, reinterpret_cast<void **>(first), 4);
    DB_ConvertOffsetToPointer(first);
    CHECK(At<unsigned char *>(first, 0) == first);
    unsigned char *second = DB_AllocStreamPos(3);
    DB_LoadStream(true, reinterpret_cast<void **>(second), 4);
    DB_ConvertOffsetToAlias(second);
    CHECK(At<unsigned char *>(second, 0) == first);
    const char *name = reinterpret_cast<const char *>(DB_AllocStreamPos(0));
    Load_XStringCustom(&name);
    CHECK(!std::strcmp(name, "name") && DB_GetStreamPos32() == 13);
    const char *temp = reinterpret_cast<const char *>(DB_AllocStreamPos(0));
    Load_TempStringCustom(&temp);
    CHECK(reinterpret_cast<uintptr_t>(temp) == 101);
    unsigned char *missing = DB_AllocStreamPos(3);
    DB_LoadStream(true, reinterpret_cast<void **>(missing), 4);
    const int errors = g_errors;
    unsigned char saved[8];
    std::memcpy(saved, missing, 8);
    DB_ConvertOffsetToAlias(missing);
    CHECK(g_errors == errors + 1 && !std::memcmp(saved, missing, 8));
    DB_ConvertOffsetToPointer(missing);
    CHECK(g_errors == errors + 2 && At<uintptr_t>(missing, 0) == 0);
    DB_PopStreamPos();
    CHECK(DB_ZoneOffsetToNative(ZoneOffset(4, 4)) == second && DB_ZoneOffsetToNative(ZoneOffset(4, 13)) != nullptr);
    CHECK(DB_ZoneOffsetToNative(0) == nullptr && DB_ZoneOffsetToNative(ZoneOffset(5, 0)) == nullptr);
    void *zeros[2] = {};
    CHECK(DB_ZoneOffsetToPointerArray(ZoneOffset(4, 0), 1, zeros) == first && DB_ZoneOffsetToPointerArray(ZoneOffset(4, 0), 2, zeros) == nullptr);
    CHECK(DB_ZoneOffsetToPointerArray(ZoneOffset(4, 2), 1, zeros) == nullptr);

    int visited = 0;
    static int s_visits;
    s_visits = 0;
    DB_VisitStreamRecords([](unsigned int, unsigned int, unsigned char *, const DbLayout *) { ++s_visits; });
    visited = s_visits;
    CHECK(visited >= 3);

    CHECK(DB_NativeBlockSize(2, 0) == 0 && DB_NativeBlockSize(2, 6400) == 6400 + 100 + 0x1000);
    CHECK(DB_NativeBlockSize(4, 4000) == 8000 + 0x1000);
    CHECK(DB_NativeBlockSize(0, 0x4000000) == 0x4000000u + 0x1600000u + 0x1000u);

    int bookErrors = g_errors;
    DB_PopStreamPos();
    DB_SetStreamIndex(9);
    DB_PushStreamPos(7);
    CHECK(g_errors == bookErrors + 3 && g_streamPosStackIndex == 0);
    for (int i = 0; i < 64; ++i)
        DB_PushStreamPos(4);
    bookErrors = g_errors;
    DB_PushStreamPos(4);
    CHECK(g_errors == bookErrors + 1 && g_streamPosStackIndex == 64);
    for (int i = 0; i < 64; ++i)
        DB_PopStreamPos();

    static XBlock tiny[7];
    static unsigned char tinyMem[7][16];
    for (int i = 0; i < 7; ++i)
        tiny[i] = { tinyMem[i], 16 };
    DB_InitStreams(tiny, nullptr);
    DB_PushStreamPos(4);
    const unsigned int before32 = DB_GetStreamPos32();
    DB_IncStreamPos(0);
    CHECK(DB_GetStreamPos32() == before32);
    bookErrors = g_errors;
    DB_IncStreamPos(32);
    CHECK(g_errors == bookErrors + 1 && g_lastError.find("zone block 4") != std::string::npos);
    DB_PopStreamPos();
}

// Runs every test and returns nonzero on failure.
int main()
{
    TestLayouts();
    TestStreams();
    TestOffsetsAndStrings();
    if (g_failures)
    {
        std::fprintf(stderr, "zone_records_test: %d of %d checks failed\n", g_failures, g_checks);
        return 1;
    }
    std::printf("PASS: zone records, delayed streams and offsets (%d checks)\n", g_checks);
    return 0;
}
