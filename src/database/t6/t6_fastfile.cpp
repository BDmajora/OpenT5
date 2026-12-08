// mod: Black Ops II (T6) PC fastfile container: Salsa20 + raw deflate XChunks. See t6_fastfile.h.
#include "t6_fastfile.h"

#include <cstdio>
#include <cstring>
#include <memory>

// the engine's own zlib (src/zlib) when built into it, as t4_zone.cpp does
#if __has_include(<zlib/zlib.h>)
#include <zlib/zlib.h>
#else
#include <zlib.h>
#endif

namespace t6
{
namespace
{
constexpr unsigned kStreamCount = 4;
constexpr size_t kChunkSize = 0x8000;
constexpr size_t kFileBuffer = 0x80000; // the game's read buffer: a chunk size never straddles its boundary
constexpr unsigned kBlockHashes = 200;  // IV table entries per stream
constexpr size_t kHeaderSize = 12;
constexpr size_t kAuthSize = 8 + 4 + 32 + 256;

// The PC zone key (OpenAssetTools ZoneConstantsT6::SALSA20_KEY_TREYARCH_PC; also in Cerberus).
const uint8_t kSalsaKeyPC[32] = {
    0x64, 0x1D, 0x8A, 0x2F, 0xE3, 0x1D, 0x3A, 0xA6, 0x36, 0x22, 0xBB, 0xC9, 0xCE, 0x85, 0x87, 0x22,
    0x9D, 0x42, 0xB0, 0xF8, 0xED, 0x9B, 0x92, 0x41, 0x30, 0xBF, 0x88, 0xB6, 0x5E, 0xDC, 0x50, 0xBE,
};

inline uint32_t Rotl(uint32_t v, int n)
{
    return (v << n) | (v >> (32 - n));
}
inline uint32_t Le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
inline uint32_t Be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | (uint32_t)p[3];
}

bool Inflate(const uint8_t *in, size_t inSize, std::vector<uint8_t> &out, std::string &error)
{
    z_stream zs{};
    if (inflateInit2(&zs, -MAX_WBITS) != Z_OK)
    {
        error = "inflateInit2 failed";
        return false;
    }
    uint8_t buffer[kChunkSize];
    zs.next_in = const_cast<Bytef *>(in);
    zs.avail_in = (uInt)inSize;
    int rc;
    do
    {
        zs.next_out = buffer;
        zs.avail_out = sizeof(buffer);
        rc = inflate(&zs, Z_NO_FLUSH);
        if (rc != Z_OK && rc != Z_STREAM_END)
        {
            error = std::string("inflate: ") + (zs.msg ? zs.msg : "bad data");
            inflateEnd(&zs);
            return false;
        }
        out.insert(out.end(), buffer, buffer + (sizeof(buffer) - zs.avail_out));
    } while (rc != Z_STREAM_END && (zs.avail_in || zs.avail_out == 0));
    inflateEnd(&zs);
    if (rc != Z_STREAM_END)
    {
        error = "inflate: chunk ends inside the deflate stream";
        return false;
    }
    return true;
}
} // namespace

// ---- SHA-1 ---------------------------------------------------------------------------------------------------------
void Sha1::Init()
{
    h[0] = 0x67452301;
    h[1] = 0xEFCDAB89;
    h[2] = 0x98BADCFE;
    h[3] = 0x10325476;
    h[4] = 0xC3D2E1F0;
    length = 0;
    used = 0;
}

static void Sha1Block(uint32_t h[5], const uint8_t *p)
{
    uint32_t w[80];
    for (int i = 0; i < 16; ++i)
        w[i] = Be32(p + 4 * i);
    for (int i = 16; i < 80; ++i)
        w[i] = Rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 80; ++i)
    {
        uint32_t f, k;
        if (i < 20)
            f = (b & c) | (~b & d), k = 0x5A827999;
        else if (i < 40)
            f = b ^ c ^ d, k = 0x6ED9EBA1;
        else if (i < 60)
            f = (b & c) | (b & d) | (c & d), k = 0x8F1BBCDC;
        else
            f = b ^ c ^ d, k = 0xCA62C1D6;
        const uint32_t t = Rotl(a, 5) + f + e + k + w[i];
        e = d;
        d = c;
        c = Rotl(b, 30);
        b = a;
        a = t;
    }
    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
    h[4] += e;
}

