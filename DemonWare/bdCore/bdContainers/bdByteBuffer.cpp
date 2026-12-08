#include "bdByteBuffer.h"
#include <DemonWare/bdCore/bdMemory/bdMemory.h>
#include <cstring>
#include <universal/q_shared.h>
#include <DemonWare/bdPlatform/bdPlatformLog/bdPlatformLog.h>
#include <DemonWare/bdCore/bdUtilities/bdBytePacker.h>

// Creates a buffer with size bytes of storage or a size counting buffer when size is zero.
bdByteBuffer::bdByteBuffer(unsigned int size, bool typeChecked)
{
    m_refCount = 0;
    m_size = size;
    m_data = 0;
    m_typeChecked = typeChecked;
    m_typeCheckedCopy = m_typeChecked;
    m_allocatedData = 0;
    if (size)
    {
        m_data = static_cast<unsigned __int8 *>(bdMemory::allocate(size));
        m_allocatedData = m_data != 0;
        if (!m_data)
            m_size = 0;
    }
    m_writePtr = m_data;
    m_readPtr = m_data;
}

// Releases the storage the buffer allocated.
bdByteBuffer::~bdByteBuffer()
{
    if (m_data && m_allocatedData)
        bdMemory::deallocate(m_data);
    m_data = 0;
    m_readPtr = 0;
    m_writePtr = 0;
}

// Creates a buffer holding a copy of count bytes from src and zero bytes when src is null.
bdByteBuffer::bdByteBuffer(unsigned __int8 *src, unsigned int count, bool typeChecked)
{
    m_refCount = 0;
    m_size = count;
    m_data = 0;
    m_typeChecked = typeChecked;
    m_typeCheckedCopy = m_typeChecked;
    m_allocatedData = 0;
    if (count)
    {
        m_data = static_cast<unsigned __int8 *>(bdMemory::allocate(count));
        if (m_data)
        {
            m_allocatedData = 1;
            if (src)
                memcpy(m_data, src, count);
            else
                memset(m_data, 0, count);
        }
        else
        {
            m_size = 0;
        }
    }
    m_writePtr = m_data;
    m_readPtr = m_data;
}

// Allocates m_size bytes of storage for a buffer that has none.
void bdByteBuffer::allocateBuffer()
{
    if (m_data)
    {
        bdLogMessage(
            BD_LOG_WARNING,
            "warn/",
            "core/bytebuffer",
            "C:\\projects_pc\\cod\\codsrc\\DemonWare\\bdCore\\bdContainers\\bdByteBuffer.cpp",
            "bdByteBuffer::allocateBuffer",
            0x25u,
            "Buffer already allocated.");
        return;
    }
    m_data = static_cast<unsigned __int8 *>(bdMemory::allocate(m_size));
    m_allocatedData = m_data != 0;
    m_writePtr = m_data;
    m_readPtr = m_data;
}

// Returns the number of bytes written.
int bdByteBuffer::getDataSize()
{
    return static_cast<int>(m_writePtr - m_data);
}

// Returns the number of bytes between the read position and the end of the storage.
static unsigned int bdByteBufferReadable(const bdByteBuffer *buffer)
{
    return buffer->m_data ? buffer->m_size - static_cast<unsigned int>(buffer->m_readPtr - buffer->m_data) : 0;
}

// Copies count bytes at the read position into dst and advances past them.
bool bdByteBuffer::read(unsigned __int8 *dst, unsigned int count)
{
    const unsigned int available = bdByteBufferReadable(this);
    if (!m_data || count > available)
    {
        bdLogMessage(
            BD_LOG_WARNING,
            "warn/",
            "core/bytebuffer",
            "C:\\projects_pc\\cod\\codsrc\\DemonWare\\bdCore\\bdContainers\\bdByteBuffer.cpp",
            "bdByteBuffer::read",
            0x170u,
            "Could not read data from buffer. Insufficient data available.\n");
        return false;
    }
    unsigned int end;
    const bool ok = bdBytePacker::removeBuffer(m_readPtr, available, 0, &end, dst, count);
    m_readPtr += count;
    return ok;
}

// Reads a blob into a new bdMemory block and returns the block and its size.
bool bdByteBuffer::readAndAllocateBlob(unsigned __int8 **src, unsigned int *count)
{
    unsigned int size = 0;
    if (!readDataType(BD_BB_BLOB_TYPE) || !readUInt32(&size))
        return false;
    if (size > bdByteBufferReadable(this))
        return false;
    unsigned __int8 *block = static_cast<unsigned __int8 *>(bdMemory::allocate(size));
    if (size && !block)
        return false;
    read(block, size);
    *src = block;
    *count = size;
    return true;
}

