#include "bdBitBuffer.h"
#include <universal/q_shared.h>
#include <DemonWare/bdPlatform/bdPlatformLog/bdPlatformLog.h>
#include <DemonWare/bdCore/bdUtilities/bdBitOperations.h>
#include <cstring>

// Creates a buffer with room for size bits and writes the type check flag as its first bit.
bdBitBuffer::bdBitBuffer(unsigned int size, bool typeChecked)
{
    m_refCount = 0;
    m_data.m_data = 0;
    m_data.m_size = 0;
    m_data.m_capacity = 0;
    const unsigned int bytes = (size >> 3) + ((size & 7) != 0);
    if (bytes)
    {
        m_data.m_data = static_cast<unsigned __int8 *>(bdMemory::allocate(bytes));
        if (m_data.m_data)
            m_data.m_capacity = bytes;
    }
    m_writePosition = 0;
    m_maxWritePosition = 0;
    m_readPosition = 0;
    m_failedRead = 0;
    m_typeChecked = typeChecked;
    unsigned char flag = m_typeChecked ? 0xFF : 0;
    writeBits(&flag, 1u);
    m_readPosition = 1;
}

// Returns whether values carry a type tag.
bool bdBitBuffer::getTypeCheck()
{
    return m_typeChecked;
}

// Copies size bits at the read position into buf and fails when fewer bits were written.
bool bdBitBuffer::readBits(char *buf, unsigned int size)
{
    if (!size)
        return true;
    if (!buf || size > m_maxWritePosition || m_readPosition > m_maxWritePosition - size)
    {
        m_failedRead = 1;
        return false;
    }
    unsigned int byteIndex = m_readPosition >> 3;
    while (size)
    {
        if (byteIndex >= m_data.m_size)
        {
            m_failedRead = 1;
            return false;
        }
        const unsigned int chunk = size >= 8 ? 8 : size;
        const unsigned int current = m_data.m_data[byteIndex++];
        const unsigned int bitOffset = m_readPosition & 7;
        const unsigned int mask = 255u >> (8 - chunk);
        if (chunk + bitOffset <= 8)
        {
            *buf++ = static_cast<char>(mask & (current >> bitOffset));
        }
        else
        {
            if (byteIndex >= m_data.m_size)
            {
                m_failedRead = 1;
                return false;
            }
            *buf++ = static_cast<char>(mask & ((m_data.m_data[byteIndex] << (8 - bitOffset)) | (current >> bitOffset)));
        }
        m_readPosition += chunk;
        size -= chunk;
    }
    return true;
}

// Reads a type tag and fails when it differs from type.
bool bdBitBuffer::readDataType(enum bdBitBufferDataType type)
{
    if (!m_typeChecked)
        return true;
    unsigned int read = 0;
    if (!readRangedUInt32(&read, 0, 0x1Fu, 0))
        return false;
    if (read == static_cast<unsigned int>(type))
        return true;
    char expected[40];
    char found[40];
    typeToString(type, expected, sizeof(expected));
    typeToString(static_cast<bdBitBufferDataType>(read), found, sizeof(found));
    bdLogMessage(
        BD_LOG_ERROR,
        "err/",
        "bdCore/bitBuffer",
        "C:\\projects_pc\\cod\\codsrc\\DemonWare\\bdCore\\bdContainers\\bdBitBuffer.cpp",
        "bdBitBuffer::readDataType",
        0x20Bu,
        "Expected: %s , read: %s ",
        expected,
        found);
    return false;
}

// Reads a 32 bit signed integer.
bool bdBitBuffer::readInt32(int *out)
{
    unsigned char bytes[4] = {};
    if (!readDataType(BD_BB_SIGNED_INTEGER32_TYPE) || !readBits(reinterpret_cast<char *>(bytes), 32u))
        return false;
    std::memcpy(out, bytes, sizeof(*out));
    return true;
}

// Reads a value between start and end packed in the fewest bits that hold end minus start.
bool bdBitBuffer::readRangedUInt32(unsigned int *buf, unsigned int start, unsigned int end, bool typeChecked)
{
    bool ok = true;
    if (typeChecked)
    {
        ok = readDataType(BD_BB_RANGED_UNSIGNED_INTEGER32_TYPE);
        if (m_typeChecked)
        {
            unsigned int readStart = 0;
            unsigned int readEnd = 0;
            ok = ok && readUInt32(&readStart);
            ok = ok && readUInt32(&readEnd);
            if (ok && (start != readStart || end != readEnd))
                bdLogMessage(
                    BD_LOG_ERROR,
                    "err/",
                    "bdCore/bitBuffer",
                    "C:\\projects_pc\\cod\\codsrc\\DemonWare\\bdCore\\bdContainers\\bdBitBuffer.cpp",
                    "bdBitBuffer::readRangedUInt32",
                    0x11Du,
                    "Range error. Expected: (%u,%u), read: (%u,%u)",
                    start,
                    end,
                    readStart,
                    readEnd);
        }
    }
    if (!ok)
        return false;
    const unsigned int bits = end != start ? bdBitOperations::highBitNumber(end - start) + 1 : 0;
    unsigned char bytes[4] = {};
    if (!readBits(reinterpret_cast<char *>(bytes), bits))
        return false;
    unsigned int value;
    std::memcpy(&value, bytes, sizeof(value));
    value += start;
    *buf = value > end ? end : (value < start ? start : value);
    return true;
}

