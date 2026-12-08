#include "db_stream_load.h"
#include "db_stream.h"
#include <universal/assertive.h>
#include <qcommon/common.h>
#include <string.h>
#include "db_file_load.h"
#include <clientscript/cscr_stringlist.h>

#include <vector>

StreamDelayInfo g_streamDelayArray[4096];

static const DbLayoutOp g_dbPointerOps[] = {{DB_LAYOUT_PTR, 0, 0, 1, 4, (uint32_t)sizeof(void *), nullptr}};
const DbLayout g_dbPointerLayout = {"pointer", 4, (uint32_t)sizeof(void *), g_dbPointerOps, 1};

// 32-bit bytes of the records being expanded
static thread_local std::vector<unsigned char> s_streamScratch;

static void DB_LoadRecords(unsigned __int8 *ptr, int size32, const DbLayout *layout, unsigned int count)
{
    s_streamScratch.resize(size32);
    DB_LoadXFileData(s_streamScratch.data(), size32);
    DB_ExpandRecords(layout, ptr, s_streamScratch.data(), count);
}

static bool DB_StreamDelayed()
{
    // blocks 1-3 (runtime, large_runtime, physical_runtime): 1 is zero-filled, 2 and 3 are read after the asset list
    return g_streamPosIndex - 1 < 3;
}

static void DB_QueueDelayedStream(const void *ptr, int size, const DbLayout *layout, unsigned int count)
{
    if (g_streamDelayIndex >= ARRAY_COUNT(g_streamDelayArray))
    {
        Com_Error(ERR_DROP, "too many delayed zone streams (%u)", g_streamDelayIndex);
        return;
    }
    g_streamDelayArray[g_streamDelayIndex++] = {ptr, size, layout, count};
}

void __cdecl Load_Stream(bool atStreamStart, unsigned __int8 *ptr, int size)
{
    iassert(atStreamStart == (ptr == DB_GetStreamPos()));
    if (atStreamStart && size)
    {
        if (DB_StreamDelayed())
        {
            if (g_streamPosIndex == 1)
                memset(ptr, 0, size);
            else
                DB_QueueDelayedStream(ptr, size, nullptr, 0);
        }
        else
        {
            DB_LoadXFileData(ptr, size);
        }
        DB_IncStreamPos(size);
    }
}

void __cdecl Load_StreamRecords(bool atStreamStart, unsigned __int8 *ptr, int size32, const DbLayout *layout)
{
    iassert(atStreamStart == (ptr == DB_GetStreamPos()));
    if (!atStreamStart || !size32)
        return; // already expanded as part of the enclosing record
    if (size32 % layout->size32)
        Com_Error(ERR_DROP, "zone stream of %d bytes is not a whole number of %s (%u bytes)", size32, layout->name,
                  layout->size32);
    const unsigned int count = size32 / layout->size32;
    if (DB_StreamDelayed())
    {
        if (g_streamPosIndex == 1)
            memset(ptr, 0, (size_t)layout->size64 * count);
        else
            DB_QueueDelayedStream(ptr, size32, layout, count);
    }
    else
    {
        DB_LoadRecords(ptr, size32, layout, count);
    }
    DB_IncStreamPosRecords(layout, count);
}

void __cdecl Load_StreamHead(unsigned __int8 *ptr, int size32, unsigned int headSize64, const DbLayout *layout)
{
    iassert(ptr == DB_GetStreamPos());
    if (DB_StreamDelayed())
    {
        Com_Error(ERR_DROP, "variable-length %s in runtime zone block %u", layout->name, g_streamPosIndex);
        return;
    }
    s_streamScratch.resize(size32);
    DB_LoadXFileData(s_streamScratch.data(), size32);
    memset(ptr, 0, headSize64);
    DB_ExpandRecordHead(layout, ptr, s_streamScratch.data(), size32);
    DB_IncStreamPosHead(layout, size32, headSize64);
}

void __cdecl Load_DelayStream()
{
    for (unsigned int index = 0; index < g_streamDelayIndex; ++index)
    {
        const StreamDelayInfo &info = g_streamDelayArray[index];
        if (info.layout)
            DB_LoadRecords((unsigned __int8 *)info.ptr, info.size, info.layout, info.count);
        else
            DB_LoadXFileData((unsigned __int8 *)info.ptr, info.size);
    }
}

// The fastfile offset a pointer slot holds (widened by the expander, so only the low 32 bits are the offset).
static unsigned int DB_SlotOffset(const void *slot)
{
    uintptr_t value;
    memcpy(&value, slot, sizeof(value));
    return (unsigned int)value;
}

static unsigned __int8 *DB_ResolveZoneOffset(unsigned int offset)
{
    iassert(offset && offset < 0xFFFFFFFE);
    unsigned __int8 *native = DB_ZoneOffsetToNative(offset);
    if (!native)
        Com_Error(ERR_DROP, "zone offset 0x%08x (block %u, 32-bit position 0x%x) points at nothing streamed", offset,
                  (offset - 1) >> 29, (offset - 1) & 0x1FFFFFFF);
    return native;
}

void __cdecl DB_ConvertOffsetToAlias(void *slot)
{
    // the offset names a pointer slot streamed earlier: copy the (native) pointer stored there
    const unsigned __int8 *target = DB_ResolveZoneOffset(DB_SlotOffset(slot));
    if (!target)
        return;
    uintptr_t alias;
    memcpy(&alias, target, sizeof(alias));
    memcpy(slot, &alias, sizeof(alias));
}

void __cdecl DB_ConvertOffsetToPointer(void *slot)
{
    const uintptr_t native = (uintptr_t)DB_ResolveZoneOffset(DB_SlotOffset(slot));
    memcpy(slot, &native, sizeof(native));
}

void __cdecl Load_XStringCustom(const char **str)
{
    unsigned __int8 *numBytesLoaded = DB_LoadXFileDataNullTerminated((unsigned __int8 *)*str);
    DB_IncStreamPos((int)(intptr_t)numBytesLoaded);
}

void __cdecl Load_TempStringCustom(const char **str)
{
    Load_XStringCustom(str);
    // the loaded text becomes a script string id
    *str = (const char *)(uintptr_t)SL_GetString((char *)*str, 4u, SCRIPTINSTANCE_SERVER);
}
