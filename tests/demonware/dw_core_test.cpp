// Edge case tests for the DemonWare core containers, byte packer, memory hooks and references.
#include <DemonWare/bdCore/bdContainers/bdArray.h>
#include <DemonWare/bdCore/bdContainers/bdBitBuffer.h>
#include <DemonWare/bdCore/bdContainers/bdByteBuffer.h>
#include <DemonWare/bdCore/bdContainers/bdFastArray.h>
#include <DemonWare/bdCore/bdContainers/bdQueue.h>
#include <DemonWare/bdCore/bdMemory/bdMemory.h>
#include <DemonWare/bdCore/bdReference/bdReferencable.h>
#include <DemonWare/bdCore/bdUtilities/bdBitOperations.h>
#include <DemonWare/bdCore/bdUtilities/bdBytePacker.h>

#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>

// Number of failed checks.
static int g_failures;
// Number of checks run.
static int g_checks;

#define CHECK(cond)                                                                                  \
    do                                                                                               \
    {                                                                                                \
        ++g_checks;                                                                                  \
        if (!(cond))                                                                                 \
        {                                                                                            \
            ++g_failures;                                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                     \
        }                                                                                            \
    } while (0)

// Blocks handed out by the test allocator and not yet released.
static std::set<void *> g_liveBlocks;
// Number of releases of blocks the test allocator does not own.
static int g_badFrees;
// Number of allocations left before the test allocator fails, or negative for no limit.
static int g_allocationsUntilFailure = -1;

// Returns a heap block or null when the failure countdown reaches zero.
static void *__cdecl TestAllocate(unsigned int size)
{
    if (g_allocationsUntilFailure == 0)
        return nullptr;
    if (g_allocationsUntilFailure > 0)
        --g_allocationsUntilFailure;
    void *block = std::malloc(size ? size : 1);
    g_liveBlocks.insert(block);
    return block;
}

// Releases a block and counts releases of unknown blocks.
static void __cdecl TestDeallocate(void *block)
{
    if (!g_liveBlocks.erase(block))
    {
        ++g_badFrees;
        return;
    }
    std::free(block);
}

// Installs the test allocator.
static void InstallAllocator()
{
    bdMemory::setAllocateFunc(TestAllocate);
    bdMemory::setDeallocateFunc(TestDeallocate);
    g_allocationsUntilFailure = -1;
}

// Checks bdBitOperations at its boundaries.
static void TestBitOperations()
{
    CHECK(bdBitOperations::highBitNumber(0) == 0);
    CHECK(bdBitOperations::highBitNumber(1) == 0);
    CHECK(bdBitOperations::highBitNumber(2) == 1);
    CHECK(bdBitOperations::highBitNumber(0x80000000u) == 31);
    CHECK(bdBitOperations::highBitNumber(0xFFFFFFFFu) == 31);
    for (unsigned int bit = 0; bit < 32; ++bit)
        CHECK(bdBitOperations::highBitNumber(1u << bit) == static_cast<int>(bit));
    CHECK(bdBitOperations::nextPowerOf2(0) == 0);
    CHECK(bdBitOperations::nextPowerOf2(1) == 1);
    CHECK(bdBitOperations::nextPowerOf2(3) == 4);
    CHECK(bdBitOperations::nextPowerOf2(0x40000000u) == 0x40000000u);
    CHECK(bdBitOperations::nextPowerOf2(0x40000001u) == 0x80000000u);
}

