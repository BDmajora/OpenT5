// Edge case tests for MemFile segments, cached writes, compressed and raw reads, and corrupted input.
#include <universal/memfile.h>
#include <universal/mem_largelocal.h>
#include <qcommon/common.h>
#include <minilzo/minilzo.h>

#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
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

// Work memory handed to the compressor.
alignas(16) static unsigned char s_work[LZO1X_1_MEM_COMPRESS];
// Number of Com_Error calls.
static int g_errors;
// Number of Com_Printf calls.
static int g_prints;

// Reports no guests in use.
int Live_CountGuestsInUse()
{
    return 0;
}

// Counts the print.
void Com_Printf(int, const char *, ...)
{
    ++g_prints;
}

// Counts the error and returns to the caller.
void Com_Error(errorParm_t, const char *, ...)
{
    ++g_errors;
}

// Lets execution continue after an assertion.
bool Assert_MyHandler(const char *, int, int, const char *, ...)
{
    return true;
}

// Creates a view of the static work memory.
LargeLocal::LargeLocal(int bytes) : startPos(0), size(bytes)
{
}

// Releases nothing.
LargeLocal::~LargeLocal() = default;

// Returns the static work memory.
unsigned char *LargeLocal::GetBuf()
{
    return s_work;
}

// Returns a heap memory file object.
static std::unique_ptr<MemoryFile> NewFile()
{
    auto file = std::make_unique<MemoryFile>();
    std::memset(file.get(), 0xCD, sizeof(MemoryFile));
    return file;
}

// Returns size bytes of a pattern that compresses well when compressible is set.
static std::vector<unsigned char> Pattern(size_t size, bool compressible, uint32_t seed = 1)
{
    std::vector<unsigned char> bytes(size);
    for (size_t i = 0; i < size; ++i)
    {
        seed = seed * 1664525u + 1013904223u;
        bytes[i] = compressible ? static_cast<unsigned char>(i / 64) : static_cast<unsigned char>(seed >> 24);
    }
    return bytes;
}

