// Edge case tests for bdCypher3Des against a stub cipher registered as 3des.
#include <DemonWare/bdCore/bdCrypto/bdCypher3Des.h>

#include <cstdio>
#include <cstring>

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

// Stores the first key byte as the stub key and rejects keys that are not 24 bytes long.
static int StubSetup(const unsigned char *key, int keylen, int, symmetric_key *skey)
{
    if (keylen != 24)
        return CRYPT_INVALID_KEYSIZE;
    reinterpret_cast<unsigned char *>(skey)[0] = key[0];
    return CRYPT_OK;
}

// Adds the stub key and the byte index to every byte of a block.
static int StubEncrypt(const unsigned char *pt, unsigned char *ct, symmetric_key *skey)
{
    const unsigned char k = reinterpret_cast<unsigned char *>(skey)[0];
    for (int i = 0; i < 8; ++i)
        ct[i] = static_cast<unsigned char>(pt[i] + k + i);
    return CRYPT_OK;
}

// Removes the stub key and the byte index from every byte of a block.
static int StubDecrypt(const unsigned char *ct, unsigned char *pt, symmetric_key *skey)
{
    const unsigned char k = reinterpret_cast<unsigned char *>(skey)[0];
    for (int i = 0; i < 8; ++i)
        pt[i] = static_cast<unsigned char>(ct[i] - k - i);
    return CRYPT_OK;
}

// Returns a stub descriptor named 3des with the given block length.
static ltc_cipher_descriptor StubDescriptor(int blockLength)
{
    ltc_cipher_descriptor desc;
    std::memset(&desc, 0, sizeof(desc));
    desc.name = const_cast<char *>("3des");
    desc.ID = 14;
    desc.min_key_length = 24;
    desc.max_key_length = 24;
    desc.block_length = blockLength;
    desc.setup = StubSetup;
    desc.ecb_encrypt = StubEncrypt;
    desc.ecb_decrypt = StubDecrypt;
    return desc;
}

// Checks every path of bdCypher3Des with and without a registered cipher.
static void TestCypher()
{
    unsigned char key[24];
    for (int i = 0; i < 24; ++i)
        key[i] = static_cast<unsigned char>(0x40 + i);
    unsigned char iv[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    unsigned char plain[16];
    for (int i = 0; i < 16; ++i)
        plain[i] = static_cast<unsigned char>(i * 17);
    unsigned char cipherText[16] = {};
    unsigned char roundTrip[16] = {};
    {
        bdCypher3Des cypher;
        CHECK(cypher.m_cbc.cipher == -1);
        CHECK(!cypher.encrypt(iv, plain, cipherText, 16));
        CHECK(!cypher.decrypt(iv, cipherText, roundTrip, 16));
        CHECK(!cypher.init(key, 24) && cypher.m_cbc.cipher == -1);
    }
    static ltc_cipher_descriptor desc = StubDescriptor(8);
    CHECK(register_cipher(&desc) >= 0);
    {
        bdCypher3Des cypher;
        CHECK(!cypher.init(nullptr, 24));
        CHECK(!cypher.init(key, 16) && cypher.m_cbc.cipher == -1);
        CHECK(!cypher.init(key, 0));
        CHECK(cypher.init(key, 24) && cypher.m_cbc.cipher >= 0);
        CHECK(!cypher.encrypt(nullptr, plain, cipherText, 16));
        CHECK(!cypher.encrypt(iv, nullptr, cipherText, 16));
        CHECK(!cypher.encrypt(iv, plain, nullptr, 16));
        CHECK(!cypher.decrypt(nullptr, cipherText, roundTrip, 16));
        CHECK(!cypher.decrypt(iv, nullptr, roundTrip, 16));
        CHECK(!cypher.decrypt(iv, cipherText, nullptr, 16));
        CHECK(cypher.encrypt(iv, nullptr, nullptr, 0));
        CHECK(cypher.decrypt(iv, nullptr, nullptr, 0));
        CHECK(cypher.encrypt(iv, plain, cipherText, 16));
        CHECK(std::memcmp(cipherText, plain, 16) != 0);
        CHECK(cypher.decrypt(iv, cipherText, roundTrip, 16) && std::memcmp(roundTrip, plain, 16) == 0);
        unsigned char again[16] = {};
        CHECK(cypher.encrypt(iv, plain, again, 16) && std::memcmp(again, cipherText, 16) == 0);
        CHECK(std::memcmp(cipherText, cipherText + 8, 8) != 0);
        unsigned char otherIv[8] = { 8, 7, 6, 5, 4, 3, 2, 1 };
        CHECK(cypher.encrypt(otherIv, plain, again, 16) && std::memcmp(again, cipherText, 16) != 0);
        CHECK(!cypher.encrypt(iv, plain, again, 7));
        CHECK(!cypher.decrypt(iv, cipherText, again, 9));
        unsigned char inPlace[16];
        std::memcpy(inPlace, plain, 16);
        CHECK(cypher.encrypt(iv, inPlace, inPlace, 16) && std::memcmp(inPlace, cipherText, 16) == 0);
        CHECK(cypher.decrypt(iv, inPlace, inPlace, 16) && std::memcmp(inPlace, plain, 16) == 0);
        CHECK(!cypher.init(key, 23) && cypher.m_cbc.cipher == -1);
        CHECK(!cypher.encrypt(iv, plain, again, 16));
    }
    CHECK(unregister_cipher(&desc) == CRYPT_OK);
    static ltc_cipher_descriptor wide = StubDescriptor(16);
    CHECK(register_cipher(&wide) >= 0);
    {
        bdCypher3Des cypher;
        CHECK(cypher.init(key, 24));
        CHECK(!cypher.encrypt(iv, plain, cipherText, 16));
        CHECK(!cypher.decrypt(iv, cipherText, roundTrip, 16));
    }
    CHECK(unregister_cipher(&wide) == CRYPT_OK);
    bdCypher *base = new bdCypher3Des();
    CHECK(!base->encrypt(iv, plain, cipherText, 8));
    delete base;
}

// Runs every test and returns nonzero on failure.
int main()
{
    TestCypher();
    if (g_failures)
    {
        std::fprintf(stderr, "dw_cypher_test: %d of %d checks failed\n", g_failures, g_checks);
        return 1;
    }
    std::printf("PASS: DemonWare cypher (%d checks)\n", g_checks);
    return 0;
}