// Checks bdBytePacker bounds, overflow, null buffers and the 16 bit encoding.
static void TestBytePacker()
{
    unsigned char dst[8] = {};
    unsigned char src[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    unsigned int end = 0;
    CHECK(bdBytePacker::appendBuffer(dst, 8, 0, &end, src, 8) && end == 8 && std::memcmp(dst, src, 8) == 0);
    CHECK(bdBytePacker::appendBuffer(dst, 8, 8, &end, src, 0) && end == 8);
    CHECK(!bdBytePacker::appendBuffer(dst, 8, 9, &end, src, 0));
    CHECK(!bdBytePacker::appendBuffer(dst, 8, 4, &end, src, 5));
    CHECK(!bdBytePacker::appendBuffer(dst, 8, 4, &end, src, 0xFFFFFFFFu));
    CHECK(!bdBytePacker::appendBuffer(dst, 8, 0xFFFFFFF0u, &end, src, 0x20u));
    CHECK(bdBytePacker::appendBuffer(nullptr, 0, 3, &end, src, 4) && end == 7);
    CHECK(bdBytePacker::appendBuffer(dst, 8, 3, &end, nullptr, 4) && end == 7);

    unsigned char out[8] = {};
    CHECK(bdBytePacker::removeBuffer(src, 8, 2, &end, out, 6) && end == 8 && out[0] == 3 && out[5] == 8);
    CHECK(!bdBytePacker::removeBuffer(src, 8, 3, &end, out, 6));
    CHECK(!bdBytePacker::removeBuffer(src, 8, 9, &end, out, 0));
    CHECK(!bdBytePacker::removeBuffer(src, 8, 0xFFFFFFFFu, &end, out, 2));
    CHECK(bdBytePacker::removeBuffer(src, 8, 8, &end, out, 0) && end == 8);

    const unsigned short values[] = { 0, 1, 0x7F, 0x80, 0x1234, 0x7FFF };
    for (unsigned short value : values)
    {
        unsigned char encoded[2] = {};
        unsigned int written = 0;
        unsigned int read = 0;
        unsigned short decoded = 0xAAAA;
        CHECK(bdBytePacker::appendEncodedUInt16(encoded, 2, 0, &written, value));
        CHECK(written == (value <= 0x7F ? 1u : 2u));
        CHECK(bdBytePacker::removeEncodedUInt16(encoded, 2, 0, &read, &decoded) && decoded == value && read == written);
    }
    unsigned char encoded[2] = {};
    unsigned int written = 0;
    CHECK(!bdBytePacker::appendEncodedUInt16(encoded, 1, 0, &written, 0x100));
    unsigned short decoded = 0;
    unsigned char truncated[1] = { 0x81 };
    CHECK(!bdBytePacker::removeEncodedUInt16(truncated, 1, 0, &written, &decoded));

    CHECK(bdBytePacker::rewindBytes(src, 8, 5, &end, 5) && end == 0);
    CHECK(!bdBytePacker::rewindBytes(src, 8, 4, &end, 5));
    CHECK(!bdBytePacker::rewindBytes(nullptr, 8, 5, &end, 1));
    CHECK(bdBytePacker::skipBytes(src, 8, 3, &end, 5) && end == 8);
    CHECK(!bdBytePacker::skipBytes(src, 8, 3, &end, 6));
    CHECK(!bdBytePacker::skipBytes(src, 8, 0xFFFFFFFFu, &end, 2));
    CHECK(!bdBytePacker::skipBytes(nullptr, 8, 0, &end, 0));
}

// Checks bdMemory with and without installed functions.
static void TestMemory()
{
    bdMemory::setAllocateFunc(nullptr);
    bdMemory::setDeallocateFunc(nullptr);
    CHECK(bdMemory::allocate(16) == nullptr);
    bdMemory::deallocate(nullptr);
    InstallAllocator();
    void *block = bdMemory::allocate(0);
    CHECK(block != nullptr);
    bdMemory::deallocate(block);
    bdMemory::deallocate(nullptr);
    CHECK(g_liveBlocks.empty() && g_badFrees == 0);
}

// Checks bdFastArray growth, limits and allocation failure.
static void TestFastArray()
{
    {
        bdFastArray<unsigned char> array;
        CHECK(array.setGrow(0, 7) == 7 && array.m_size == 1 && array.m_data[0] == 7);
        CHECK(array.setGrow(9, 3) == 3 && array.m_size == 10 && array.m_capacity >= 10);
        CHECK(array.setGrow(4, 1) == 1 && array.m_size == 10 && array[4] == 1);
        const unsigned int capacity = array.m_capacity;
        CHECK(array.setGrow(UINT32_MAX, 5) == 5 && array.m_size == 10 && array.m_capacity == capacity);
        g_allocationsUntilFailure = 0;
        CHECK(array.setGrow(1000, 9) == 9 && array.m_size == 10 && array[9] == 3);
        g_allocationsUntilFailure = -1;
        array.clear();
        CHECK(array.m_size == 0 && array.m_capacity == capacity);
    }
    {
        bdFastArray<unsigned int> array;
        const unsigned int values[3] = { 1, 2, 3 };
        CHECK(array.pushBack(values, 3) == &array && array.m_size == 3 && array[2] == 3);
        CHECK(array.pushBack(nullptr, 2)->m_size == 3);
        CHECK(array.pushBack(values, 0)->m_size == 3);
        CHECK(array.pushBack(values, UINT32_MAX)->m_size == 3);
        g_allocationsUntilFailure = 0;
        for (int i = 0; i < 8; ++i)
            array.pushBack(values, 3);
        g_allocationsUntilFailure = -1;
        CHECK(array[0] == 1 && array[array.m_size - 1] == 3);
        const unsigned int before = array.m_capacity;
        CHECK(array.increaseCapacity(UINT32_MAX) == before);
        CHECK(array.increaseCapacity(1) >= before * 2);
    }
    {
        bdFastArray<unsigned char> array;
        CHECK(array.increaseCapacity(0) == 0 && array.m_data == nullptr);
    }
    CHECK(g_liveBlocks.empty() && g_badFrees == 0);
}

// Checks bdBitBuffer writes and reads at every bit alignment, its limits and type tags.
static void TestBitBuffer()
{
    for (unsigned int size : { 0u, 1u, 7u, 8u, 9u, 64u })
    {
        bdBitBuffer buffer(size, false);
        CHECK(buffer.m_writePosition == 1 && buffer.m_readPosition == 1 && !buffer.getTypeCheck());
    }
    {
        bdBitBuffer typed(8, true);
        CHECK(typed.getTypeCheck() && (typed.m_data.m_data[0] & 1) == 1);
        bdBitBuffer untyped(8, false);
        CHECK((untyped.m_data.m_data[0] & 1) == 0);
    }
    for (unsigned int lead = 0; lead < 16; ++lead)
    {
        bdBitBuffer buffer(0, false);
        unsigned char ones = 0xFF;
        for (unsigned int i = 0; i < lead; ++i)
            buffer.writeBits(&ones, 1);
        const unsigned int values[] = { 0u, 1u, 0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFFu, 0xDEADBEEFu };
        for (unsigned int value : values)
        {
            unsigned char bytes[4];
            std::memcpy(bytes, &value, 4);
            buffer.writeBits(bytes, 32);
        }
        char skip[2] = {};
        CHECK(buffer.readBits(skip, lead));
        for (unsigned int value : values)
        {
            char bytes[4] = {};
            CHECK(buffer.readBits(bytes, 32));
            unsigned int read;
            std::memcpy(&read, bytes, 4);
            CHECK(read == value);
        }
        char extra = 0;
        CHECK(!buffer.readBits(&extra, 1) && buffer.m_failedRead);
    }
    {
        bdBitBuffer buffer(0, false);
        const unsigned int before = buffer.m_data.m_size;
        buffer.writeBits(nullptr, 0);
        unsigned char byte = 0;
        buffer.writeBits(&byte, 0);
        CHECK(buffer.m_data.m_size == before && buffer.m_writePosition == 1);
        buffer.writeRangedUInt32(5, 5, 5, false);
        CHECK(buffer.m_data.m_size == before && buffer.m_writePosition == 1);
        char none = 0;
        CHECK(buffer.readBits(nullptr, 0) && buffer.readBits(&none, 0));
        CHECK(!buffer.readBits(nullptr, 1));
        unsigned int value = 0;
        CHECK(buffer.readRangedUInt32(&value, 5, 5, false) && value == 5);
    }
    for (bool typed : { false, true })
    {
        bdBitBuffer buffer(0, typed);
        buffer.writeRangedUInt32(3, 10, 20, true);
        buffer.writeRangedUInt32(25, 10, 20, true);
        buffer.writeRangedUInt32(15, 10, 20, true);
        buffer.writeRangedUInt32(0xFFFFFFFFu, 0, 0xFFFFFFFFu, true);
        buffer.writeRangedUInt32(0, 0, 0xFFFFFFFFu, true);
        buffer.writeBool(true);
        buffer.writeBool(false);
        unsigned int value = 0;
        CHECK(buffer.readRangedUInt32(&value, 10, 20, true) && value == 10);
        CHECK(buffer.readRangedUInt32(&value, 10, 20, true) && value == 20);
        CHECK(buffer.readRangedUInt32(&value, 10, 20, true) && value == 15);
        CHECK(buffer.readRangedUInt32(&value, 0, 0xFFFFFFFFu, true) && value == 0xFFFFFFFFu);
        CHECK(buffer.readRangedUInt32(&value, 0, 0xFFFFFFFFu, true) && value == 0);
        CHECK(buffer.readDataType(BD_BB_BOOL_TYPE));
        char bit = 0;
        CHECK(buffer.readBits(&bit, 1) && bit == 1);
        CHECK(buffer.readDataType(BD_BB_BOOL_TYPE));
        CHECK(buffer.readBits(&bit, 1) && bit == 0);
    }
    {
        bdBitBuffer buffer(0, true);
        buffer.writeDataType(BD_BB_UNSIGNED_INTEGER32_TYPE);
        unsigned int value = 7;
        unsigned char bytes[4];
        std::memcpy(bytes, &value, 4);
        buffer.writeBits(bytes, 32);
        int wrong = 0;
        CHECK(!buffer.readInt32(&wrong));
    }
    {
        bdBitBuffer buffer(0, true);
        for (int value : { INT_MIN, -1, 0, 1, INT_MAX })
        {
            buffer.writeDataType(BD_BB_SIGNED_INTEGER32_TYPE);
            unsigned char bytes[4];
            std::memcpy(bytes, &value, 4);
            buffer.writeBits(bytes, 32);
        }
        for (int value : { INT_MIN, -1, 0, 1, INT_MAX })
        {
            int read = 0;
            CHECK(buffer.readInt32(&read) && read == value);
        }
        int read = 0;
        CHECK(!buffer.readInt32(&read));
    }
    {
        bdBitBuffer buffer(0, true);
        buffer.writeDataType(BD_BB_UNSIGNED_CHAR8_TYPE);
        unsigned char byte = 0xA5;
        buffer.writeBits(&byte, 8);
        char read = 0;
        CHECK(buffer.readUByte8(&read) && static_cast<unsigned char>(read) == 0xA5);
    }
    {
        char name[40];
        bdBitBuffer::typeToString(BD_BB_BLOB_TYPE, name, sizeof(name));
        CHECK(std::strcmp(name, "Blob") == 0);
        bdBitBuffer::typeToString(static_cast<bdBitBufferDataType>(-5), name, sizeof(name));
        CHECK(std::strcmp(name, "NoType") == 0);
        bdBitBuffer::typeToString(BD_BB_MAX_TYPE, name, sizeof(name));
        CHECK(std::strcmp(name, "Unknown Type") == 0);
        bdBitBuffer::typeToString(BD_BB_FULL_TYPE, name, sizeof(name));
        CHECK(std::strcmp(name, "FullType") == 0);
        char tiny[3] = { 'x', 'x', 'x' };
        bdBitBuffer::typeToString(BD_BB_BLOB_TYPE, tiny, sizeof(tiny));
        CHECK(tiny[2] == 0 && std::strcmp(tiny, "Bl") == 0);
        char untouched = 'x';
        bdBitBuffer::typeToString(BD_BB_BLOB_TYPE, &untouched, 0);
        CHECK(untouched == 'x');
        bdBitBuffer::typeToString(BD_BB_BLOB_TYPE, nullptr, 8);
    }
    {
        g_allocationsUntilFailure = 0;
        bdBitBuffer buffer(64, false);
        unsigned char byte = 0xFF;
        buffer.writeBits(&byte, 8);
        g_allocationsUntilFailure = -1;
        CHECK(buffer.m_data.m_capacity == 0 && buffer.m_data.m_data == nullptr);
        char read = 0;
        CHECK(!buffer.readBits(&read, 8));
    }
    {
        bdBitBuffer buffer(0, false);
        unsigned char bytes[64];
        for (int i = 0; i < 64; ++i)
            bytes[i] = static_cast<unsigned char>(i * 37);
        for (int round = 0; round < 50; ++round)
            buffer.writeBits(bytes, 3 + round * 7 % 500);
        CHECK(buffer.m_maxWritePosition == buffer.m_writePosition);
        CHECK(buffer.m_data.m_size == (buffer.m_writePosition + 7) / 8);
    }
    CHECK(g_liveBlocks.empty() && g_badFrees == 0);
}

// Checks typed and untyped round trips of every bdByteBuffer value type.
static void TestByteBufferRoundTrip(bool typed)
{
    bdByteBuffer buffer(512, typed);
    char text[] = "zombies";
    unsigned char blob[5] = { 9, 8, 7, 6, 5 };
    CHECK(buffer.writeBool(1));
    CHECK(buffer.writeBool(0));
    CHECK(buffer.writeUByte8(0) && buffer.writeUByte8(255));
    CHECK(buffer.writeUInt16(0) && buffer.writeUInt16(0xFFFF));
    CHECK(buffer.writeInt32(INT_MIN) && buffer.writeInt32(-1));
    CHECK(buffer.writeUInt32(0) && buffer.writeUInt32(0xFFFFFFFEu));
    CHECK(buffer.writeInt64(INT64_MIN) && buffer.writeInt64(INT64_MAX - 1));
    CHECK(buffer.writeUInt64(0) && buffer.writeUInt64(UINT64_MAX - 1));
    CHECK(buffer.writeString(text, sizeof(text)));
    CHECK(buffer.writeBlob(blob, sizeof(blob)));
    CHECK(buffer.writeBlob(blob, 0));
    bool b = false;
    unsigned char u8 = 1;
    unsigned short u16 = 1;
    int i32 = 0;
    unsigned int u32 = 1;
    long long i64 = 0;
    unsigned long long u64 = 1;
    CHECK(buffer.readBool(&b) && b);
    CHECK(buffer.readBool(&b) && !b);
    CHECK(buffer.readUByte8(&u8) && u8 == 0);
    CHECK(buffer.readUByte8(&u8) && u8 == 255);
    CHECK(buffer.readUInt16(&u16) && u16 == 0);
    CHECK(buffer.readUInt16(&u16) && u16 == 0xFFFF);
    CHECK(buffer.readInt32(&i32) && i32 == INT_MIN);
    CHECK(buffer.readInt32(&i32) && i32 == -1);
    CHECK(buffer.readUInt32(&u32) && u32 == 0);
    CHECK(buffer.readUInt32(&u32) && u32 == 0xFFFFFFFEu);
    CHECK(buffer.readInt64(&i64) && i64 == INT64_MIN);
    CHECK(buffer.readInt64(&i64) && i64 == INT64_MAX - 1);
    CHECK(buffer.readUInt64(&u64) && u64 == 0);
    CHECK(buffer.readUInt64(&u64) && u64 == UINT64_MAX - 1);
    char read[16] = {};
    CHECK(buffer.readString(read, sizeof(read)) && std::strcmp(read, "zombies") == 0);
    unsigned char out[8] = {};
    unsigned int count = sizeof(out);
    CHECK(buffer.readBlob(out, &count) && count == 5 && std::memcmp(out, blob, 5) == 0);
    count = sizeof(out);
    CHECK(buffer.readBlob(out, &count) && count == 0);
    CHECK(buffer.getDataSize() == static_cast<int>(buffer.m_readPtr - buffer.m_data));
}

// Checks bdByteBuffer limits, failures and malformed input.
static void TestByteBuffer()
{
    TestByteBufferRoundTrip(true);
    TestByteBufferRoundTrip(false);
    {
        bdByteBuffer counter(0u, true);
        CHECK(counter.m_data == nullptr && counter.getDataSize() == 0);
        CHECK(counter.writeUInt32(5) && counter.m_size == 5);
        CHECK(counter.write(nullptr, 3) && counter.m_size == 8);
        CHECK(!counter.write(nullptr, UINT32_MAX));
        unsigned int value = 0;
        CHECK(!counter.readUInt32(&value));
        counter.allocateBuffer();
        CHECK(counter.m_data != nullptr && counter.m_allocatedData);
        counter.allocateBuffer();
        CHECK(counter.writeUInt32(9) && counter.readUInt32(&value) && value == 9);
    }
    {
        bdByteBuffer zeros(nullptr, 4, false);
        unsigned int value = 1;
        CHECK(zeros.m_size == 4 && zeros.readUInt32(&value) && value == 0);
        bdByteBuffer empty(nullptr, 0, false);
        CHECK(empty.m_size == 0 && empty.m_data == nullptr);
        unsigned char src[4] = { 1, 0, 0, 0 };
        bdByteBuffer copied(src, 4, false);
        CHECK(copied.readUInt32(&value) && value == 1);
        CHECK(!copied.readUInt32(&value));
        CHECK(!copied.read(src, 1));
    }
    {
        g_allocationsUntilFailure = 0;
        bdByteBuffer failed(64u, true);
        unsigned char src[4] = {};
        bdByteBuffer failedCopy(src, 4, true);
        g_allocationsUntilFailure = -1;
        CHECK(failed.m_data == nullptr && failed.m_size == 0);
        CHECK(failedCopy.m_data == nullptr && failedCopy.m_size == 0);
        int value = 0;
        CHECK(!failed.readInt32(&value) && !failedCopy.readInt32(&value));
    }
    {
        bdByteBuffer buffer(64u, true);
        CHECK(buffer.writeInt32(INT_MAX) && buffer.writeUInt32(0xFFFFFFFFu));
        CHECK(buffer.writeInt64(INT64_MAX) && buffer.writeUInt64(UINT64_MAX));
        CHECK(buffer.writeString(nullptr, 4) && buffer.writeNoType());
        for (int i = 0; i < 5; ++i)
            CHECK(buffer.readDataType(BD_BB_NAN_TYPE));
        CHECK(buffer.readDataType(BD_BB_NO_TYPE));
        bdByteBuffer untyped(64u, false);
        CHECK(!untyped.writeNAN() && !untyped.writeNoType() && !untyped.writeInt32(INT_MAX));
        char text[] = "abc";
        CHECK(!untyped.writeString(text, 0));
    }
    {
        bdByteBuffer buffer(64u, true);
        char unterminated[4] = { 'a', 'b', 'c', 'd' };
        CHECK(buffer.writeString(unterminated, 4));
        char empty[1] = { 0 };
        CHECK(buffer.writeString(empty, 1));
        char longText[] = "longer than the buffer";
        CHECK(buffer.writeString(longText, sizeof(longText)));
        CHECK(buffer.writeUByte8(42));
        char read[8];
        CHECK(buffer.readString(read, sizeof(read)) && std::strcmp(read, "abc") == 0);
        CHECK(buffer.readString(read, sizeof(read)) && read[0] == 0);
        CHECK(buffer.readString(read, 5) && std::strcmp(read, "long") == 0);
        unsigned char next = 0;
        CHECK(buffer.readUByte8(&next) && next == 42);
    }
    {
        bdByteBuffer buffer(16u, false);
        char text[] = "abc";
        CHECK(buffer.writeString(text, sizeof(text)));
        char read[4] = { 'x', 'x', 'x', 'x' };
        CHECK(buffer.readString(read, 0) && read[0] == 'x');
        unsigned char raw[3] = { 'x', 'y', 'z' };
        bdByteBuffer noTerminator(raw, 3, false);
        char out[8] = {};
        CHECK(!noTerminator.readString(out, sizeof(out)) && std::strcmp(out, "xyz") == 0);
        bdByteBuffer nullTarget(raw, 3, false);
        CHECK(nullTarget.readString(nullptr, 8));
    }
    {
        bdByteBuffer buffer(64u, true);
        unsigned char blob[10] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 };
        CHECK(buffer.writeBlob(blob, 10) && buffer.writeUByte8(77));
        unsigned char small[4] = {};
        unsigned int count = 4;
        CHECK(buffer.readBlob(small, &count) && count == 10 && small[3] == 4);
        unsigned char next = 0;
        CHECK(buffer.readUByte8(&next) && next == 77);
    }
    {
        bdByteBuffer buffer(64u, true);
        unsigned char blob[3] = { 1, 2, 3 };
        CHECK(buffer.writeBlob(blob, 3));
        unsigned int count = 99;
        CHECK(buffer.readBlob(nullptr, &count) && count == 3);
    }
    {
        bdByteBuffer buffer(64u, true);
        unsigned char blob[6] = { 1, 2, 3, 4, 5, 6 };
        CHECK(buffer.writeBlob(blob, 6));
        unsigned char *copy = nullptr;
        unsigned int count = 0;
        CHECK(buffer.readAndAllocateBlob(&copy, &count) && count == 6 && std::memcmp(copy, blob, 6) == 0);
        bdMemory::deallocate(copy);
        bdByteBuffer liar(64u, true);
        CHECK(liar.writeDataType(BD_BB_BLOB_TYPE) && liar.writeUInt32(0x7FFFFFF0u));
        const size_t before = g_liveBlocks.size();
        copy = nullptr;
        CHECK(!liar.readAndAllocateBlob(&copy, &count) && copy == nullptr && g_liveBlocks.size() == before);
        bdByteBuffer empty(64u, true);
        CHECK(empty.writeBlob(blob, 0));
        CHECK(empty.readAndAllocateBlob(&copy, &count) && count == 0);
        bdMemory::deallocate(copy);
    }
    {
        bdByteBuffer buffer(64u, true);
        CHECK(buffer.writeArrayStart(5, 3, 4));
        unsigned int elements = 0;
        CHECK(buffer.readArrayStart(5, &elements) && elements == 3);
        buffer.readArrayEnd();
        CHECK(!buffer.m_typeChecked);
        bdByteBuffer wrong(64u, true);
        CHECK(wrong.writeArrayStart(5, 3, 4));
        CHECK(!wrong.readArrayStart(6, &elements));
        wrong.readArrayEnd();
        bdByteBuffer overflow(64u, true);
        CHECK(!overflow.writeArrayStart(1, 0x10000, 0x10000) && overflow.getDataSize() == 0);
        bdByteBuffer emptyArray(nullptr, 0, true);
        elements = 99;
        CHECK(!emptyArray.readArrayStart(1, &elements) && elements == 0);
    }
    {
        bdByteBuffer buffer(8u, true);
        CHECK(buffer.writeUInt32(1) && !buffer.writeUInt32(2) && buffer.getDataSize() == 6);
        unsigned long long wide = 0;
        CHECK(!buffer.readUInt64(&wide));
        unsigned short narrow = 0;
        CHECK(!buffer.readUInt16(&narrow));
        unsigned char tail[8];
        CHECK(!buffer.read(tail, 9));
        CHECK(buffer.read(tail, 0));
    }
    CHECK(g_liveBlocks.empty() && g_badFrees == 0);
}

