#pragma once
// mod: Black Ops II (T6) PC fastfile container. A retail zone is "TAff0100", version 147, then the auth header
// ("PHEEBs71", flags, zone name[32], RSA-2048 signature) and the zone stream in XChunks: four interleaved streams,
// each chunk a little-endian size and up to 0x8000 bytes that are Salsa20 encrypted (one IV per stream, taken from a
// table seeded with the zone name and advanced by the SHA-1 of every decrypted chunk) and then raw-deflate
// compressed. The chunk sizes never straddle a 0x80000 boundary of the file (the game reads it in buffers that size).
// ReadFastFile returns the plain zone stream (XFile header, script strings, asset list, assets) that t6_zone parses.
// The format is documented by OpenAssetTools (ZoneLoaderFactoryT6, ProcessorXChunks, AbstractSalsa20Processor).

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace t6
{
constexpr unsigned int kZoneVersionPC = 147;

struct FastFileInfo
{
    char magic[9] = {};
    unsigned int version = 0;
    std::string zoneName; // from the auth header (empty for unsigned zones)
    bool signedZone = false;
    bool encrypted = false;
    size_t chunks = 0;
};

// Reads the whole file, decrypts and inflates it. False with error set when the file is not a PC Black Ops II zone
// or a chunk does not decode.
bool ReadFastFile(const char *path, std::vector<uint8_t> &stream, std::string &error, FastFileInfo *info = nullptr);
bool DecodeFastFile(const uint8_t *data, size_t size, std::vector<uint8_t> &stream, std::string &error,
                    FastFileInfo *info = nullptr);

// A zone staged by the build (tools/t6_stage.cpp): "T6ZS", format version 1, zone name[32], then the plain zone
// stream. The game loads these; the encrypted .ff is only read at build time.
constexpr size_t kStagedHeaderSize = 40;
bool DecodeStagedZone(const uint8_t *data, size_t size, std::vector<uint8_t> &stream, std::string &error,
                      FastFileInfo *info = nullptr);

// Version from the header when the file starts like a Black Ops II zone ("TAff"/"TAsv"/"ABff"), else 0.
unsigned int FastFileVersion(const char *path);

// Exposed for the self tests.
struct Sha1
{
    uint32_t h[5];
    uint64_t length;
    uint8_t block[64];
    size_t used;
    void Init();
    void Update(const void *data, size_t size);
    void Final(uint8_t out[20]);
};
// Salsa20/20 with a 32-byte key and an 8-byte IV, block counter from 0; XORs size bytes of in into out.
void Salsa20Xor(const uint8_t key[32], const uint8_t iv[8], const uint8_t *in, uint8_t *out, size_t size);
} // namespace t6
