#include "memfile.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <live/live.h>
#include <qcommon/common.h>

#include "assertive.h"
#include "mem_largelocal.h"
#include "memfile_lzo.h"

namespace
{
constexpr int LengthBytes = sizeof(uint32_t);
constexpr unsigned int SegmentCount = 6;
constexpr char ReadError[] = "Trying to read corrupted file";
constexpr char WriteError[] = "Memory file write exceeded capacity or used an invalid segment";

void MemFile_Fail(MemoryFile *memFile, const char *message)
{
    memFile->memoryOverflow = true;
    if (memFile->errorOnOverflow)
        Com_Error(ERR_DROP, "%s", message);
    Com_Printf(10, "%s\n", message);
}

bool MemFile_HasSpace(int position, int limit, size_t count)
{
    return position >= 0 && position <= limit && count <= static_cast<size_t>(limit - position);
}

uint32_t MemFile_LoadLength(const unsigned char *data)
{
    uint32_t length;
    std::memcpy(&length, data, sizeof(length));
    return length;
}

void MemFile_CheckGuests()
{
    const int error = Live_CountGuestsInUse();
    iassert(error == 0);
}
}

void __cdecl MemFile_CommonInit(MemoryFile *memFile, int size, unsigned char *buffer,
                                bool errorOnOverflow, bool compress_enabled)
{
    memFile->buffer = buffer;
    memFile->bufferSize = size;
    memFile->bytesUsed = 0;
    memFile->errorOnOverflow = errorOnOverflow;
    memFile->memoryOverflow = false;
    memFile->segmentIndex = -1;
    memFile->segmentStart = 0;
    memFile->compress_enabled = compress_enabled;
    memFile->rle_enabled = !compress_enabled;
    memFile->cacheBufferUsed = 0;
    memFile->cacheBufferAvail = 0;
    memFile->zeroCount = 0;
    memFile->nonZeroCount = 0;

    static const int lzoStatus = lzo_init();
    (void)lzoStatus;
    if (!buffer || size < 0)
        MemFile_Fail(memFile, "Invalid memory file buffer");
}

void __cdecl MemFile_InitForReading(MemoryFile *memFile, int size, unsigned char *buffer, bool compress_enabled)
{
    MemFile_CommonInit(memFile, size, buffer, true, compress_enabled);
    memFile->is_writing = false;
    MemFile_MoveToSegment(memFile, 0);
}

void __cdecl MemFile_InitForWriting(MemoryFile *memFile, int size, unsigned char *buffer,
                                    bool errorOnOverflow, bool compress_enabled)
{
    MemFile_CommonInit(memFile, size, buffer, errorOnOverflow, compress_enabled);
    memFile->is_writing = true;
    MemFile_StartSegment(memFile, 0);
}

void __cdecl MemFile_StartSegment(MemoryFile *memFile, int index)
{
    if (memFile->memoryOverflow)
        return;

    const int previous = memFile->segmentIndex;
    if (index != -1 && (index != previous + 1 || static_cast<unsigned int>(index) >= SegmentCount))
    {
        MemFile_Fail(memFile, WriteError);
        return;
    }

    if (previous >= 0)
        MemFile_EndSegment(memFile);
    if (memFile->memoryOverflow)
        return;

    if (index < 0)
    {
        memFile->bufferSize = memFile->bytesUsed;
        return;
    }
    if (!MemFile_HasSpace(memFile->bytesUsed, memFile->bufferSize, LengthBytes))
    {
        MemFile_Fail(memFile, WriteError);
        return;
    }

    memFile->segmentIndex = index;
    memFile->segmentStart = memFile->bytesUsed;
    memFile->bytesUsed += LengthBytes;
}

void __cdecl MemFile_EndSegment(MemoryFile *memFile)
{
    if (memFile->memoryOverflow || memFile->segmentIndex < 0)
        return;

    MemFile_WriteDataFlushInternal(memFile);
    if (memFile->memoryOverflow)
        return;

    MemFile_CheckGuests();
    const auto length = static_cast<uint32_t>(memFile->bytesUsed - memFile->segmentStart);
    std::memcpy(memFile->buffer + memFile->segmentStart, &length, sizeof(length));
    memFile->segmentIndex = -1;
}

