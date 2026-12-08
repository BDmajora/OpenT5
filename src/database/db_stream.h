#pragma once
#include "db_registry.h"

struct DbLayout;

// Zone streams (64-bit port): the fastfile describes every block in its 32-bit layout (block sizes, alignments and
// every pointer, which is an offset into that 32-bit image). The loader expands each struct into its native layout
// as it streams (DB_LoadStream), so every block keeps two positions: the native write position (g_streamPos, in the
// block's native memory) and the 32-bit position the fastfile's offsets refer to. Each advance records what was
// placed at that 32-bit range, so DB_ZoneOffsetToNative can turn a fastfile offset into the native address.
struct StreamPosInfo
{
    unsigned __int8 *pos;
    unsigned int pos32;
    unsigned int index;
};

// Native bytes to reserve for a block whose 32-bit image is size32 bytes. Only the temp and virtual blocks hold structs
// with pointers. Measured over all 158 retail zones (make -C tests/zone check-zones): they grow by at most 0.69x and
// 4.8 MB over a quarter of the image; the other blocks hold raw data and grow by at most 488 bytes.
unsigned int __cdecl DB_NativeBlockSize(unsigned int index, unsigned int size32);
void __cdecl DB_InitStreams(XBlock *blocks, const unsigned int *blockSize32);
void __cdecl DB_PushStreamPos(unsigned int index);
void __cdecl DB_SetStreamIndex(unsigned int index);
void __cdecl DB_PopStreamPos();
unsigned __int8 *__cdecl DB_GetStreamPos();
// Aligns both positions: the 32-bit one to (alignment + 1) as the fastfile expects, the native one to at least 8
// bytes for anything aligned to 4 or more (native structs with pointers need it).
unsigned __int8 *__cdecl DB_AllocStreamPos(int alignment);
// Advances over `size` bytes that are the same in both layouts (strings, byte / short / int / float arrays).
void __cdecl DB_IncStreamPos(int size);
// Advances over `count` records of `layout` (size32 bytes each in the fastfile, size64 natively).
void __cdecl DB_IncStreamPosRecords(const DbLayout *layout, unsigned int count);
// Advances over the first size32 bytes (headSize64 natively) of one record whose variable-length tail is streamed next.
void __cdecl DB_IncStreamPosHead(const DbLayout *layout, unsigned int headSize32, unsigned int headSize64);
const void **__cdecl DB_InsertPointer();
unsigned int __cdecl DB_GetStreamPos32();
// Native address of a fastfile offset (block index in the top 3 bits of value - 1, 32-bit position below), or
// null when nothing was streamed there.
unsigned __int8 *__cdecl DB_ZoneOffsetToNative(unsigned int value);
void *DB_ZoneOffsetToPointerArray(unsigned int value, unsigned int count, void *zeroSlots);

extern XBlock *g_streamBlocks;
extern unsigned __int8 *g_streamPos;
extern unsigned int g_streamPosIndex;
extern unsigned int g_streamDelayIndex;
extern unsigned __int8 *g_streamPosArray[7];
extern unsigned int g_streamPosStackIndex;

// Every recorded range (tests/zone checks the expanded records).
void DB_VisitStreamRecords(void (*visit)(unsigned int block, unsigned int size32, unsigned char *native, const DbLayout *layout));
