#include "bdBytePacker.h"
#include <DemonWare/bdPlatform/bdPlatformLog/bdPlatformLog.h>
#include <cstring>

// Returns true when count bytes starting at offset fit inside capacity.
static bool bdBytePackerFits(unsigned int capacity, unsigned int offset, unsigned int count)
{
    return offset <= capacity && count <= capacity - offset;
}

// Copies byteCount bytes from src into dst at writeOffset and stores the end offset in newOffset.
bool bdBytePacker::appendBuffer(
    unsigned __int8 *dst,
    unsigned int dstCapacity,
    unsigned int writeOffset,
    unsigned int *newOffset,
    unsigned __int8 *src,
    unsigned int byteCount)
{
    *newOffset = writeOffset + byteCount;
    if (!dst || !src)
        return true;
    if (!bdBytePackerFits(dstCapacity, writeOffset, byteCount))
    {
        bdLogMessage(
            BD_LOG_WARNING,
            "warn/",
            "byte packer",
            "C:\\projects_pc\\cod\\codsrc\\DemonWare\\bdCore\\bdUtilities\\bdBytePacker.cpp",
            "bdBytePacker::appendBuffer",
            0x24u,
            "Not enough room left to write %u bytes.",
            byteCount);
        return false;
    }
    if (byteCount)
        memmove(&dst[writeOffset], src, byteCount);
    return true;
}

// Writes val as one byte below 0x80 or as two big endian bytes with the top bit set.
bool __cdecl bdBytePacker::appendEncodedUInt16(
    unsigned __int8 *dst,
    unsigned int dstCapacity,
    unsigned int writeOffset,
    unsigned int *newOffset,
    unsigned __int16 val)
{
    if (val <= 0x7Fu)
    {
        unsigned __int8 byte = static_cast<unsigned __int8>(val);
        return appendBuffer(dst, dstCapacity, writeOffset, newOffset, &byte, 1u);
    }
    const unsigned __int16 encoded = static_cast<unsigned __int16>(val | 0x8000u);
    unsigned __int8 high = static_cast<unsigned __int8>(encoded >> 8);
    if (!appendBuffer(dst, dstCapacity, writeOffset, newOffset, &high, 1u))
        return false;
    unsigned __int8 low = static_cast<unsigned __int8>(encoded);
    return appendBuffer(dst, dstCapacity, *newOffset, newOffset, &low, 1u);
}

// Copies count bytes from src at offset into dst and stores the end offset in newOffset.
bool __cdecl bdBytePacker::removeBuffer(
    unsigned __int8 *src,
    unsigned int srcCapacity,
    unsigned int offset,
    unsigned int *newOffset,
    unsigned __int8 *dst,
    unsigned int count)
{
    *newOffset = offset + count;
    if (!dst || !src)
        return true;
    if (!bdBytePackerFits(srcCapacity, offset, count))
    {
        bdLogMessage(
            BD_LOG_WARNING,
            "warn/",
            "byte packer",
            "C:\\projects_pc\\cod\\codsrc\\DemonWare\\bdCore\\bdUtilities\\bdBytePacker.cpp",
            "bdBytePacker::removeBuffer",
            0x6Au,
            "Not enough data left to read %u bytes.",
            count);
        return false;
    }
    if (count)
        memmove(dst, &src[offset], count);
    return true;
}

// Reads a value written by appendEncodedUInt16.
bool __cdecl bdBytePacker::removeEncodedUInt16(
    unsigned __int8 *src,
    unsigned int srcCapacity,
    unsigned int offset,
    unsigned int *newOffset,
    unsigned __int16 *val)
{
    unsigned __int8 high = 0;
    bool ok = removeBuffer(src, srcCapacity, offset, newOffset, &high, 1u);
    if (high < 0x80u)
    {
        *val = high;
        return ok;
    }
    unsigned __int8 low = 0;
    ok = ok && removeBuffer(src, srcCapacity, *newOffset, newOffset, &low, 1u);
    *val = static_cast<unsigned __int16>(((high & 0x7Fu) << 8) + low);
    return ok;
}

// Moves offset back by bytes and fails when offset is smaller than bytes.
bool __cdecl bdBytePacker::rewindBytes(
    const void *buffer,
    unsigned int bufferCapacity,
    unsigned int offset,
    unsigned int *newOffset,
    unsigned int bytes)
{
    *newOffset = offset - bytes;
    return buffer && offset >= bytes;
}

// Moves offset forward by bytes and fails when the result passes bufferCapacity.
bool __cdecl bdBytePacker::skipBytes(
    const void *buffer,
    unsigned int bufferCapacity,
    unsigned int offset,
    unsigned int *newOffset,
    unsigned int bytes)
{
    *newOffset = offset + bytes;
    return buffer && bdBytePackerFits(bufferCapacity, offset, bytes);
}
