#pragma once

// Packs bytes into and out of caller owned buffers with bounds checks.
struct bdBytePacker
{
    // Copies byteCount bytes from src into dst at writeOffset.
    static bool appendBuffer(
        unsigned __int8 *dst,
        unsigned int dstCapacity,
        unsigned int writeOffset,
        unsigned int *newOffset,
        unsigned __int8 *src,
        unsigned int byteCount);

    // Writes val in one or two bytes.
    static bool appendEncodedUInt16(
        unsigned __int8 *dst,
        unsigned int dstCapacity,
        unsigned int writeOffset,
        unsigned int *newOffset,
        unsigned __int16 val);

    // Copies count bytes out of src at offset into dst.
    static bool removeBuffer(
        unsigned __int8 *src,
        unsigned int srcCapacity,
        unsigned int offset,
        unsigned int *newOffset,
        unsigned __int8 *dst,
        unsigned int count);

    // Reads a value written by appendEncodedUInt16.
    static bool removeEncodedUInt16(
        unsigned __int8 *src,
        unsigned int srcCapacity,
        unsigned int offset,
        unsigned int *newOffset,
        unsigned __int16 *val);

    // Moves offset back by bytes.
    static bool rewindBytes(
        const void *buffer,
        unsigned int bufferCapacity,
        unsigned int offset,
        unsigned int *newOffset,
        unsigned int bytes);

    // Moves offset forward by bytes.
    static bool skipBytes(
        const void *buffer,
        unsigned int bufferCapacity,
        unsigned int offset,
        unsigned int *newOffset,
        unsigned int bytes);
};
