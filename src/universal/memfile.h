#pragma once
#include <cstddef>

struct MemoryFile // sizeof=0x8024
{                                       // XREF: SaveGame/r
                                        // ?UI_Gametype_UploadToFileShare_f@@YAXXZ/r ...
    unsigned __int8 *buffer;
    int bufferSize;
    int bytesUsed;
    int cacheBufferUsed;
    int segmentIndex;
    union
    {
        int segmentStart; // writer: offset of the segment length
        int segmentEnd;   // reader: end of the current segment
    };
    int nonZeroCount;
    int zeroCount;
    bool errorOnOverflow;
    bool memoryOverflow;
    bool compress_enabled;
    bool rle_enabled;
    bool is_writing;
    // padding byte
    // padding byte
    // padding byte
    int cacheBufferAvail;
    unsigned __int8 cacheBuffer[32760];
};

void __cdecl MemFile_CommonInit(
                MemoryFile *memFile,
                int size,
                unsigned __int8 *buffer,
                bool errorOnOverflow,
                bool compress_enabled);
void __cdecl MemFile_InitForReading(MemoryFile *memFile, int size, unsigned __int8 *buffer, bool compress_enabled);
void __cdecl MemFile_InitForWriting(
                MemoryFile *memFile,
                int size,
                unsigned __int8 *buffer,
                bool errorOnOverflow,
                bool compress_enabled);
void __cdecl MemFile_StartSegment(MemoryFile *memFile, int index);
void __cdecl MemFile_EndSegment(MemoryFile *memFile);
void __cdecl MemFile_MoveToSegment(MemoryFile *memFile, int index);
void __cdecl MemFile_inflateInit(MemoryFile *memFile);
unsigned __int8 *__cdecl MemFile_GetSegmentAddess(MemoryFile *memFile, unsigned int index);
bool __cdecl MemFile_IsReading(MemoryFile *memFile);
void __cdecl MemFile_WriteDataFlushInternal(MemoryFile *memFile);
void __cdecl MemFile_WriteData(MemoryFile *memFile, size_t byteCount, const unsigned __int8 *p);
void __cdecl MemFile_WriteCString(MemoryFile *memFile, const char *string);
char *__cdecl MemFile_ReadCString(MemoryFile *memFile);
void __cdecl MemFile_ReadData(MemoryFile *memFile, int byteCount, unsigned __int8 *p);

void __cdecl MemFile_WriteInt(MemoryFile *memFile, int value);
void __cdecl MemFile_WriteFloat(MemoryFile *memFile, float valuef);