// Writes every segment and value and reads them back for one mode.
static void TestRoundTrip(bool compressed)
{
    std::vector<unsigned char> storage(1 << 20);
    auto writer = NewFile();
    MemFile_InitForWriting(writer.get(), static_cast<int>(storage.size()), storage.data(), true, compressed);
    CHECK(!writer->memoryOverflow && !MemFile_IsReading(writer.get()) && writer->segmentIndex == 0);
    const auto big = Pattern(100000, compressed);
    const auto noise = Pattern(70000, false, 9);
    MemFile_WriteInt(writer.get(), 0x12345678);
    MemFile_WriteFloat(writer.get(), -2.5f);
    MemFile_WriteCString(writer.get(), "first");
    MemFile_WriteData(writer.get(), big.size(), big.data());
    MemFile_WriteData(writer.get(), 0, nullptr);
    MemFile_StartSegment(writer.get(), 1);
    MemFile_WriteCString(writer.get(), "");
    MemFile_WriteData(writer.get(), noise.size(), noise.data());
    for (int i = 0; i < 9000; ++i)
        MemFile_WriteInt(writer.get(), i);
    MemFile_StartSegment(writer.get(), 2);
    MemFile_StartSegment(writer.get(), 3);
    const auto exact = Pattern(sizeof(writer->cacheBuffer), compressed, 4);
    MemFile_WriteData(writer.get(), exact.size(), exact.data());
    MemFile_StartSegment(writer.get(), -1);
    CHECK(!writer->memoryOverflow && writer->bufferSize == writer->bytesUsed && writer->segmentIndex == -1);
    const int used = writer->bytesUsed;

    auto reader = NewFile();
    MemFile_InitForReading(reader.get(), used, storage.data(), compressed);
    CHECK(!reader->memoryOverflow && MemFile_IsReading(reader.get()) && reader->segmentIndex == 0);
    int value = 0;
    MemFile_ReadData(reader.get(), sizeof(value), reinterpret_cast<unsigned char *>(&value));
    CHECK(value == 0x12345678);
    float f = 0.0f;
    MemFile_ReadData(reader.get(), sizeof(f), reinterpret_cast<unsigned char *>(&f));
    CHECK(f == -2.5f);
    CHECK(!std::strcmp(MemFile_ReadCString(reader.get()), "first"));
    std::vector<unsigned char> back(big.size());
    MemFile_ReadData(reader.get(), static_cast<int>(back.size()), back.data());
    CHECK(back == big && !reader->memoryOverflow);
    MemFile_ReadData(reader.get(), 0, nullptr);
    CHECK(!reader->memoryOverflow);

    MemFile_MoveToSegment(reader.get(), 1);
    CHECK(reader->segmentIndex == 1 && !std::strcmp(MemFile_ReadCString(reader.get()), ""));
    std::vector<unsigned char> noiseBack(noise.size());
    MemFile_ReadData(reader.get(), static_cast<int>(noiseBack.size()), noiseBack.data());
    CHECK(noiseBack == noise);
    bool ordered = true;
    for (int i = 0; i < 9000; ++i)
    {
        MemFile_ReadData(reader.get(), sizeof(value), reinterpret_cast<unsigned char *>(&value));
        ordered = ordered && value == i;
    }
    CHECK(ordered && !reader->memoryOverflow);
    MemFile_MoveToSegment(reader.get(), 2);
    CHECK(reader->segmentIndex == 2);
    unsigned char one = 0;
    MemFile_ReadData(reader.get(), 1, &one);
    CHECK(reader->memoryOverflow);

    MemFile_InitForReading(reader.get(), used, storage.data(), compressed);
    MemFile_MoveToSegment(reader.get(), 3);
    std::vector<unsigned char> exactBack(exact.size());
    MemFile_ReadData(reader.get(), static_cast<int>(exactBack.size()), exactBack.data());
    CHECK(exactBack == exact && !reader->memoryOverflow);
    MemFile_ReadData(reader.get(), 1, &one);
    CHECK(reader->memoryOverflow);
    MemFile_InitForReading(reader.get(), used, storage.data(), compressed);
    MemFile_MoveToSegment(reader.get(), -1);
    CHECK(reader->segmentIndex == -1);
    MemFile_ReadData(reader.get(), 1, &one);
    CHECK(reader->memoryOverflow);
    MemFile_InitForReading(reader.get(), used, storage.data(), compressed);
    MemFile_MoveToSegment(reader.get(), 4);
    CHECK(reader->memoryOverflow && MemFile_GetSegmentAddess(reader.get(), 0) == nullptr);
    MemFile_MoveToSegment(reader.get(), 0);
    CHECK(reader->segmentIndex != 0 || reader->memoryOverflow);
}