// Restores the type check setting saved by readArrayStart.
void bdByteBuffer::readArrayEnd()
{
    m_typeChecked = m_typeCheckedCopy;
}

// Reads an array header of element type type and stores the element count in buf.
bool bdByteBuffer::readArrayStart(char type, unsigned int *buf)
{
    m_typeCheckedCopy = m_typeChecked;
    m_typeChecked = 0;
    unsigned __int8 typeRead = 0;
    if (!readUByte8(&typeRead))
    {
        *buf = 0;
        return false;
    }
    if (static_cast<unsigned __int8>(typeRead - 100) != static_cast<unsigned __int8>(type))
    {
        bdLogMessage(
            BD_LOG_ERROR,
            "err/",
            "err",
            "C:\\projects_pc\\cod\\codsrc\\DemonWare\\bdCore\\bdContainers\\bdByteBuffer.cpp",
            "bdByteBuffer::readArrayStart",
            0x72u,
            "readArrayStart: Expected type %d but read type %d\n",
            static_cast<unsigned __int8>(type),
            typeRead);
        return false;
    }
    unsigned __int8 sizeType = 0;
    unsigned int byteSize = 0;
    return readUByte8(&sizeType) && readUInt32(&byteSize) && readUInt32(buf);
}

// Reads a blob of at most pCount bytes into dst and stores the full blob size in pCount.
// Stores only the size and leaves the payload when dst is null.
bool bdByteBuffer::readBlob(unsigned __int8 *const dst, unsigned int *pCount)
{
    if (!readDataType(BD_BB_BLOB_TYPE))
        return false;
    unsigned int size = 0;
    bool ok = readUInt32(&size);
    if (ok && dst)
    {
        const unsigned int copied = *pCount >= size ? size : *pCount;
        ok = read(dst, copied);
        if (size > *pCount)
        {
            bdLogMessage(
                BD_LOG_WARNING,
                "warn/",
                "core/bytebuffer",
                "C:\\projects_pc\\cod\\codsrc\\DemonWare\\bdCore\\bdContainers\\bdByteBuffer.cpp",
                "bdByteBuffer::readBlob",
                0x238u,
                "Reading BLOB (%u bytes) buffer too small (%u bytes).",
                size,
                *pCount);
            const unsigned int rest = size - copied;
            if (ok && rest <= bdByteBufferReadable(this))
                m_readPtr += rest;
        }
    }
    *pCount = size;
    return ok;
}

// Reads a bool.
bool bdByteBuffer::readBool(bool *buf)
{
    unsigned __int8 value = 0;
    if (!readDataType(BD_BB_BOOL_TYPE) || !read(&value, 1u))
        return false;
    *buf = value != 0;
    return true;
}

// Reads a type tag and fails when it differs from type.
bool bdByteBuffer::readDataType(enum bdBitBufferDataType type)
{
    if (!m_typeChecked)
        return true;
    unsigned __int8 read = 0;
    if (!bdByteBuffer::read(&read, 1u))
        return false;
    if (read == static_cast<unsigned int>(type))
        return true;
    char expected[40];
    char found[40];
    bdBitBuffer::typeToString(type, expected, sizeof(expected));
    bdBitBuffer::typeToString(static_cast<bdBitBufferDataType>(read), found, sizeof(found));
    bdLogMessage(
        BD_LOG_ERROR,
        "err/",
        "core/bytebuffer",
        "C:\\projects_pc\\cod\\codsrc\\DemonWare\\bdCore\\bdContainers\\bdByteBuffer.cpp",
        "bdByteBuffer::readDataType",
        0x2A5u,
        "Expected: %s , read: %s ",
        expected,
        found);
    return false;
}

// Reads a typed value of sizeof Value bytes.
template <typename Value>
static bool bdByteBufferReadValue(bdByteBuffer *buffer, bdBitBufferDataType type, Value *out)
{
    unsigned __int8 bytes[sizeof(Value)];
    if (!buffer->readDataType(type) || !buffer->read(bytes, sizeof(Value)))
        return false;
    memcpy(out, bytes, sizeof(Value));
    return true;
}

