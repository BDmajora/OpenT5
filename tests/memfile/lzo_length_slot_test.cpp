// Regression test for MemFile's miniLZO length slots (src/universal/memfile_lzo.h). Original synthetic data only.
//
// The defect: lzo_uint is 64 bits on this target, and MemFile passed a pointer to its 4-byte length slot (a header in the file
// buffer, a stack local) as a lzo_uint *. The library stores 8 bytes there. The upper four overwrote the first four bytes of
// the compressed block that follows the header, so a saved game's blocks decompressed to garbage, and the decompressor's
// store clobbered the neighbouring stack slot.
#include <algorithm>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <vector>
#include <minilzo/minilzo.h>
#include <qcommon/common.h>
#include <universal/mem_largelocal.h>
#include <universal/memfile.h>
#include "universal/memfile_lzo.h"

static int g_failures = 0, g_checks = 0;
#define CHECK(cond)                                                                              \
    do {                                                                                         \
        ++g_checks;                                                                              \
        if (!(cond)) { ++g_failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); }    \
    } while (0)

static_assert(sizeof(lzo_uint) == sizeof(void *), "the hazard this test guards: lzo_uint follows the pointer width");

static std::vector<unsigned char> Compressible(size_t n, uint32_t seed)
{
    std::vector<unsigned char> v(n);
    uint32_t x = seed;
    for (size_t i = 0; i < n; ++i)
    {
        x = x * 1664525u + 1013904223u;
        v[i] = (unsigned char)((i / 37) & 0x3F) ^ (unsigned char)((x >> 28) & 1); // runs with a little noise
    }
    return v;
}

alignas(16) static unsigned char s_work[LZO1X_1_MEM_COMPRESS];

int Live_CountGuestsInUse() { return 0; }
void Com_Printf(int, const char *, ...) {}
void Com_Error(errorParm_t code, const char *, ...) { throw code; }
bool Assert_MyHandler(const char *, int, int, const char *, ...) { return true; }
LargeLocal::LargeLocal(int bytes) : startPos(0), size(bytes) { CHECK(bytes <= sizeof(s_work)); }
LargeLocal::~LargeLocal() = default;
unsigned char *LargeLocal::GetBuf() { return s_work; }

static void CheckMemoryFile(bool compressed)
{
    auto input = Compressible(85000, 23);
    MemoryFile writer{};
    std::vector<unsigned char> file(input.size() + 2000);
    MemFile_InitForWriting(&writer, static_cast<int>(file.size()), file.data(), false, compressed);
    MemFile_WriteData(&writer, input.size(), input.data());
    MemFile_StartSegment(&writer, 1);
    const unsigned char tail[] = {44, 55, 66};
    MemFile_WriteData(&writer, sizeof(tail), tail);
    MemFile_StartSegment(&writer, -1);
    CHECK(!writer.memoryOverflow);
    CHECK(writer.bytesUsed == writer.bufferSize);

    MemoryFile reader{};
    std::vector<unsigned char> output(input.size());
    MemFile_InitForReading(&reader, writer.bytesUsed, file.data(), compressed);
    for (int offset = 0; offset < static_cast<int>(output.size());)
    {
        const int count = std::min(701, static_cast<int>(output.size()) - offset);
        MemFile_ReadData(&reader, count, output.data() + offset);
        offset += count;
    }
    CHECK(output == input);
    MemFile_MoveToSegment(&reader, 1);
    unsigned char last[sizeof(tail)]{};
    MemFile_ReadData(&reader, sizeof(last), last);
    CHECK(memcmp(last, tail, sizeof(tail)) == 0);

    unsigned char pastEnd = 0xee;
    try { MemFile_ReadData(&reader, 1, &pastEnd); }
    catch (errorParm_t code) { CHECK(code == ERR_DROP); }
    CHECK(reader.memoryOverflow && pastEnd == 0xee);

    // Make the destination physically larger than its logical capacity to detect writes past the limit.
    std::vector<unsigned char> limited(1024, 0xee);
    MemFile_InitForWriting(&writer, 7, limited.data(), false, compressed);
    MemFile_WriteData(&writer, 200, input.data());
    MemFile_StartSegment(&writer, -1);
    CHECK(writer.memoryOverflow && writer.bytesUsed <= 7);
    CHECK(limited[7] == 0xee);

    MemFile_InitForWriting(&writer, 3, limited.data(), false, compressed);
    CHECK(writer.memoryOverflow && writer.bytesUsed == 0);

    // The truncated file cannot contain its first segment. No destination data should be touched.
    reader = {};
    try { MemFile_InitForReading(&reader, 6, file.data(), compressed); }
    catch (errorParm_t code) { CHECK(code == ERR_DROP); }
    CHECK(reader.memoryOverflow && reader.bytesUsed == 0);
}