// Object that counts its destructions.
struct CountedObject : bdReferencable
{
    // Number of destructor calls across all objects.
    static int destroyed;

    // Counts the destruction.
    ~CountedObject() override
    {
        ++destroyed;
    }
};
int CountedObject::destroyed;

// Checks bdReference counting, self assignment and replacement.
static void TestReference()
{
    alignas(CountedObject) unsigned char storageA[sizeof(CountedObject)];
    alignas(CountedObject) unsigned char storageB[sizeof(CountedObject)];
    CountedObject *a = new (storageA) CountedObject();
    CountedObject *b = new (storageB) CountedObject();
    a->m_refCount = 0;
    b->m_refCount = 0;
    CountedObject::destroyed = 0;
    bdReference<CountedObject> first{ nullptr };
    bdReference<CountedObject> second{ nullptr };
    first = a;
    CHECK(a->m_refCount == 1);
    first = a;
    CHECK(a->m_refCount == 1);
    second = first;
    CHECK(a->m_refCount == 2);
    second = second;
    CHECK(a->m_refCount == 2 && CountedObject::destroyed == 0);
    first = b;
    CHECK(a->m_refCount == 1 && b->m_refCount == 1);
    second = first;
    CHECK(CountedObject::destroyed == 1 && b->m_refCount == 2);
    first = static_cast<CountedObject *>(nullptr);
    second = static_cast<CountedObject *>(nullptr);
    CHECK(CountedObject::destroyed == 2 && first.m_ptr == nullptr && second.m_ptr == nullptr);
}