// Reads an unsigned byte.
bool __thiscall bdBitBuffer::readUByte8(char *buf)
{
    return readDataType(BD_BB_UNSIGNED_CHAR8_TYPE) && readBits(buf, 8u);
}

// Reads a 32 bit unsigned integer.
bool bdBitBuffer::readUInt32(unsigned int *out)
{
    unsigned char bytes[4] = {};
    if (!readDataType(BD_BB_UNSIGNED_INTEGER32_TYPE) || !readBits(reinterpret_cast<char *>(bytes), 32u))
        return false;
    std::memcpy(out, bytes, sizeof(*out));
    return true;
}

// Stores whether values carry a type tag.
void bdBitBuffer::setTypeCheck(bool val)
{
    m_typeChecked = val;
}

// Copies the name of type into dst and terminates it within size bytes.
void __cdecl bdBitBuffer::typeToString(enum bdBitBufferDataType type, char *const dst, unsigned int size)
{
    static const char *const names[23] = {
        "NoType", "Bool", "Char8", "UChar8", "WChar16", "Int16", "UInt16", "Int32", "UInt32", "Int64", "UInt64",
        "RangedInt32", "RangeUInt32", "Float32", "Float64", "RangeFloat32", "String", "String", "MultiByteString",
        "Blob", "NaN", "FullType", "Unknown Type" };
    if (!dst || !size)
        return;
    int index = static_cast<int>(type);
    if (index < 0)
        index = 0;
    if (index > 22)
        index = 22;
    strncpy(dst, names[index], size);
    dst[size - 1] = 0;
}

// Appends size bits from buf at the write position and grows the storage to fit.
void bdBitBuffer::writeBits(unsigned char *buf, unsigned int size)
{
    if (!size || !buf || size > UINT32_MAX - m_writePosition)
        return;
    const unsigned int lastByte = (m_writePosition + size - 1) >> 3;
    if (lastByte >= m_data.m_size)
    {
        m_data.setGrow(lastByte, 0);
        if (lastByte >= m_data.m_size)
            return;
    }
    const unsigned int lastSourceByte = (size - 1) >> 3;
    unsigned int remaining = size;
    while (remaining)
    {
        const unsigned int bitOffset = m_writePosition & 7;
        const unsigned int space = 8 - bitOffset;
        const unsigned int chunk = remaining >= space ? space : remaining;
        const unsigned __int8 keepMask = static_cast<unsigned __int8>((255u >> space) | (255u << (bitOffset + chunk)));
        const unsigned int byteIndex = m_writePosition >> 3;
        const unsigned int consumed = size - remaining;
        const unsigned int sourceShift = consumed & 7;
        const unsigned int sourceIndex = consumed >> 3;
        const unsigned int next = lastSourceByte > sourceIndex ? buf[sourceIndex + 1] : 0;
        const unsigned __int8 bits = static_cast<unsigned __int8>((next << (8 - sourceShift)) | (buf[sourceIndex] >> sourceShift));
        m_data.m_data[byteIndex] = static_cast<unsigned __int8>((~keepMask & (bits << bitOffset)) | (keepMask & m_data.m_data[byteIndex]));
        m_writePosition += chunk;
        remaining -= chunk;
        if (m_maxWritePosition < m_writePosition)
            m_maxWritePosition = m_writePosition;
    }
}

// Writes a bool as one bit and returns val.
bool bdBitBuffer::writeBool(bool val)
{
    writeDataType(BD_BB_BOOL_TYPE);
    unsigned char bit = val ? 0xFF : 0;
    writeBits(&bit, 1u);
    return val;
}

// Writes a type tag when values carry type tags.
void bdBitBuffer::writeDataType(enum bdBitBufferDataType type)
{
    if (m_typeChecked)
        writeRangedUInt32(static_cast<unsigned int>(type), 0, 0x1Fu, 0);
}

// Writes buf clamped between start and end in the fewest bits that hold end minus start.
void bdBitBuffer::writeRangedUInt32(unsigned int buf, unsigned int start, unsigned int end, bool typeChecked)
{
    if (typeChecked)
    {
        writeDataType(BD_BB_RANGED_UNSIGNED_INTEGER32_TYPE);
        if (m_typeChecked)
        {
            unsigned char bytes[4];
            writeDataType(BD_BB_UNSIGNED_INTEGER32_TYPE);
            std::memcpy(bytes, &start, sizeof(bytes));
            writeBits(bytes, 32u);
            writeDataType(BD_BB_UNSIGNED_INTEGER32_TYPE);
            std::memcpy(bytes, &end, sizeof(bytes));
            writeBits(bytes, 32u);
        }
    }
    const unsigned int bits = end != start ? bdBitOperations::highBitNumber(end - start) + 1 : 0;
    const unsigned int clamped = buf > end ? end : (buf < start ? start : buf);
    const unsigned int offset = clamped - start;
    unsigned char bytes[4];
    std::memcpy(bytes, &offset, sizeof(bytes));
    writeBits(bytes, bits);
}