// Checks the writer against invalid segments, capacity limits and invalid arguments.
static void TestWriterLimits()
{
    std::vector<unsigned char> storage(64);
    auto file = NewFile();
    int errors = g_errors;
    MemFile_InitForWriting(file.get(), 64, storage.data(), false, false);
    MemFile_StartSegment(file.get(), 2);
    CHECK(file->memoryOverflow && g_errors == errors);
    MemFile_StartSegment(file.get(), 1);
    MemFile_EndSegment(file.get());
    MemFile_WriteDataFlushInternal(file.get());
    CHECK(file->memoryOverflow);

    MemFile_InitForWriting(file.get(), 64, storage.data(), true, false);
    MemFile_StartSegment(file.get(), 0);
    CHECK(file->memoryOverflow && g_errors == errors + 1);
    MemFile_InitForWriting(file.get(), 64, storage.data(), false, false);
    for (int i = 1; i < 6; ++i)
        MemFile_StartSegment(file.get(), i);
    CHECK(!file->memoryOverflow && file->segmentIndex == 5);
    MemFile_StartSegment(file.get(), 6);
    CHECK(file->memoryOverflow);

    MemFile_InitForWriting(file.get(), 6, storage.data(), false, false);
    MemFile_StartSegment(file.get(), 1);
    CHECK(file->memoryOverflow);
    MemFile_InitForWriting(file.get(), 3, storage.data(), false, false);
    CHECK(file->memoryOverflow);

    MemFile_InitForWriting(file.get(), 64, storage.data(), false, false);
    MemFile_WriteData(file.get(), 4, nullptr);
    CHECK(file->memoryOverflow);
    MemFile_InitForWriting(file.get(), 64, storage.data(), false, false);
    unsigned char byte = 1;
    MemFile_WriteData(file.get(), static_cast<size_t>(INT32_MAX) + 1, &byte);
    CHECK(file->memoryOverflow);
    MemFile_InitForWriting(file.get(), 64, storage.data(), false, false);
    MemFile_WriteCString(file.get(), nullptr);
    CHECK(file->memoryOverflow);

    MemFile_InitForWriting(file.get(), 64, storage.data(), false, false);
    const auto tooBig = Pattern(100, false);
    MemFile_WriteData(file.get(), tooBig.size(), tooBig.data());
    CHECK(!file->memoryOverflow);
    MemFile_EndSegment(file.get());
    CHECK(file->memoryOverflow);
    MemFile_InitForWriting(file.get(), 64, storage.data(), false, false);
    MemFile_WriteData(file.get(), tooBig.size(), tooBig.data());
    const auto later = Pattern(sizeof(file->cacheBuffer), false);
    MemFile_WriteData(file.get(), later.size(), later.data());
    CHECK(file->memoryOverflow);
    MemFile_InitForWriting(file.get(), 64, storage.data(), false, false);
    const auto huge = Pattern(sizeof(file->cacheBuffer) + 10, false);
    MemFile_WriteData(file.get(), huge.size(), huge.data());
    CHECK(file->memoryOverflow);

    MemFile_InitForWriting(file.get(), 64, storage.data(), false, false);
    MemFile_WriteData(file.get(), tooBig.size(), tooBig.data());
    MemFile_StartSegment(file.get(), -1);
    CHECK(file->memoryOverflow);

    std::vector<unsigned char> small(200);
    MemFile_InitForWriting(file.get(), 200, small.data(), false, true);
    const auto incompressible = Pattern(1000, false, 3);
    MemFile_WriteData(file.get(), incompressible.size(), incompressible.data());
    MemFile_StartSegment(file.get(), -1);
    CHECK(file->memoryOverflow);
    MemFile_InitForWriting(file.get(), 200, small.data(), false, true);
    const auto large = Pattern(sizeof(file->cacheBuffer) * 3, false, 5);
    MemFile_WriteData(file.get(), large.size(), large.data());
    CHECK(file->memoryOverflow);

    MemFile_InitForWriting(file.get(), 64, nullptr, false, false);
    CHECK(file->memoryOverflow);
    MemFile_InitForWriting(file.get(), -1, storage.data(), false, false);
    CHECK(file->memoryOverflow);
    const int prints = g_prints;
    MemFile_WriteInt(file.get(), 5);
    MemFile_WriteFloat(file.get(), 5.0f);
    CHECK(g_prints == prints);

    std::vector<unsigned char> scratch(1 << 16);
    MemFile_InitForWriting(file.get(), 1 << 16, scratch.data(), false, false);
    file->cacheBufferUsed = sizeof(file->cacheBuffer) - 2;
    file->bufferSize = 0;
    MemFile_WriteInt(file.get(), 1);
    CHECK(file->memoryOverflow);
    MemFile_InitForWriting(file.get(), 1 << 16, scratch.data(), false, false);
    file->cacheBufferUsed = sizeof(file->cacheBuffer) - 2;
    file->bufferSize = 0;
    MemFile_WriteFloat(file.get(), 1.0f);
    CHECK(file->memoryOverflow);
}