// Value that counts its live instances.
struct Tracked
{
    // Number of constructed and not yet destroyed instances.
    static int live;
    // Stored value.
    int value;

    // Creates an instance holding v.
    Tracked(int v) : value(v)
    {
        ++live;
    }
    // Creates a copy of other.
    Tracked(const Tracked &other) : value(other.value)
    {
        ++live;
    }
    // Creates an instance from other and marks other as moved.
    Tracked(Tracked &&other) : value(other.value)
    {
        other.value = -1;
        ++live;
    }
    // Copies the value of other.
    Tracked &operator=(const Tracked &other) = default;
    // Counts the destruction.
    ~Tracked()
    {
        --live;
    }
};
int Tracked::live;

// Element whose byte size makes large capacities overflow.
struct HugeElement
{
    // Payload bytes.
    unsigned char bytes[1u << 20];
};

// Returns whether array holds the values first up to first plus count minus one.
static bool ArrayHolds(const bdArray<Tracked> &array, int first, unsigned int count)
{
    if (array.m_size != count)
        return false;
    for (unsigned int i = 0; i < count; ++i)
        if (array.m_data[i].value != first + static_cast<int>(i))
            return false;
    return true;
}

// Checks bdArray growth, shrinking, copying, aliasing and allocation failure.
static void TestArray()
{
    Tracked::live = 0;
    {
        bdArray<Tracked> array;
        CHECK(array.m_data == nullptr && array.m_capacity == 0 && array.m_size == 0);
        CHECK(array.clear() == reinterpret_cast<std::intptr_t>(&array) && array.m_data == nullptr);
        CHECK(array.pushBack(nullptr) == 0 && array.m_capacity == 0);
        array.increaseCapacity(0);
        CHECK(array.m_capacity == 0 && array.m_data == nullptr);
        array.decreaseCapacity(0);
        CHECK(array.m_capacity == 0);
        unsigned int expected[] = { 1, 2, 4, 4, 8, 8, 8, 8, 16 };
        for (int i = 0; i < 9; ++i)
        {
            Tracked value(i);
            CHECK(array.pushBack(&value) == i + 1);
            CHECK(array.m_capacity == expected[i]);
        }
        CHECK(ArrayHolds(array, 0, 9) && Tracked::live == 9);
        CHECK(array.pushBack(&array.m_data[3]) == 10 && array.m_data[9].value == 3);
        array.clear();
        CHECK(Tracked::live == 0 && array.m_capacity == 0);
        Tracked first(7);
        array.pushBack(&first);
        CHECK(array.m_capacity == 1);
        CHECK(array.pushBack(&array.m_data[0]) == 2 && array.m_data[1].value == 7 && array.m_data[0].value == 7);
        array.clear();
    }
    CHECK(Tracked::live == 0);
    {
        bdArray<Tracked> array;
        array.increaseCapacity(16);
        CHECK(array.m_capacity == 16 && array.m_size == 0);
        array.increaseCapacity(3);
        CHECK(array.m_capacity == 32);
        array.increaseCapacity(0xFFFFFFFFu);
        CHECK(array.m_capacity == 32);
        Tracked one(1);
        array.pushBack(&one);
        array.decreaseCapacity(0);
        CHECK(array.m_capacity == 16 && ArrayHolds(array, 1, 1));
        array.decreaseCapacity(0);
        array.decreaseCapacity(0);
        CHECK(array.m_capacity == 4 && ArrayHolds(array, 1, 1));
        array.decreaseCapacity(0);
        CHECK(array.m_capacity == 4);
        array.increaseCapacity(12);
        array.decreaseCapacity(1000);
        CHECK(array.m_capacity == 1 && ArrayHolds(array, 1, 1));
        array.clear();
        array.increaseCapacity(1);
        array.decreaseCapacity(0);
        CHECK(array.m_capacity == 1);
        array.increaseCapacity(1);
        array.decreaseCapacity(5);
        CHECK(array.m_capacity == 0 && array.m_data == nullptr);
    }
    {
        bdArray<Tracked> array;
        for (int i = 0; i < 4; ++i)
        {
            Tracked value(i);
            array.pushBack(&value);
        }
        g_allocationsUntilFailure = 0;
        Tracked extra(99);
        CHECK(array.pushBack(&extra) == 4 && ArrayHolds(array, 0, 4) && array.m_capacity == 4);
        array.increaseCapacity(4);
        CHECK(array.m_capacity == 4 && ArrayHolds(array, 0, 4));
        array.increaseCapacity(60);
        g_allocationsUntilFailure = -1;
        array.increaseCapacity(60);
        g_allocationsUntilFailure = 0;
        array.decreaseCapacity(0);
        CHECK(array.m_capacity == 64 && ArrayHolds(array, 0, 4));
        bdArray<Tracked> copy(array);
        CHECK(copy.m_data == nullptr && copy.m_size == 0 && copy.m_capacity == 0);
        bdArray<Tracked> target;
        CHECK(target.operator=(array) == 0 && target.m_data == nullptr);
        g_allocationsUntilFailure = -1;
        CHECK(Tracked::live == 5);
    }
    CHECK(Tracked::live == 0);
    {
        bdArray<Tracked> source;
        for (int i = 0; i < 6; ++i)
        {
            Tracked value(10 + i);
            source.pushBack(&value);
        }
        bdArray<Tracked> copy(source);
        CHECK(ArrayHolds(copy, 10, 6) && copy.m_capacity == source.m_capacity && copy.m_data != source.m_data);
        CHECK(copy.operator=(copy) == 6 && ArrayHolds(copy, 10, 6));
        bdArray<Tracked> small;
        Tracked zero(0);
        small.pushBack(&zero);
        CHECK(small.operator=(source) == 6 && ArrayHolds(small, 10, 6) && small.m_capacity == 8);
        bdArray<Tracked> roomy;
        roomy.increaseCapacity(8);
        for (int i = 0; i < 2; ++i)
        {
            Tracked value(50 + i);
            roomy.pushBack(&value);
        }
        CHECK(roomy.operator=(source) == 6 && ArrayHolds(roomy, 10, 6) && roomy.m_capacity == 8);
        bdArray<Tracked> tail;
        tail.increaseCapacity(1);
        Tracked last(15);
        tail.pushBack(&last);
        CHECK(roomy.operator=(tail) == 1 && ArrayHolds(roomy, 15, 1) && roomy.m_capacity == 4);
        bdArray<Tracked> empty;
        CHECK(roomy.operator=(empty) == 0 && roomy.m_size == 0 && roomy.m_capacity == 2);
        bdArray<Tracked> fromEmpty(empty);
        CHECK(fromEmpty.m_data == nullptr && fromEmpty.m_capacity == 0);
        CHECK(bdArray<Tracked>::uninitializedCopy(empty) == nullptr);
        CHECK(Tracked::live == 6 + 6 + 6 + 1 + 1 + 1);
    }
    CHECK(Tracked::live == 0);
    {
        bdArray<HugeElement> huge;
        huge.increaseCapacity(5000);
        CHECK(huge.m_capacity == 0 && huge.m_data == nullptr);
        bdArray<HugeElement> fake;
        fake.m_capacity = 5000;
        CHECK(bdArray<HugeElement>::uninitializedCopy(fake) == nullptr);
        fake.m_capacity = 0;
        bdArray<int> ints;
        for (int i = 0; i < 100; ++i)
            ints.pushBack(&i);
        CHECK(ints.m_size == 100 && ints.m_capacity == 128 && ints.m_data[99] == 99);
        int minimum = INT_MIN;
        ints.pushBack(&minimum);
        CHECK(ints.m_data[100] == INT_MIN);
    }
    CHECK(g_liveBlocks.empty());
}

