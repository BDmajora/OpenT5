// Zone stream test (64-bit port): streams a hand-built 32-bit fastfile image through the real stream layer
// (db_layout / db_stream / db_stream_load) the way the generated loaders do, and checks the native result:
// follow markers, struct expansion, strings, aliases to earlier pointer slots, pointers into the middle of a struct,
// inserted pointers and the temp block rewind. The file reader and the engine services are mocked.
#include <database/db_layout_tables.h>
#include <database/db_stream.h>
#include <database/db_stream_load.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

// ---- mocks -------------------------------------------------------------------------------------------------------
static std::vector<unsigned char> g_file;
static size_t g_filePos;

void DB_LoadXFileData(unsigned char *pos, int size)
{
    if (g_filePos + size > g_file.size())
    {
        fprintf(stderr, "read past the end of the test image\n");
        exit(2);
    }
    memcpy(pos, &g_file[g_filePos], size);
    g_filePos += size;
}

unsigned char *DB_LoadXFileDataNullTerminated(unsigned char *pos)
{
    unsigned char *orig = pos;
    do
        DB_LoadXFileData(pos, 1);
    while (*pos++);
    return (unsigned char *)(pos - orig);
}

bool Assert_MyHandler(const char *filename, int line, int, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "assert %s:%d: ", filename, line);
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
    va_end(ap);
    exit(3);
}

void Com_Error(errorParm_t, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "Com_Error: ");
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
    va_end(ap);
    exit(4);
}

unsigned int SL_GetString(char *, unsigned int, scriptInstance_t)
{
    return 1;
}

// ---- helpers -----------------------------------------------------------------------------------------------------
static void Put32(uint32_t v)
{
    unsigned char b[4];
    memcpy(b, &v, 4);
    g_file.insert(g_file.end(), b, b + 4);
}

static void PutString(const char *s)
{
    g_file.insert(g_file.end(), s, s + strlen(s) + 1);
}

static uint32_t ZoneOffset(unsigned int block, unsigned int pos32)
{
    return ((block << 29) | pos32) + 1;
}

static int g_failures;
#define CHECK(cond)                                                                                                   \
    do                                                                                                                \
    {                                                                                                                 \
        if (!(cond))                                                                                                  \
        {                                                                                                             \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                           \
            ++g_failures;                                                                                             \
        }                                                                                                             \
    } while (0)