// Checks the reader against truncated, corrupted and misused input.
static void TestReaderCorruption(bool compressed)
{
    std::vector<unsigned char> storage(4096);
    auto writer = NewFile();
    MemFile_InitForWriting(writer.get(), static_cast<int>(storage.size()), storage.data(), false, compressed);
    const auto data = Pattern(500, true);
    MemFile_WriteData(writer.get(), data.size(), data.data());
    MemFile_StartSegment(writer.get(), 1);
    MemFile_WriteCString(writer.get(), "two");
    MemFile_StartSegment(writer.get(), -1);
    const int used = writer->bytesUsed;

    auto reader = NewFile();
    int errors = g_errors;
    MemFile_InitForReading(reader.get(), 2, storage.data(), compressed);
    CHECK(reader->memoryOverflow && g_errors == errors + 1);
    MemFile_InitForReading(reader.get(), used, nullptr, compressed);
    CHECK(reader->memoryOverflow);

    std::vector<unsigned char> broken(storage.begin(), storage.begin() + used);
    std::memset(broken.data(), 0, 4);
    MemFile_InitForReading(reader.get(), used, broken.data(), compressed);
    CHECK(reader->memoryOverflow);
    broken.assign(storage.begin(), storage.begin() + used);
    const uint32_t tooLong = static_cast<uint32_t>(used) + 1;
    std::memcpy(broken.data(), &tooLong, 4);
    MemFile_InitForReading(reader.get(), used, broken.data(), compressed);
    CHECK(reader->memoryOverflow);

    MemFile_InitForReading(reader.get(), used, storage.data(), compressed);
    std::vector<unsigned char> back(600);
    MemFile_ReadData(reader.get(), 600, back.data());
    CHECK(reader->memoryOverflow);
    MemFile_InitForReading(reader.get(), used, storage.data(), compressed);
    MemFile_ReadData(reader.get(), -1, back.data());
    CHECK(reader->memoryOverflow);
    MemFile_InitForReading(reader.get(), used, storage.data(), compressed);
    MemFile_ReadData(reader.get(), 4, nullptr);
    CHECK(reader->memoryOverflow);
    MemFile_InitForReading(reader.get(), used, storage.data(), compressed);
    reader->is_writing = true;
    MemFile_ReadData(reader.get(), 4, back.data());
    CHECK(reader->memoryOverflow);

    if (compressed)
    {
        broken.assign(storage.begin(), storage.begin() + used);
        uint32_t blockLength;
        std::memcpy(&blockLength, broken.data() + 4, 4);
        const uint32_t bad = blockLength + 4096;
        std::memcpy(broken.data() + 4, &bad, 4);
        MemFile_InitForReading(reader.get(), used, broken.data(), compressed);
        MemFile_ReadData(reader.get(), 4, back.data());
        CHECK(reader->memoryOverflow);
        broken.assign(storage.begin(), storage.begin() + used);
        std::memset(broken.data() + 8, 0xFF, blockLength);
        MemFile_InitForReading(reader.get(), used, broken.data(), compressed);
        MemFile_ReadData(reader.get(), 4, back.data());
        CHECK(reader->memoryOverflow);
        broken.assign(storage.begin(), storage.begin() + used);
        const uint32_t headerOnly = 4;
        std::memcpy(broken.data(), &headerOnly, 4);
        MemFile_InitForReading(reader.get(), used, broken.data(), compressed);
        MemFile_ReadData(reader.get(), 1, back.data());
        CHECK(reader->memoryOverflow);
    }

    MemFile_InitForReading(reader.get(), used, storage.data(), compressed);
    MemFile_MoveToSegment(reader.get(), 1);
    CHECK(!std::strcmp(MemFile_ReadCString(reader.get()), "two"));
    CHECK(!std::strcmp(MemFile_ReadCString(reader.get()), "") && reader->memoryOverflow);

    std::vector<unsigned char> longString(2000, 'a');
    longString.back() = 0;
    std::vector<unsigned char> stringFile(4096);
    MemFile_InitForWriting(writer.get(), 4096, stringFile.data(), false, compressed);
    MemFile_WriteData(writer.get(), longString.size(), longString.data());
    MemFile_StartSegment(writer.get(), -1);
    MemFile_InitForReading(reader.get(), writer->bytesUsed, stringFile.data(), compressed);
    errors = g_errors;
    CHECK(!std::strcmp(MemFile_ReadCString(reader.get()), "") && reader->memoryOverflow && g_errors == errors + 1);
}

// Runs every test and returns nonzero on failure.
int main()
{
    TestRoundTrip(false);
    TestRoundTrip(true);
    TestWriterLimits();
    TestReaderCorruption(false);
    TestReaderCorruption(true);
    if (g_failures)
    {
        std::fprintf(stderr, "memfile_test: %d of %d checks failed\n", g_failures, g_checks);
        return 1;
    }
    std::printf("PASS: memfile (%d checks)\n", g_checks);
    return 0;
}
