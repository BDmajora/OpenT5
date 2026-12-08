// Known answer and edge case tests for the MD4 digest and the CRC32 block checksum of md4.cpp.
#include <qcommon/md4.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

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

// Returns the lowercase hexadecimal text of a sixteen byte digest.
static std::string Hex(const unsigned char *digest)
{
    char text[33];
    for (int i = 0; i < 16; ++i)
        std::snprintf(text + 2 * i, 3, "%02x", digest[i]);
    return text;
}

// Returns the MD4 digest text of data hashed in pieces of step bytes.
static std::string Md4(const std::string &data, size_t step)
{
    MD4_CTX ctx;
    MD4Init(&ctx);
    for (size_t offset = 0; offset < data.size(); offset += step)
    {
        const size_t count = data.size() - offset < step ? data.size() - offset : step;
        MD4Update(&ctx, reinterpret_cast<unsigned char *>(const_cast<char *>(data.data() + offset)),
                  static_cast<unsigned int>(count));
    }
    unsigned char digest[16];
    MD4Final(digest, &ctx);
    const unsigned char zero[sizeof(MD4_CTX)] = {};
    CHECK(!std::memcmp(&ctx, zero, sizeof(ctx)));
    return Hex(digest);
}

// Checks the RFC 1320 vectors for every piece size including empty updates.
static void TestMd4()
{
    struct Vector
    {
        // Message text.
        std::string message;
        // Expected digest text.
        const char *digest;
    };
    const Vector vectors[] = {
        { "", "31d6cfe0d16ae931b73c59d7e0c089c0" },
        { "a", "bde52cb31de33e46245e05fbdbd6fb24" },
        { "abc", "a448017aaf21d8525fc10ae87aa6729d" },
        { "message digest", "d9130a8164549fe818874806e1c7014b" },
        { "abcdefghijklmnopqrstuvwxyz", "d79e1c308aa5bbcdeea8ed63df412da9" },
        { "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789", "043f8582f241db351ce627e153e7f0e4" },
        { "12345678901234567890123456789012345678901234567890123456789012345678901234567890",
          "e33b4ddc9c38f2199c3e7b164fcc0536" },
    };
    for (const Vector &vector : vectors)
        for (size_t step : { size_t(1), size_t(3), size_t(55), size_t(56), size_t(63), size_t(64), size_t(65), size_t(1000) })
            CHECK(Md4(vector.message, step) == vector.digest);
    for (size_t length : { 55u, 56u, 57u, 63u, 64u, 65u, 119u, 120u, 128u })
    {
        const std::string data(length, 'x');
        CHECK(Md4(data, 1) == Md4(data, data.size()));
    }
    MD4_CTX ctx;
    MD4Init(&ctx);
    MD4Update(&ctx, nullptr, 0);
    unsigned char digest[16];
    MD4Final(digest, &ctx);
    CHECK(Hex(digest) == "31d6cfe0d16ae931b73c59d7e0c089c0");
    MD4Init(&ctx);
    ctx.count[0] = 0xFFFFFFF8u;
    unsigned char byte = 'a';
    MD4Update(&ctx, &byte, 1);
    CHECK(ctx.count[0] == 0 && ctx.count[1] == 1);
    MD4Init(&ctx);
    std::vector<unsigned char> large(1u << 20, 0x5A);
    MD4Update(&ctx, large.data(), static_cast<unsigned int>(large.size()));
    CHECK(ctx.count[0] == (1u << 23) && ctx.count[1] == 0);
}

// Checks the keyed and concatenated MD4 block checksums.
static void TestBlockChecksum128()
{
    unsigned char out[16];
    unsigned char key[4] = { 1, 2, 3, 4 };
    int keyValue;
    std::memcpy(&keyValue, key, 4);
    std::string payload = "payload";
    Com_BlockChecksum128(reinterpret_cast<unsigned char *>(payload.data()), 7, keyValue, out);
    CHECK(Hex(out) == Md4(std::string("\x01\x02\x03\x04payload", 11), 64));
    std::string left = "left";
    std::string right = "right";
    Com_BlockChecksum128Cat(reinterpret_cast<unsigned char *>(left.data()), 4,
                            reinterpret_cast<unsigned char *>(right.data()), 5, out);
    CHECK(Hex(out) == Md4("leftright", 64));
    Com_BlockChecksum128Cat(nullptr, 0, nullptr, 0, out);
    CHECK(Hex(out) == "31d6cfe0d16ae931b73c59d7e0c089c0");
    Com_BlockChecksum128(nullptr, 0, 0, out);
    CHECK(Hex(out) == Md4(std::string(4, '\0'), 64));
}

// Checks the CRC32 checksum against the standard check value and chaining.
static void TestChecksum32()
{
    const unsigned char check[] = "123456789";
    CHECK(static_cast<unsigned int>(Com_BlockChecksumKey32(check, 9, 0)) == 0xCBF43926u);
    CHECK(Com_BlockChecksumKey32(check, 0, 0) == 0);
    CHECK(static_cast<unsigned int>(Com_BlockChecksumKey32(nullptr, 0, 0x1234u)) == 0x1234u);
    const unsigned int first = static_cast<unsigned int>(Com_BlockChecksumKey32(check, 4, 0));
    CHECK(static_cast<unsigned int>(Com_BlockChecksumKey32(check + 4, 5, first)) == 0xCBF43926u);
    Com_CreateChecksumTable32();
    CHECK(static_cast<unsigned int>(Com_BlockChecksumKey32(check, 9, 0)) == 0xCBF43926u);
    const unsigned char ones[4] = { 0xFF, 0xFF, 0xFF, 0xFF };
    CHECK(static_cast<unsigned int>(Com_BlockChecksumKey32(ones, 4, 0)) == 0xFFFFFFFFu);
}

// Runs every test and returns nonzero on failure.
int main()
{
    TestChecksum32();
    TestMd4();
    TestBlockChecksum128();
    if (g_failures)
    {
        std::fprintf(stderr, "md4_test: %d of %d checks failed\n", g_failures, g_checks);
        return 1;
    }
    std::printf("PASS: md4 and checksums (%d checks)\n", g_checks);
    return 0;
}
