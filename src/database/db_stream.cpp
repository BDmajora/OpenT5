#include "db_stream.h"
#include "db_layout.h"
#include <universal/assertive.h>
#include <qcommon/common.h>

#include <algorithm>
#include <vector>

XBlock *g_streamBlocks;
unsigned __int8 *g_streamPos;
unsigned int g_streamPosIndex;
unsigned int g_streamDelayIndex;
unsigned __int8 *g_streamPosArray[7];
unsigned int g_streamPosStackIndex;

StreamPosInfo g_streamPosStack[64];

// the 32-bit side of the stream positions (see db_stream.h)
static unsigned int g_streamPos32;
static unsigned int g_streamPos32Array[7];
static unsigned int g_streamBlockSize32[7];

// What was streamed at each 32-bit range of a block: raw bytes (layout null) or records of a layout. Appended in
// increasing start32 order; the temp block rewinds when its push scope ends, which drops the records past the rewind.
struct DbStreamRecord
{
    unsigned int start32;
    unsigned int size32;
    unsigned __int8 *native;
    const DbLayout *layout;
};
static std::vector<DbStreamRecord> g_streamRecords[7];

static void DB_RecordStream(unsigned int size32, const DbLayout *layout)
{
    if (!size32)
        return;
    std::vector<DbStreamRecord> &records = g_streamRecords[g_streamPosIndex];
    if (!layout && !records.empty())
    {
        DbStreamRecord &last = records.back();
        if (!last.layout && last.start32 + last.size32 == g_streamPos32 && last.native + last.size32 == g_streamPos)
        {
            last.size32 += size32; // merge contiguous raw ranges
            return;
        }
    }
    records.push_back({g_streamPos32, size32, g_streamPos, layout});
}

static void DB_RewindRecords(unsigned int index, unsigned int pos32)
{
    std::vector<DbStreamRecord> &records = g_streamRecords[index];
    while (!records.empty() && records.back().start32 >= pos32)
        records.pop_back();
}

unsigned int __cdecl DB_NativeBlockSize(unsigned int index, unsigned int size32)
{
    if (!size32)
        return 0;
    if (index != 0 && index != 4)
        return size32 + size32 / 64 + 0x1000;
    const unsigned int bounded = size32 / 4 + 0x600000;
    return size32 + (size32 < bounded ? size32 : bounded) + 0x1000;
}

void __cdecl DB_InitStreams(XBlock *blocks, const unsigned int *blockSize32)
{
    g_streamBlocks = blocks;
    g_streamPos = blocks->data;
    g_streamPos32 = 0;
    g_streamPosIndex = 0;
    g_streamDelayIndex = 0;
    g_streamPosArray[0] = 0;
    g_streamPosStackIndex = 0;
    for (int i = 0; i < 7; ++i)
    {
        if (i)
            g_streamPosArray[i] = blocks[i].data;
        g_streamPos32Array[i] = 0;
        g_streamBlockSize32[i] = blockSize32 ? blockSize32[i] : 0;
        g_streamRecords[i].clear();
    }
}

void __cdecl DB_PushStreamPos(unsigned int index)
{
    iassert(index < ARRAY_COUNT(g_streamPosArray));
    iassert(g_streamPosIndex < ARRAY_COUNT(g_streamPosArray));
    iassert(g_streamPosStackIndex < ARRAY_COUNT(g_streamPosStack));
    if (index >= ARRAY_COUNT(g_streamPosArray) || g_streamPosStackIndex >= ARRAY_COUNT(g_streamPosStack))
    {
        Com_Error(ERR_DROP, "zone stream push of block %u at depth %u is out of range", index, g_streamPosStackIndex);
        return;
    }

    g_streamPosStack[g_streamPosStackIndex].index = g_streamPosIndex;
    DB_SetStreamIndex(index);
    g_streamPosStack[g_streamPosStackIndex].pos = g_streamPos;
    g_streamPosStack[g_streamPosStackIndex++].pos32 = g_streamPos32;
}

void __cdecl DB_SetStreamIndex(unsigned int index)
{
    if (index >= ARRAY_COUNT(g_streamPosArray))
    {
        Com_Error(ERR_DROP, "zone stream block %u is out of range", index);
        return;
    }
    if (index != g_streamPosIndex)
    {
        g_streamPosArray[g_streamPosIndex] = g_streamPos;
        g_streamPos32Array[g_streamPosIndex] = g_streamPos32;
        g_streamPosIndex = index;
        g_streamPos = g_streamPosArray[index];
        g_streamPos32 = g_streamPos32Array[index];
        g_streamPosArray[index] = 0;
    }
}

void __cdecl DB_PopStreamPos()
{
    iassert(g_streamPosStackIndex > 0);
    if (!g_streamPosStackIndex)
    {
        Com_Error(ERR_DROP, "zone stream pop without a matching push");
        return;
    }
    --g_streamPosStackIndex;
    if (!g_streamPosIndex)
    {
        // the temp block's data from this scope is discarded
        g_streamPos = g_streamPosStack[g_streamPosStackIndex].pos;
        g_streamPos32 = g_streamPosStack[g_streamPosStackIndex].pos32;
        DB_RewindRecords(0, g_streamPos32);
    }
    DB_SetStreamIndex(g_streamPosStack[g_streamPosStackIndex].index);
}