void __cdecl MemFile_MoveToSegment(MemoryFile *memFile, int index)
{
    if (memFile->memoryOverflow)
        return;
    if (memFile->segmentIndex >= 0)
        MemFile_CheckGuests();
    if (index == -1)
    {
        memFile->segmentIndex = -1;
        return;
    }

    const auto *segment = MemFile_GetSegmentAddess(memFile, index);
    if (!segment)
        return;
    const auto offset = static_cast<int>(segment - memFile->buffer);
    memFile->segmentIndex = index;
    memFile->segmentEnd = offset + static_cast<int>(MemFile_LoadLength(segment));
    memFile->bytesUsed = offset + LengthBytes;
    memFile->nonZeroCount = 0;
    memFile->zeroCount = 0;
    MemFile_inflateInit(memFile);
}

void __cdecl MemFile_inflateInit(MemoryFile *memFile)
{
    memFile->cacheBufferAvail = 0;
    memFile->cacheBufferUsed = 0;
}

unsigned char *__cdecl MemFile_GetSegmentAddess(MemoryFile *memFile, unsigned int index)
{
    if (memFile->memoryOverflow)
        return nullptr;
    if (index < SegmentCount)
    {
        int offset = 0;
        for (unsigned int i = 0; i <= index; ++i)
        {
            if (!MemFile_HasSpace(offset, memFile->bufferSize, LengthBytes))
                break;
            auto *segment = memFile->buffer + offset;
            const uint32_t length = MemFile_LoadLength(segment);
            if (length < LengthBytes || !MemFile_HasSpace(offset, memFile->bufferSize, length))
                break;
            if (i == index)
                return segment;
            offset += static_cast<int>(length);
        }
    }
    MemFile_Fail(memFile, ReadError);
    return nullptr;
}

bool __cdecl MemFile_IsReading(MemoryFile *memFile)
{
    return !memFile->is_writing;
}

void __cdecl MemFile_WriteDataFlushInternal(MemoryFile *memFile)
{
    if (memFile->memoryOverflow || memFile->cacheBufferUsed == 0)
        return;

    if (memFile->compress_enabled)
    {
        // miniLZO requires this worst-case destination capacity, regardless of the final block length.
        constexpr size_t CacheSize = sizeof(memFile->cacheBuffer);
        unsigned char compressed[CacheSize + CacheSize / 16 + 64 + 3];
        uint32_t length;
        int status;
        {
            LargeLocal workmem(LZO1X_1_MEM_COMPRESS);
            status = MemFile_LzoCompress(memFile->cacheBuffer, memFile->cacheBufferUsed, compressed,
                                         &length, workmem.GetBuf());
        }
        if (status != LZO_E_OK || !MemFile_HasSpace(memFile->bytesUsed, memFile->bufferSize, LengthBytes + length))
        {
            MemFile_Fail(memFile, WriteError);
            return;
        }
        auto *output = memFile->buffer + memFile->bytesUsed;
        std::memcpy(output, &length, sizeof(length));
        std::memcpy(output + LengthBytes, compressed, length);
        memFile->bytesUsed += LengthBytes + static_cast<int>(length);
    }
    else
    {
        if (!MemFile_HasSpace(memFile->bytesUsed, memFile->bufferSize, memFile->cacheBufferUsed))
        {
            MemFile_Fail(memFile, WriteError);
            return;
        }
        std::memcpy(memFile->buffer + memFile->bytesUsed, memFile->cacheBuffer, memFile->cacheBufferUsed);
        memFile->bytesUsed += memFile->cacheBufferUsed;
    }
    memFile->cacheBufferUsed = 0;
}

void __cdecl MemFile_WriteData(MemoryFile *memFile, size_t byteCount, const unsigned char *source)
{
    if (memFile->memoryOverflow || byteCount == 0)
        return;
    if (!source || byteCount > INT32_MAX)
    {
        MemFile_Fail(memFile, WriteError);
        return;
    }
    constexpr size_t CacheSize = sizeof(memFile->cacheBuffer);
    if (byteCount < CacheSize - memFile->cacheBufferUsed)
    {
        std::memcpy(memFile->cacheBuffer + memFile->cacheBufferUsed, source, byteCount);
        memFile->cacheBufferUsed += static_cast<int>(byteCount);
        return;
    }

    MemFile_WriteDataFlushInternal(memFile);
    if (memFile->memoryOverflow)
        return;
    if (!memFile->compress_enabled)
    {
        if (!MemFile_HasSpace(memFile->bytesUsed, memFile->bufferSize, byteCount))
        {
            MemFile_Fail(memFile, WriteError);
            return;
        }
        std::memcpy(memFile->buffer + memFile->bytesUsed, source, byteCount);
        memFile->bytesUsed += static_cast<int>(byteCount);
        return;
    }

    while (byteCount > CacheSize)
    {
        std::memcpy(memFile->cacheBuffer, source, CacheSize);
        memFile->cacheBufferUsed = CacheSize;
        MemFile_WriteDataFlushInternal(memFile);
        if (memFile->memoryOverflow)
            return;
        source += CacheSize;
        byteCount -= CacheSize;
    }
    std::memcpy(memFile->cacheBuffer, source, byteCount);
    memFile->cacheBufferUsed = static_cast<int>(byteCount);
}