// Reads a 32 bit signed integer.
bool bdByteBuffer::readInt32(int *buf)
{
    return bdByteBufferReadValue(this, BD_BB_SIGNED_INTEGER32_TYPE, buf);
}

// Reads a 64 bit signed integer.
bool bdByteBuffer::readInt64(__int64 *buf)
{
    return bdByteBufferReadValue(this, BD_BB_SIGNED_INTEGER64_TYPE, buf);
}

// Reads a null terminated string and copies at most count minus one characters and a terminator into buf.
// Consumes the whole string when it is longer than buf and fails when the data ends before a terminator.
bool bdByteBuffer::readString(char *const buf, unsigned int count)
{
    if (!readDataType(BD_BB_SIGNED_CHAR8_STRING_TYPE))
        return false;
    if (!buf)
        return true;
    const unsigned int available = bdByteBufferReadable(this);
    const unsigned __int8 *terminator =
        available ? static_cast<const unsigned __int8 *>(memchr(m_readPtr, 0, available)) : 0;
    const unsigned int length = terminator ? static_cast<unsigned int>(terminator - m_readPtr) : available;
    if (count)
    {
        const unsigned int copied = length < count ? length : count;
        if (copied)
            memcpy(buf, m_readPtr, copied);
        if (copied < count)
            buf[copied] = 0;
        buf[count - 1] = 0;
    }
    if (!terminator)
    {
        m_readPtr += available;
        read(0, 1u);
        return false;
    }
    m_readPtr += length + 1;
    return true;
}

// Reads an unsigned byte.
bool bdByteBuffer::readUByte8(unsigned __int8 *buf)
{
    return bdByteBufferReadValue(this, BD_BB_UNSIGNED_CHAR8_TYPE, buf);
}

// Reads a 16 bit unsigned integer.
bool bdByteBuffer::readUInt16(unsigned __int16 *buf)
{
    return bdByteBufferReadValue(this, BD_BB_UNSIGNED_INTEGER16_TYPE, buf);
}

// Reads a 32 bit unsigned integer.
bool bdByteBuffer::readUInt32(unsigned int *buf)
{
    return bdByteBufferReadValue(this, BD_BB_UNSIGNED_INTEGER32_TYPE, buf);
}

// Reads a 64 bit unsigned integer.
bool bdByteBuffer::readUInt64(unsigned __int64 *buf)
{
    return bdByteBufferReadValue(this, BD_BB_UNSIGNED_INTEGER64_TYPE, buf);
}

// Appends count bytes from src or adds count to the size of a size counting buffer.
bool bdByteBuffer::write(unsigned __int8 *src, unsigned int count)
{
    if (!m_data)
    {
        if (count > UINT32_MAX - m_size)
            return false;
        m_size += count;
        return true;
    }
    const unsigned int space = m_size - static_cast<unsigned int>(m_writePtr - m_data);
    if (count > space)
        return false;
    if (src && count)
        memmove(m_writePtr, src, count);
    m_writePtr += count;
    return true;
}

// Writes an array header for size elements of stride bytes and turns type tags off until readArrayEnd.
bool bdByteBuffer::writeArrayStart(char val, unsigned int size, unsigned int stride)
{
    m_typeCheckedCopy = m_typeChecked;
    m_typeChecked = 0;
    if (stride && size > UINT32_MAX / stride)
        return false;
    bool ok = writeUByte8(static_cast<unsigned __int8>(val + 100));
    m_typeChecked = 1;
    ok = ok && writeUInt32(stride * size);
    m_typeChecked = 0;
    return ok && writeUInt32(size);
}

// Writes count bytes from src as a blob.
bool bdByteBuffer::writeBlob(unsigned __int8 *src, unsigned int count)
{
    return writeDataType(BD_BB_BLOB_TYPE) && writeUInt32(count) && write(src, count);
}

// Writes a bool.
bool bdByteBuffer::writeBool(unsigned __int8 val)
{
    return writeDataType(BD_BB_BOOL_TYPE) && write(&val, 1u);
}

// Writes a type tag when values carry type tags.
bool bdByteBuffer::writeDataType(enum bdBitBufferDataType type)
{
    if (!m_typeChecked)
        return true;
    unsigned __int8 tag = static_cast<unsigned __int8>(type);
    return write(&tag, 1u);
}

// Writes a typed value of sizeof Value bytes.
template <typename Value>
static bool bdByteBufferWriteValue(bdByteBuffer *buffer, bdBitBufferDataType type, Value value)
{
    unsigned __int8 bytes[sizeof(Value)];
    memcpy(bytes, &value, sizeof(Value));
    return buffer->writeDataType(type) && buffer->write(bytes, sizeof(Value));
}