unsigned __int8 *__cdecl DB_GetStreamPos()
{
    return g_streamPos;
}

unsigned int __cdecl DB_GetStreamPos32()
{
    return g_streamPos32;
}

unsigned __int8 *__cdecl DB_AllocStreamPos(int alignment)
{
    iassert(g_streamPos);
    g_streamPos32 = (g_streamPos32 + alignment) & ~(unsigned int)alignment;
    const uintptr_t nativeAlignment = alignment >= 3 && alignment < 7 ? 7 : (uintptr_t)alignment;
    g_streamPos = (unsigned __int8 *)(((uintptr_t)g_streamPos + nativeAlignment) & ~nativeAlignment);
    return g_streamPos;
}

static void DB_CheckStreamCapacity(size_t size64, unsigned int size32)
{
    const XBlock &block = g_streamBlocks[g_streamPosIndex];
    if (g_streamPos + size64 > block.data + block.size)
        Com_Error(ERR_DROP, "zone block %u: the native layout needs more than the %u bytes reserved for its %u-byte 32-bit "
                  "image (DB_AllocXBlocks)", g_streamPosIndex, block.size, g_streamBlockSize32[g_streamPosIndex]);
    iassert(!g_streamBlockSize32[g_streamPosIndex] || g_streamPos32 + size32 <= g_streamBlockSize32[g_streamPosIndex]);
}

void __cdecl DB_IncStreamPos(int size)
{
    iassert(g_streamPos);
    DB_CheckStreamCapacity(size, size);
    DB_RecordStream(size, nullptr);
    g_streamPos += size;
    g_streamPos32 += size;
}

void __cdecl DB_IncStreamPosRecords(const DbLayout *layout, unsigned int count)
{
    iassert(g_streamPos);
    const unsigned int size32 = layout->size32 * count;
    const size_t size64 = (size_t)layout->size64 * count;
    DB_CheckStreamCapacity(size64, size32);
    DB_RecordStream(size32, layout);
    g_streamPos += size64;
    g_streamPos32 += size32;
}

void __cdecl DB_IncStreamPosHead(const DbLayout *layout, unsigned int headSize32, unsigned int headSize64)
{
    iassert(g_streamPos);
    DB_CheckStreamCapacity(headSize64, headSize32);
    DB_RecordStream(headSize32, layout);
    g_streamPos += headSize64;
    g_streamPos32 += headSize32;
}

extern const DbLayout g_dbPointerLayout;

const void **__cdecl DB_InsertPointer()
{
    DB_PushStreamPos(4u);
    const void **pData = (const void **)DB_AllocStreamPos(3);
    DB_IncStreamPosRecords(&g_dbPointerLayout, 1);
    DB_PopStreamPos();
    return pData;
}

static const DbStreamRecord *DB_FindStreamRecord(unsigned int value, unsigned int &relativeOffset)
{
    const unsigned int index = (value - 1) >> 29;
    const unsigned int off32 = (value - 1) & 0x1FFFFFFF;
    if (index >= ARRAY_COUNT(g_streamRecords))
        return nullptr;
    const std::vector<DbStreamRecord> &records = g_streamRecords[index];
    // last record starting at or before off32
    size_t lo = 0, hi = records.size();
    while (lo < hi)
    {
        const size_t mid = (lo + hi) / 2;
        if (records[mid].start32 <= off32)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (!lo)
        return nullptr;
    const DbStreamRecord &rec = records[lo - 1];
    relativeOffset = off32 - rec.start32;
    return relativeOffset <= rec.size32 ? &rec : nullptr;
}

unsigned __int8 *__cdecl DB_ZoneOffsetToNative(unsigned int value)
{
    unsigned int rel;
    const DbStreamRecord *rec = DB_FindStreamRecord(value, rel);
    if (!rec)
        return nullptr;
    // rel == size32 is allowed for array end pointers.
    return rec->native + (rec->layout ? DB_MapRecordOffset(rec->layout, rel) : rel);
}

void *DB_ZoneOffsetToPointerArray(unsigned int value, unsigned int count, void *zeroSlots)
{
    unsigned int rel;
    const DbStreamRecord *rec = DB_FindStreamRecord(value, rel);
    const unsigned int slotSize = g_dbPointerLayout.size32;
    if (!rec || count > (rec->size32 - rel) / slotSize)
        return nullptr;
    if (rec->layout == &g_dbPointerLayout && rel % slotSize == 0)
        return rec->native + DB_MapRecordOffset(rec->layout, rel);

    // The packer can share an empty pointer array with other zero-filled bytes.
    // Use native null slots in place of the narrower range in the fastfile.
    const unsigned char *raw = rec->native + rel;
    if (!rec->layout && std::all_of(raw, raw + count * slotSize, [](unsigned char byte) { return byte == 0; }))
        return zeroSlots;
    return nullptr;
}

void DB_VisitStreamRecords(void (*visit)(unsigned int block, unsigned int size32, unsigned char *native, const DbLayout *layout))
{
    for (unsigned int block = 0; block < 7; ++block)
        for (const DbStreamRecord &record : g_streamRecords[block])
            visit(block, record.size32, record.native, record.layout);
}