// A segment as MemFile lays it out: [4-byte compressed length][compressed bytes].
static size_t WriteSegment(const std::vector<unsigned char> &in, std::vector<unsigned char> &file, bool oldBehaviour)
{
    file.assign(in.size() + in.size() / 16 + 64 + 4, 0xCC);
    uint32_t *slot = (uint32_t *)file.data();
    unsigned char *payload = file.data() + 4;
    if (oldBehaviour)
        lzo1x_1_compress(in.data(), (lzo_uint)in.size(), payload, (lzo_uint *)slot, s_work); // what MemFile did
    else
        MemFile_LzoCompress(in.data(), (uint32_t)in.size(), payload, slot, s_work);
    return *slot;
}

int main()
{
    CHECK(lzo_init() == LZO_E_OK);
    CheckMemoryFile(false);
    CheckMemoryFile(true);

    for (size_t size : {size_t(100), size_t(1000), size_t(65536), size_t(300000)})
    {
        const std::vector<unsigned char> in = Compressible(size, 7u + (uint32_t)size);

        // reference: the compressed bytes with the length going to a proper lzo_uint
        std::vector<unsigned char> ref(in.size() + in.size() / 16 + 64);
        lzo_uint refLen = 0;
        CHECK(lzo1x_1_compress(in.data(), in.size(), ref.data(), &refLen, s_work) == LZO_E_OK);

        std::vector<unsigned char> file;
        const size_t len = WriteSegment(in, file, false);
        CHECK(len == refLen);
        CHECK(memcmp(file.data() + 4, ref.data(), refLen) == 0); // not one byte of the block behind the header is touched
        CHECK(file[4 + refLen] == 0xCC);                          // and nothing is written past it

        std::vector<unsigned char> out(in.size() + 64, 0xAA);
        auto produced = static_cast<uint32_t>(out.size());
        const int status = MemFile_LzoDecompress(file.data() + 4, (uint32_t)len, out.data(), &produced);
        CHECK(status == LZO_E_OK);
        CHECK(produced == in.size());
        CHECK(memcmp(out.data(), in.data(), in.size()) == 0);
        produced = 1;
        CHECK(MemFile_LzoDecompress(file.data() + 4, static_cast<uint32_t>(len), out.data(), &produced) == LZO_E_OUTPUT_OVERRUN);
        produced = static_cast<uint32_t>(out.size());
        CHECK(MemFile_LzoDecompress(file.data() + 4, static_cast<uint32_t>(len - 1), out.data(), &produced) != LZO_E_OK);

        // the old behaviour, reproduced: the header store reaches 4 bytes into the compressed block
        std::vector<unsigned char> broken;
        WriteSegment(in, broken, true);
        CHECK(memcmp(broken.data() + 4, ref.data(), 4) != 0);     // the block's first four bytes were overwritten (with zeros)
        CHECK(memcmp(broken.data() + 8, ref.data() + 4, refLen - 4) == 0); // everything behind them is intact
    }

    // the decompressor's length goes to a 4-byte local with a canary behind it: nothing else may change
    {
        const std::vector<unsigned char> in = Compressible(5000, 99);
        std::vector<unsigned char> file;
        const size_t len = WriteSegment(in, file, false);
        std::vector<unsigned char> out(in.size() + 64);
        struct { uint32_t produced; uint32_t canary; } frame = {static_cast<uint32_t>(out.size()), 0x5A5A5A5Au};
        CHECK(MemFile_LzoDecompress(file.data() + 4, (uint32_t)len, out.data(), &frame.produced) == LZO_E_OK);
        CHECK(frame.produced == in.size());
        CHECK(frame.canary == 0x5A5A5A5Au);
    }

    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