// Returns whether list holds exactly the objects in order from head to tail with consistent back links.
static bool ListHolds(const bdLinkedList<CountedObject> &list, std::initializer_list<CountedObject *> objects)
{
    if (list.m_size != objects.size())
        return false;
    const bdLinkedList<CountedObject>::Node *node = list.m_head;
    const bdLinkedList<CountedObject>::Node *prev = nullptr;
    for (CountedObject *object : objects)
    {
        if (!node || node->m_value.m_ptr != object || node->m_prev != prev)
            return false;
        prev = node;
        node = node->m_next;
    }
    return node == nullptr && list.m_tail == prev;
}

// Checks bdLinkedList insertion, removal, reference counting and allocation failure.
static void TestLinkedList()
{
    alignas(CountedObject) unsigned char storage[4][sizeof(CountedObject)];
    CountedObject *objects[4];
    for (int i = 0; i < 4; ++i)
    {
        objects[i] = new (storage[i]) CountedObject();
        objects[i]->m_refCount = 0;
    }
    CountedObject::destroyed = 0;
    bdReference<CountedObject> refs[4];
    for (int i = 0; i < 4; ++i)
    {
        refs[i].m_ptr = nullptr;
        refs[i] = objects[i];
    }
    {
        bdLinkedList<CountedObject> list;
        CHECK(list.clear() == 0 && ListHolds(list, {}));
        CHECK(list.removeAt(nullptr) == nullptr);
        bdLinkedList<CountedObject>::Node *missing = nullptr;
        CHECK(list.removeAt(&missing) == &missing && list.m_size == 0);
        bdLinkedList<CountedObject>::Node *a = list.insertAfter(nullptr, &refs[0]);
        CHECK(a && ListHolds(list, { objects[0] }) && objects[0]->m_refCount == 2);
        bdLinkedList<CountedObject>::Node *c = list.insertAfter(nullptr, &refs[2]);
        CHECK(ListHolds(list, { objects[0], objects[2] }));
        list.insertAfter(a, &refs[1]);
        CHECK(ListHolds(list, { objects[0], objects[1], objects[2] }));
        list.insertAfter(c, &refs[3]);
        CHECK(ListHolds(list, { objects[0], objects[1], objects[2], objects[3] }));
        bdLinkedList<CountedObject>::Node *empty = list.insertAfter(nullptr, nullptr);
        CHECK(empty && empty->m_value.m_ptr == nullptr && list.m_size == 5 && list.m_tail == empty);
        bdLinkedList<CountedObject>::Node **slot = &list.m_tail->m_prev->m_next;
        CHECK(list.removeAt(slot) == slot && *slot == nullptr);
        CHECK(ListHolds(list, { objects[0], objects[1], objects[2], objects[3] }));
        CHECK(list.removeAt(&list.m_head) == &list.m_head);
        CHECK(ListHolds(list, { objects[1], objects[2], objects[3] }) && objects[0]->m_refCount == 1);
        bdLinkedList<CountedObject>::Node *middle = list.m_head->m_next;
        list.removeAt(&middle);
        CHECK(ListHolds(list, { objects[1], objects[3] }) && middle == list.m_tail);
        bdLinkedList<CountedObject>::Node *tail = list.m_tail;
        list.removeAt(&tail);
        CHECK(ListHolds(list, { objects[1] }) && tail == nullptr);
        g_allocationsUntilFailure = 0;
        CHECK(list.insertAfter(nullptr, &refs[2]) == nullptr && ListHolds(list, { objects[1] }));
        CHECK(objects[2]->m_refCount == 1);
        g_allocationsUntilFailure = -1;
        bdLinkedList<CountedObject>::Node *only = list.m_head;
        list.removeAt(&only);
        CHECK(ListHolds(list, {}) && list.m_head == nullptr && list.m_tail == nullptr);
        for (int i = 0; i < 4; ++i)
            list.insertAfter(nullptr, &refs[i]);
        CHECK(objects[3]->m_refCount == 2);
    }
    for (int i = 0; i < 4; ++i)
        CHECK(objects[i]->m_refCount == 1);
    CHECK(CountedObject::destroyed == 0);
    {
        bdQueue<CountedObject> queue;
        CHECK(queue.empty() && queue.size() == 0);
        queue.m_list.insertAfter(nullptr, &refs[0]);
        queue.m_list.insertAfter(nullptr, &refs[1]);
        CHECK(!queue.empty() && queue.size() == 2 && objects[0]->m_refCount == 2);
        queue.clear();
        CHECK(queue.empty() && objects[0]->m_refCount == 1);
        queue.m_list.insertAfter(nullptr, &refs[2]);
    }
    CHECK(objects[2]->m_refCount == 1);
    {
        bdLinkedList<CountedObject> list;
        list.insertAfter(nullptr, &refs[0]);
        list.insertAfter(nullptr, &refs[0]);
        for (int i = 0; i < 4; ++i)
            refs[i] = static_cast<CountedObject *>(nullptr);
        CHECK(CountedObject::destroyed == 3 && objects[0]->m_refCount == 2);
        CHECK(list.clear() == 2 && CountedObject::destroyed == 4 && list.m_size == 0);
    }
    CHECK(g_liveBlocks.empty() && g_badFrees == 0);
}