// Writes a 32 bit signed integer and writes a NaN tag for INT32_MAX.
bool bdByteBuffer::writeInt32(int val)
{
    if (val == 0x7FFFFFFF)
        return writeNAN();
    return bdByteBufferWriteValue(this, BD_BB_SIGNED_INTEGER32_TYPE, val);
}

// Writes a 64 bit signed integer and writes a NaN tag for INT64_MAX.
bool bdByteBuffer::writeInt64(__int64 val)
{
    if (val == 0x7FFFFFFFFFFFFFFFLL)
        return writeNAN();
    return bdByteBufferWriteValue(this, BD_BB_SIGNED_INTEGER64_TYPE, val);
}

// Writes a NaN tag and fails on buffers without type tags.
bool bdByteBuffer::writeNAN()
{
    if (m_typeChecked)
        return writeDataType(BD_BB_NAN_TYPE);
    bdLogMessage(
        BD_LOG_ERROR,
        "err/",
        "core/bytebuffer",
        "C:\\projects_pc\\cod\\codsrc\\DemonWare\\bdCore\\bdContainers\\bdByteBuffer.cpp",
        "bdByteBuffer::writeNAN",
        0xDEu,
        "NaN types cannot be used on not type checked byte buffers");
    return false;
}

// Writes a no type tag and fails on buffers without type tags.
bool bdByteBuffer::writeNoType()
{
    if (m_typeChecked)
        return writeDataType(BD_BB_NO_TYPE);
    bdLogMessage(
        BD_LOG_ERROR,
        "err/",
        "core/bytebuffer",
        "C:\\projects_pc\\cod\\codsrc\\DemonWare\\bdCore\\bdContainers\\bdByteBuffer.cpp",
        "bdByteBuffer::writeNoType",
        0xECu,
        "No type cannot be written to not type checked byte buffers");
    return false;
}

// Writes the string in buf with its terminator and truncates it to cnt minus one characters.
// Writes a NaN tag for a null string and fails for a zero cnt.
bool bdByteBuffer::writeString(char *buf, unsigned int cnt)
{
    if (!buf)
        return writeNAN();
    if (!cnt)
        return false;
    bool ok = writeDataType(BD_BB_SIGNED_CHAR8_STRING_TYPE);
    const char *terminator = static_cast<const char *>(memchr(buf, 0, cnt));
    if (terminator)
        return ok && write(reinterpret_cast<unsigned __int8 *>(buf), static_cast<unsigned int>(terminator - buf) + 1);
    bdLogMessage(
        BD_LOG_WARNING,
        "warn/",
        "core/bytebuffer",
        "C:\\projects_pc\\cod\\codsrc\\DemonWare\\bdCore\\bdContainers\\bdByteBuffer.cpp",
        "bdByteBuffer::writeString",
        0x14Cu,
        "String was not null terminated. Data will be truncated.");
    unsigned __int8 zero = 0;
    return ok && write(reinterpret_cast<unsigned __int8 *>(buf), cnt - 1) && write(&zero, 1u);
}

// Writes an unsigned byte.
bool bdByteBuffer::writeUByte8(unsigned __int8 val)
{
    return bdByteBufferWriteValue(this, BD_BB_UNSIGNED_CHAR8_TYPE, val);
}

// Writes a 16 bit unsigned integer.
bool bdByteBuffer::writeUInt16(unsigned __int16 val)
{
    return bdByteBufferWriteValue(this, BD_BB_UNSIGNED_INTEGER16_TYPE, val);
}

// Writes a 32 bit unsigned integer and writes a NaN tag for UINT32_MAX.
bool bdByteBuffer::writeUInt32(unsigned int val)
{
    if (val == 0xFFFFFFFFu)
        return writeNAN();
    return bdByteBufferWriteValue(this, BD_BB_UNSIGNED_INTEGER32_TYPE, val);
}

// Writes a 64 bit unsigned integer and writes a NaN tag for UINT64_MAX.
bool bdByteBuffer::writeUInt64(unsigned __int64 val)
{
    if (val == 0xFFFFFFFFFFFFFFFFull)
        return writeNAN();
    return bdByteBufferWriteValue(this, BD_BB_UNSIGNED_INTEGER64_TYPE, val);
}