void Sha1::Update(const void *data, size_t size)
{
    const uint8_t *p = static_cast<const uint8_t *>(data);
    length += size;
    while (size)
    {
        const size_t take = std::min(size, sizeof(block) - used);
        memcpy(block + used, p, take);
        used += take;
        p += take;
        size -= take;
        if (used == sizeof(block))
        {
            Sha1Block(h, block);
            used = 0;
        }
    }
}

void Sha1::Final(uint8_t out[20])
{
    const uint64_t bits = length * 8;
    const uint8_t pad = 0x80;
    Update(&pad, 1);
    const uint8_t zero = 0;
    while (used != 56)
        Update(&zero, 1);
    uint8_t lengthBytes[8];
    for (int i = 0; i < 8; ++i)
        lengthBytes[i] = (uint8_t)(bits >> (56 - 8 * i));
    Update(lengthBytes, 8);
    for (int i = 0; i < 5; ++i)
    {
        out[4 * i] = (uint8_t)(h[i] >> 24);
        out[4 * i + 1] = (uint8_t)(h[i] >> 16);
        out[4 * i + 2] = (uint8_t)(h[i] >> 8);
        out[4 * i + 3] = (uint8_t)h[i];
    }
}

// ---- Salsa20 -------------------------------------------------------------------------------------------------------
void Salsa20Xor(const uint8_t key[32], const uint8_t iv[8], const uint8_t *in, uint8_t *out, size_t size)
{
    static const uint8_t sigma[16] = { 'e', 'x', 'p', 'a', 'n', 'd', ' ', '3', '2', '-', 'b', 'y', 't', 'e', ' ', 'k' };
    uint32_t state[16];
    state[0] = Le32(sigma);
    state[1] = Le32(key);
    state[2] = Le32(key + 4);
    state[3] = Le32(key + 8);
    state[4] = Le32(key + 12);
    state[5] = Le32(sigma + 4);
    state[6] = Le32(iv);
    state[7] = Le32(iv + 4);
    state[8] = 0;
    state[9] = 0;
    state[10] = Le32(sigma + 8);
    state[11] = Le32(key + 16);
    state[12] = Le32(key + 20);
    state[13] = Le32(key + 24);
    state[14] = Le32(key + 28);
    state[15] = Le32(sigma + 12);
    while (size)
    {
        uint32_t x[16];
        memcpy(x, state, sizeof(x));
        for (int round = 0; round < 20; round += 2)
        {
            x[4] ^= Rotl(x[0] + x[12], 7);   x[8] ^= Rotl(x[4] + x[0], 9);
            x[12] ^= Rotl(x[8] + x[4], 13);  x[0] ^= Rotl(x[12] + x[8], 18);
            x[9] ^= Rotl(x[5] + x[1], 7);    x[13] ^= Rotl(x[9] + x[5], 9);
            x[1] ^= Rotl(x[13] + x[9], 13);  x[5] ^= Rotl(x[1] + x[13], 18);
            x[14] ^= Rotl(x[10] + x[6], 7);  x[2] ^= Rotl(x[14] + x[10], 9);
            x[6] ^= Rotl(x[2] + x[14], 13);  x[10] ^= Rotl(x[6] + x[2], 18);
            x[3] ^= Rotl(x[15] + x[11], 7);  x[7] ^= Rotl(x[3] + x[15], 9);
            x[11] ^= Rotl(x[7] + x[3], 13);  x[15] ^= Rotl(x[11] + x[7], 18);
            x[1] ^= Rotl(x[0] + x[3], 7);    x[2] ^= Rotl(x[1] + x[0], 9);
            x[3] ^= Rotl(x[2] + x[1], 13);   x[0] ^= Rotl(x[3] + x[2], 18);
            x[6] ^= Rotl(x[5] + x[4], 7);    x[7] ^= Rotl(x[6] + x[5], 9);
            x[4] ^= Rotl(x[7] + x[6], 13);   x[5] ^= Rotl(x[4] + x[7], 18);
            x[11] ^= Rotl(x[10] + x[9], 7);  x[8] ^= Rotl(x[11] + x[10], 9);
            x[9] ^= Rotl(x[8] + x[11], 13);  x[10] ^= Rotl(x[9] + x[8], 18);
            x[12] ^= Rotl(x[15] + x[14], 7); x[13] ^= Rotl(x[12] + x[15], 9);
            x[14] ^= Rotl(x[13] + x[12], 13); x[15] ^= Rotl(x[14] + x[13], 18);
        }
        uint8_t keystream[64];
        for (int i = 0; i < 16; ++i)
        {
            const uint32_t v = x[i] + state[i];
            keystream[4 * i] = (uint8_t)v;
            keystream[4 * i + 1] = (uint8_t)(v >> 8);
            keystream[4 * i + 2] = (uint8_t)(v >> 16);
            keystream[4 * i + 3] = (uint8_t)(v >> 24);
        }
        const size_t n = std::min<size_t>(size, 64);
        for (size_t i = 0; i < n; ++i)
            out[i] = in[i] ^ keystream[i];
        in += n;
        out += n;
        size -= n;
        if (++state[8] == 0)
            ++state[9];
    }
}