// Checks the paths the main tests do not reach.
static void TestCoverageGaps()
{
    {
        void *(__cdecl *allocate)(unsigned int) = bdMemory::m_allocateFunc;
        CHECK(bdMemory::reallocate(nullptr, 4) == nullptr);
        bdMemory::setReallocateFunc([](void *block, unsigned int size) -> void * {
            void *resized = std::realloc(block, size);
            g_liveBlocks.erase(block);
            g_liveBlocks.insert(resized);
            return resized;
        });
        void *block = bdMemory::allocate(4);
        block = bdMemory::reallocate(block, 64);
        CHECK(block != nullptr && g_liveBlocks.count(block) == 1);
        bdMemory::deallocate(block);
        bdMemory::setReallocateFunc(nullptr);
        auto alignedAllocate = [](unsigned int, unsigned int) -> void * { return nullptr; };
        auto alignedDeallocate = [](void *) {};
        auto alignedReallocate = [](void *, unsigned int, unsigned int) -> void * { return nullptr; };
        bdMemory::setAlignedAllocateFunc(alignedAllocate);
        bdMemory::setAlignedDeallocateFunc(alignedDeallocate);
        bdMemory::setAlignedReallocateFunc(alignedReallocate);
        CHECK(bdMemory::m_alignedAllocateFunc != nullptr && bdMemory::m_alignedDeallocateFunc != nullptr
              && bdMemory::m_alignedReallocateFunc != nullptr);
        bdMemory::setAlignedAllocateFunc(nullptr);
        bdMemory::setAlignedDeallocateFunc(nullptr);
        bdMemory::setAlignedReallocateFunc(nullptr);
        CHECK(bdMemory::m_allocateFunc == allocate);
    }
    {
        bdFastArray<unsigned int> array;
        CHECK(array.increaseCapacity(0x40000001u) == 0 && array.m_data == nullptr);
    }
    {
        bdBitBuffer buffer(0, true);
        buffer.setTypeCheck(false);
        CHECK(!buffer.getTypeCheck());
        buffer.setTypeCheck(true);
        CHECK(buffer.getTypeCheck());
        buffer.writeRangedUInt32(4, 0, 9, true);
        unsigned int value = 0;
        CHECK(buffer.readRangedUInt32(&value, 1, 8, true));
        unsigned int missing = 0;
        CHECK(!buffer.readUInt32(&missing));
        CHECK(!buffer.readRangedUInt32(&value, 0, 255, false));
    }
    {
        bdBitBuffer buffer(0, false);
        unsigned char bytes[2] = { 0xFF, 0xFF };
        buffer.writeBits(bytes, 16);
        buffer.m_data.m_size = 1;
        char out[2] = {};
        CHECK(!buffer.readBits(out, 16) && buffer.m_failedRead);
        bdBitBuffer aligned(0, false);
        aligned.writeBits(bytes, 16);
        aligned.m_data.m_size = 1;
        aligned.m_readPosition = 8;
        CHECK(!aligned.readBits(out, 8) && aligned.m_failedRead);
        bdBitBuffer straddle(0, false);
        straddle.writeBits(bytes, 16);
        straddle.m_data.m_size = 1;
        straddle.m_readPosition = 4;
        CHECK(!straddle.readBits(out, 8) && straddle.m_failedRead);
        bdBitBuffer typed(0, true);
        typed.writeDataType(BD_BB_UNSIGNED_INTEGER32_TYPE);
        unsigned int ranged = 0;
        CHECK(!typed.readRangedUInt32(&ranged, 0, 9, true));
        bdByteBuffer empty(nullptr, 0, true);
        unsigned char *copy = nullptr;
        unsigned int copyCount = 0;
        bool flag = true;
        CHECK(!empty.readAndAllocateBlob(&copy, &copyCount) && !empty.readBool(&flag) && flag);
        bdFastArray<unsigned char> shrinking;
        g_allocationsUntilFailure = 0;
        CHECK(shrinking.setGrow(3, 1) == 1 && shrinking.m_size == 0);
        g_allocationsUntilFailure = -1;
    }
    {
        bdByteBuffer buffer(64u, true);
        unsigned char blob[4] = { 1, 2, 3, 4 };
        CHECK(buffer.writeBlob(blob, 4));
        unsigned char *copy = nullptr;
        unsigned int count = 0;
        g_allocationsUntilFailure = 0;
        CHECK(!buffer.readAndAllocateBlob(&copy, &count) && copy == nullptr);
        g_allocationsUntilFailure = -1;
    }
    {
        bdByteBuffer writer(64u, true);
        unsigned char blob[10] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 };
        CHECK(writer.writeBlob(blob, 10));
        bdByteBuffer truncated(writer.m_data, static_cast<unsigned int>(writer.getDataSize()) - 6, true);
        unsigned char out[2] = {};
        unsigned int count = 2;
        CHECK(truncated.readBlob(out, &count) && count == 10 && out[1] == 2);
    }
    {
        bdByteBuffer typed(64u, true);
        CHECK(typed.writeUInt32(7));
        bdByteBuffer reader(typed.m_data, static_cast<unsigned int>(typed.getDataSize()), true);
        unsigned char out[4] = {};
        unsigned int count = 4;
        CHECK(!reader.readBlob(out, &count));
        bdByteBuffer stringReader(typed.m_data, static_cast<unsigned int>(typed.getDataSize()), true);
        char text[4] = {};
        CHECK(!stringReader.readString(text, 4));
    }
    {
        bdByteBuffer untyped(nullptr, 0, false);
        char text[4] = { 'x', 'x', 'x', 'x' };
        CHECK(!untyped.readString(text, 4) && text[0] == 0);
        bdByteBuffer nullSource(8u, false);
        CHECK(nullSource.write(nullptr, 3) && nullSource.getDataSize() == 3);
    }
    {
        unsigned char dst[1] = {};
        unsigned int end = 0;
        CHECK(!bdBytePacker::appendEncodedUInt16(dst, 0, 0, &end, 0x1234));
        unsigned char src[2] = { 5, 6 };
        CHECK(bdBytePacker::removeBuffer(src, 2, 0, &end, nullptr, 2) && end == 2);
        CHECK(bdBytePacker::removeBuffer(nullptr, 2, 1, &end, dst, 1) && end == 2 && dst[0] == 0);
    }
    CHECK(g_liveBlocks.empty() && g_badFrees == 0);
}

// Runs every test and returns nonzero on failure.
int main()
{
    InstallAllocator();
    TestBitOperations();
    TestBytePacker();
    TestMemory();
    TestFastArray();
    TestBitBuffer();
    TestByteBuffer();
    TestReference();
    TestArray();
    TestLinkedList();
    TestCoverageGaps();
    if (g_failures)
    {
        std::fprintf(stderr, "dw_core_test: %d of %d checks failed\n", g_failures, g_checks);
        return 1;
    }
    std::printf("PASS: DemonWare core (%d checks)\n", g_checks);
    return 0;
}