void __cdecl MemFile_WriteCString(MemoryFile *memFile, const char *string)
{
    if (!string)
    {
        MemFile_Fail(memFile, WriteError);
        return;
    }
    MemFile_WriteData(memFile, std::strlen(string) + 1, reinterpret_cast<const unsigned char *>(string));
}

char *__cdecl MemFile_ReadCString(MemoryFile *memFile)
{
    static thread_local char string[1024];
    for (char &character : string)
    {
        MemFile_ReadData(memFile, 1, reinterpret_cast<unsigned char *>(&character));
        if (memFile->memoryOverflow)
            break;
        if (!character)
            return string;
    }
    if (!memFile->memoryOverflow)
        MemFile_Fail(memFile, ReadError);
    string[0] = '\0';
    return string;
}

void __cdecl MemFile_ReadData(MemoryFile *memFile, int byteCount, unsigned char *dest)
{
    if (memFile->memoryOverflow || byteCount == 0)
        return;
    if (byteCount < 0 || !dest || !MemFile_IsReading(memFile) || memFile->segmentIndex < 0)
    {
        MemFile_Fail(memFile, ReadError);
        return;
    }

    if (!memFile->compress_enabled)
    {
        if (!MemFile_HasSpace(memFile->bytesUsed, memFile->segmentEnd, byteCount))
        {
            MemFile_Fail(memFile, ReadError);
            return;
        }
        std::memcpy(dest, memFile->buffer + memFile->bytesUsed, byteCount);
        memFile->bytesUsed += byteCount;
        return;
    }

    while (byteCount > 0)
    {
        if (memFile->cacheBufferUsed == memFile->cacheBufferAvail)
        {
            if (!MemFile_HasSpace(memFile->bytesUsed, memFile->segmentEnd, LengthBytes))
            {
                MemFile_Fail(memFile, ReadError);
                return;
            }
            const uint32_t length = MemFile_LoadLength(memFile->buffer + memFile->bytesUsed);
            const int offset = memFile->bytesUsed + LengthBytes;
            if (!MemFile_HasSpace(offset, memFile->segmentEnd, length))
            {
                MemFile_Fail(memFile, ReadError);
                return;
            }

            uint32_t available = sizeof(memFile->cacheBuffer);
            if (MemFile_LzoDecompress(memFile->buffer + offset, length, memFile->cacheBuffer, &available) != LZO_E_OK ||
                available == 0)
            {
                MemFile_Fail(memFile, ReadError);
                return;
            }
            memFile->bytesUsed = offset + static_cast<int>(length);
            memFile->cacheBufferAvail = static_cast<int>(available);
            memFile->cacheBufferUsed = 0;
        }
        const int count = std::min(byteCount, memFile->cacheBufferAvail - memFile->cacheBufferUsed);
        std::memcpy(dest, memFile->cacheBuffer + memFile->cacheBufferUsed, count);
        memFile->cacheBufferUsed += count;
        dest += count;
        byteCount -= count;
    }
}

void __cdecl MemFile_WriteInt(MemoryFile *memFile, int value)
{
    if (memFile->cacheBufferUsed + sizeof(value) >= sizeof(memFile->cacheBuffer))
        MemFile_WriteDataFlushInternal(memFile);
    MemFile_WriteData(memFile, sizeof(value), reinterpret_cast<const unsigned char *>(&value));
}

void __cdecl MemFile_WriteFloat(MemoryFile *memFile, float value)
{
    if (memFile->cacheBufferUsed + sizeof(value) >= sizeof(memFile->cacheBuffer))
        MemFile_WriteDataFlushInternal(memFile);
    MemFile_WriteData(memFile, sizeof(value), reinterpret_cast<const unsigned char *>(&value));
}