// ---- container -----------------------------------------------------------------------------------------------------
bool DecodeFastFile(const uint8_t *data, size_t size, std::vector<uint8_t> &stream, std::string &error,
                    FastFileInfo *infoOut)
{
    FastFileInfo info;
    stream.clear();
    if (size < kHeaderSize)
    {
        error = "file too small for a fastfile header";
        return false;
    }
    memcpy(info.magic, data, 8);
    info.version = Le32(data + 8);
    const bool signedTreyarch = !memcmp(data, "TAff0100", 8);
    const bool unsignedZone = !memcmp(data, "TAffu100", 8);
    const bool server = !memcmp(data, "TAsvu100", 8);
    if (!signedTreyarch && !unsignedZone && !server && memcmp(data, "ABff0100", 8))
    {
        error = std::string("not a Black Ops II fastfile (magic ") + info.magic + ")";
        return false;
    }
    if (info.version != kZoneVersionPC)
    {
        char text[96];
        snprintf(text, sizeof(text), "zone version %u is not the Black Ops II PC version %u", info.version, kZoneVersionPC);
        error = text;
        return false;
    }
    info.signedZone = !unsignedZone && !server;
    info.encrypted = !server;
    size_t pos = kHeaderSize;
    if (info.signedZone)
    {
        if (size < pos + kAuthSize || memcmp(data + pos, "PHEEBs71", 8))
        {
            error = "missing PHEEBs71 auth header";
            return false;
        }
        info.zoneName.assign(reinterpret_cast<const char *>(data + pos + 12), strnlen(reinterpret_cast<const char *>(data + pos + 12), 32));
        pos += kAuthSize;
    }
    if (info.encrypted && info.zoneName.empty())
    {
        error = "an encrypted zone needs its name (the IV seed); unsigned encrypted zones are not supported";
        return false;
    }

    // IV table: kBlockHashes entries per stream of 20 bytes, entry e of stream s at (e * streams + s) * 20, filled
    // with the zone name's characters, each repeated four times.
    std::vector<uint8_t> hashes(kBlockHashes * kStreamCount * 20);
    if (info.encrypted)
    {
        const size_t nameLength = std::min<size_t>(info.zoneName.size(), 31);
        size_t nameOffset = 0;
        for (size_t i = 0; i < hashes.size(); i += 4)
        {
            memset(&hashes[i], (uint8_t)info.zoneName[nameOffset++], 4);
            nameOffset %= nameLength;
        }
    }
    unsigned blockIndex[kStreamCount] = {};

    std::vector<uint8_t> plain(kChunkSize);
    size_t bufferOffset = pos % kFileBuffer;
    for (unsigned chunk = 0;; ++chunk)
    {
        if (bufferOffset + 4 > kFileBuffer) // the size would straddle a buffer: the game skips to the next one
        {
            pos += kFileBuffer - bufferOffset;
            bufferOffset = 0;
        }
        if (pos + 4 > size)
            break; // end of file without a terminating zero size
        const uint32_t chunkSize = Le32(data + pos);
        pos += 4;
        bufferOffset = (bufferOffset + 4) % kFileBuffer;
        if (!chunkSize)
            break;
        if (chunkSize > kChunkSize || pos + chunkSize > size)
        {
            char text[96];
            snprintf(text, sizeof(text), "chunk %u: bad size %u at offset %zu", chunk, chunkSize, pos - 4);
            error = text;
            return false;
        }
        const unsigned s = chunk % kStreamCount;
        const uint8_t *chunkData = data + pos;
        if (info.encrypted)
        {
            uint8_t *iv = &hashes[(blockIndex[s] * kStreamCount + s) * 20];
            Salsa20Xor(kSalsaKeyPC, iv, chunkData, plain.data(), chunkSize);
            Sha1 sha;
            sha.Init();
            sha.Update(plain.data(), chunkSize);
            uint8_t digest[20];
            sha.Final(digest);
            blockIndex[s] = (blockIndex[s] + 1) % kBlockHashes;
            uint8_t *next = &hashes[(blockIndex[s] * kStreamCount + s) * 20];
            for (int i = 0; i < 20; ++i)
                next[i] ^= digest[i];
            chunkData = plain.data();
        }
        if (!Inflate(chunkData, chunkSize, stream, error))
        {
            char text[64];
            snprintf(text, sizeof(text), "chunk %u (stream %u): ", chunk, s);
            error = text + error;
            return false;
        }
        pos += chunkSize;
        bufferOffset = (bufferOffset + chunkSize) % kFileBuffer;
        info.chunks = chunk + 1;
    }
    if (infoOut)
        *infoOut = info;
    return true;
}