int main()
{
    // 32-bit image of block 4 ("virtual"):
    //   0  RawFile *       -1 (follows)
    //   4  RawFile         { name = -1, len = 5, buffer = -1 }
    //  16  "raw\0"          name
    //  20  "hello\0"        buffer (len + 1)
    //  26  pad to 4
    //  28  RawFile *        alias of the slot at 0
    //  32  const int *      pointer to RawFile.len (32-bit offset 8)
    Put32(0xFFFFFFFFu);
    Put32(0xFFFFFFFFu);
    Put32(5);
    Put32(0xFFFFFFFFu);
    PutString("raw");
    PutString("hello");
    Put32(ZoneOffset(4, 0));
    Put32(ZoneOffset(4, 8));
    Put32(0);
    Put32(0);
    PutString("next");

    static unsigned char blockMem[4][7][4096];
    XBlock blocks[7] = {};
    unsigned int size32[7] = {};
    for (int i = 0; i < 7; ++i)
    {
        blocks[i].data = blockMem[0][i];
        blocks[i].size = sizeof(blockMem[0][i]);
        size32[i] = 1024;
    }
    DB_InitStreams(blocks, size32);
    DB_PushStreamPos(4);

    // RawFilePtr: the slot, then what follows it
    RawFile **slot = (RawFile **)DB_AllocStreamPos(3);
    DB_LoadStream(1, slot, 4);
    CHECK(*slot == (RawFile *)-1);
    RawFile *rf = (RawFile *)DB_AllocStreamPos(3);
    *slot = rf;
    DB_LoadStream(1, rf, 12);
    CHECK(rf->len == 5);
    CHECK(rf->name == (const char *)-1 && rf->buffer == (const char *)-1);
    CHECK(DB_GetStreamPos32() == 16);
    // name (XString follows) and buffer
    rf->name = (const char *)DB_AllocStreamPos(0);
    Load_XStringCustom(&rf->name);
    CHECK(!strcmp(rf->name, "raw"));
    rf->buffer = (const char *)DB_AllocStreamPos(0);
    DB_LoadStream(1, (char *)rf->buffer, rf->len + 1);
    CHECK(!strcmp(rf->buffer, "hello"));
    CHECK(DB_GetStreamPos32() == 26);

    // an alias of the first slot
    RawFile **alias = (RawFile **)DB_AllocStreamPos(3);
    CHECK(DB_GetStreamPos32() == 28);
    DB_LoadStream(1, alias, 4);
    DB_ConvertOffsetToAlias(alias);
    CHECK(*alias == rf);

    // a pointer into the middle of the RawFile
    const int **inner = (const int **)DB_AllocStreamPos(3);
    DB_LoadStream(1, inner, 4);
    DB_ConvertOffsetToPointer(inner);
    CHECK(*inner == &rf->len);

    // inserted pointer: a slot in block 4 that another offset can alias later
    const void **inserted = DB_InsertPointer();
    *inserted = rf;
    CHECK(DB_ZoneOffsetToNative(ZoneOffset(4, 36)) == (unsigned char *)inserted);
    void *emptyArray[2] = {};
    CHECK(DB_ZoneOffsetToPointerArray(ZoneOffset(4, 36), 1, emptyArray) == inserted);
    CHECK(DB_ZoneOffsetToPointerArray(ZoneOffset(4, 36), 2, emptyArray) == nullptr);

    // A packed zero array may share raw bytes with other fields. Reading native pointers
    // from its disk-sized range would interpret the following string as another pointer.
    const unsigned int zeroOffset = ZoneOffset(4, DB_GetStreamPos32());
    unsigned char *rawZeros = DB_AllocStreamPos(0);
    DB_LoadStream(true, rawZeros, 8 + sizeof("next"));
    CHECK(DB_ZoneOffsetToPointerArray(zeroOffset, 2, emptyArray) == emptyArray);
    CHECK(DB_ZoneOffsetToPointerArray(zeroOffset + 4, 2, emptyArray) == nullptr);
    CHECK(DB_ZoneOffsetToPointerArray(zeroOffset, 4, emptyArray) == nullptr);
    CHECK(DB_ZoneOffsetToPointerArray(0xFFFFFFFEu, 2, emptyArray) == nullptr);

    // temp block: a scope's records are dropped when it ends
    DB_PushStreamPos(0);
    DB_AllocStreamPos(3);
    unsigned int tempPos32 = DB_GetStreamPos32();
    DB_IncStreamPos(8);
    CHECK(DB_ZoneOffsetToNative(ZoneOffset(0, tempPos32)) != nullptr);
    DB_PopStreamPos();
    CHECK(DB_ZoneOffsetToNative(ZoneOffset(0, tempPos32)) == nullptr);

    DB_PopStreamPos();
    CHECK(g_filePos == g_file.size());

    // a widened pointer must not overwrite a different member of another union arm
    extern const DbLayout *const g_dbLayouts[];
    extern const unsigned int g_dbLayoutCount;
    int overlaps = 0;
    for (unsigned int l = 0; l < g_dbLayoutCount; ++l)
    {
        const DbLayout *layout = g_dbLayouts[l];
        for (unsigned int a = 0; a < layout->opCount; ++a)
        {
            const DbLayoutOp &p = layout->ops[a];
            if (p.kind != DB_LAYOUT_PTR)
                continue;
            for (unsigned int i = 0; i < p.count; ++i)
            {
                const uint32_t lo = p.off64 + i * p.elem64, hi = lo + p.elem64;
                const uint32_t lo32 = p.off32 + i * 4;
                for (unsigned int b = 0; b < layout->opCount; ++b)
                {
                    const DbLayoutOp &q = layout->ops[b];
                    if (b == a)
                        continue;
                    const uint32_t qlo = q.off64, qhi = q.off64 + q.count * q.elem64;
                    // benign: the member lies in the pointer's low 4 bytes at the same relative offset in both layouts
                    // (another arm reading the same disk bytes, MaterialArgumentDef::codeConst)
                    const bool sameBytes = qlo >= lo && qhi <= lo + 4 && q.off32 >= lo32 && q.off32 - lo32 == qlo - lo;
                    // handled by the loader with DB_RewidenPointer once it knows the pointer arm is live
                    const bool rewidened = !strcmp(layout->name, "cLeafBrushNode_s");
                    // pathnode_tree_t: child[1] and s.nodes are the same slot in both layouts
                    if (q.kind == DB_LAYOUT_PTR && q.off32 + (lo - q.off64) / q.elem64 * 4 == lo32 && lo >= q.off64)
                        continue;
                    if (qlo < hi && lo < qhi && !sameBytes && !rewidened)
                    {
                        fprintf(stderr, "overlap: %s ptr @%u/%u vs member @%u/%u\n", layout->name, lo32, lo, q.off32, qlo);
                        ++overlaps;
                    }
                }
            }
        }
    }
    CHECK(overlaps == 0);
    printf("checked %u layouts for union overlaps\n", g_dbLayoutCount);

    if (g_failures)
    {
        fprintf(stderr, "%d check(s) failed\n", g_failures);
        return 1;
    }
    printf("PASS: zone stream (follow, expand, strings, alias, interior pointer, insert, temp rewind)\n");
    return 0;
}