bool DecodeStagedZone(const uint8_t *data, size_t size, std::vector<uint8_t> &stream, std::string &error,
                      FastFileInfo *info)
{
    if (size < kStagedHeaderSize || memcmp(data, "T6ZS", 4) || Le32(data + 4) != 1)
    {
        error = "not a staged Black Ops II zone (T6ZS version 1); rebuild to stage it again";
        return false;
    }
    if (info)
    {
        *info = FastFileInfo();
        memcpy(info->magic, "T6ZS", 4);
        info->version = kZoneVersionPC;
        info->zoneName.assign(reinterpret_cast<const char *>(data + 8), strnlen(reinterpret_cast<const char *>(data + 8), 32));
    }
    stream.assign(data + kStagedHeaderSize, data + size);
    return true;
}

bool ReadFastFile(const char *path, std::vector<uint8_t> &stream, std::string &error, FastFileInfo *info)
{
    FILE *f = fopen(path, "rb");
    if (!f)
    {
        error = std::string("cannot open ") + path;
        return false;
    }
    std::vector<uint8_t> data;
    uint8_t buffer[1 << 16];
    size_t n;
    while ((n = fread(buffer, 1, sizeof(buffer), f)) > 0)
        data.insert(data.end(), buffer, buffer + n);
    fclose(f);
    if (data.size() >= 4 && !memcmp(data.data(), "T6ZS", 4))
        return DecodeStagedZone(data.data(), data.size(), stream, error, info);
    return DecodeFastFile(data.data(), data.size(), stream, error, info);
}

unsigned int FastFileVersion(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    uint8_t header[12];
    const bool ok = fread(header, 1, sizeof(header), f) == sizeof(header);
    fclose(f);
    if (!ok || (memcmp(header, "TAff", 4) && memcmp(header, "TAsv", 4) && memcmp(header, "ABff", 4)))
        return 0;
    return Le32(header + 8);
}
} // namespace t6
