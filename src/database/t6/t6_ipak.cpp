// mod: Black Ops II image packs. See t6_ipak.h.
#include "t6_ipak.h"

#include <algorithm>
#include <cstring>

#if __has_include(<minilzo/minilzo.h>)
#include <minilzo/minilzo.h>
#else
#include "minilzo.h"
#endif

namespace t6
{
namespace
{
constexpr uint32_t kMagic = 'K' | 'A' << 8 | 'P' << 16 | (uint32_t)'I' << 24; // "KAPI" on disk
constexpr uint32_t kVersion = 0x50000;
constexpr size_t kBlockHeader = 128;
constexpr size_t kMaxCommand = 0x8000;

inline uint32_t Le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
} // namespace

uint32_t IPakHashName(const char *name)
{
    uint32_t hash = 0;
    for (const char *p = name; *p; ++p)
        hash = 33 * hash ^ (uint32_t)(*p | 0x20);
    return hash;
}

IPak::~IPak()
{
    Close();
}

void IPak::Close()
{
    if (m_file)
        fclose(m_file);
    m_file = nullptr;
    m_entries.clear();
}

bool IPak::Open(const char *path, std::string &error)
{
    Close();
    m_path = path;
    m_file = fopen(path, "rb");
    if (!m_file)
    {
        error = std::string("cannot open ") + path;
        return false;
    }
    uint8_t header[16];
    if (fread(header, 1, sizeof(header), m_file) != sizeof(header) || Le32(header) != kMagic || Le32(header + 4) != kVersion)
    {
        error = std::string(path) + ": not a little-endian version 0x50000 image pack";
        Close();
        return false;
    }
    const uint32_t sections = Le32(header + 12);
    uint32_t indexOffset = 0, indexCount = 0;
    bool haveIndex = false, haveData = false;
    for (uint32_t i = 0; i < sections && i < 16; ++i)
    {
        uint8_t s[16];
        if (fread(s, 1, sizeof(s), m_file) != sizeof(s))
            break;
        if (Le32(s) == 1)
        {
            indexOffset = Le32(s + 4);
            indexCount = Le32(s + 12);
            haveIndex = true;
        }
        else if (Le32(s) == 2)
        {
            m_dataOffset = Le32(s + 4);
            haveData = true;
        }
    }
    if (!haveIndex || !haveData || fseek(m_file, (long)indexOffset, SEEK_SET) != 0)
    {
        error = std::string(path) + ": no index or data section";
        Close();
        return false;
    }
    std::vector<uint8_t> index((size_t)indexCount * 16);
    if (fread(index.data(), 1, index.size(), m_file) != index.size())
    {
        error = std::string(path) + ": truncated index";
        Close();
        return false;
    }
    m_entries.resize(indexCount);
    for (uint32_t i = 0; i < indexCount; ++i)
    {
        const uint8_t *e = &index[(size_t)i * 16];
        m_entries[i] = { (uint64_t)Le32(e) | (uint64_t)Le32(e + 4) << 32, Le32(e + 8), Le32(e + 12) };
    }
    std::sort(m_entries.begin(), m_entries.end(), [](const Entry &a, const Entry &b) { return a.key < b.key; });
    return true;
}

const IPak::Entry *IPak::Find(uint32_t nameHash, uint32_t dataHash) const
{
    const uint64_t key = (uint64_t)dataHash | (uint64_t)nameHash << 32;
    auto it = std::lower_bound(m_entries.begin(), m_entries.end(), key, [](const Entry &e, uint64_t k) { return e.key < k; });
    return it != m_entries.end() && it->key == key ? &*it : nullptr;
}

bool IPak::Contains(uint32_t nameHash, uint32_t dataHash) const
{
    return Find(nameHash, dataHash) != nullptr;
}

bool IPak::Read(uint32_t nameHash, uint32_t dataHash, std::vector<uint8_t> &out, std::string &error) const
{
    out.clear();
    const Entry *entry = m_file ? Find(nameHash, dataHash) : nullptr;
    if (!entry)
    {
        error = "not in this pack";
        return false;
    }
    std::vector<uint8_t> raw(entry->size);
    if (fseek(m_file, (long)(m_dataOffset + entry->offset), SEEK_SET) != 0 ||
        fread(raw.data(), 1, raw.size(), m_file) != raw.size())
    {
        error = "truncated entry";
        return false;
    }
    static const bool lzoReady = lzo_init() == LZO_E_OK;
    if (!lzoReady)
    {
        error = "lzo_init failed";
        return false;
    }
    std::vector<uint8_t> buffer(kMaxCommand * 2);
    size_t pos = 0;
    while (pos + kBlockHeader <= raw.size())
    {
        const uint8_t *h = &raw[pos];
        const uint32_t countAndOffset = Le32(h);
        const uint32_t count = countAndOffset >> 24, offset = countAndOffset & 0xFFFFFF;
        if (count > 31)
        {
            error = "block with more than 31 commands";
            return false;
        }
        size_t data = pos + kBlockHeader;
        for (uint32_t c = 0; c < count; ++c)
        {
            const uint32_t cmd = Le32(h + 4 + 4 * c);
            const uint32_t size = cmd & 0xFFFFFF, kind = cmd >> 24;
            if (data + size > raw.size())
            {
                error = "command past the end of the entry";
                return false;
            }
            if ((kind == 0 || kind == 1) && offset != out.size() && c == 0)
            {
                error = "block offset does not continue the file";
                return false;
            }
            if (kind == 0)
                out.insert(out.end(), raw.begin() + (long)data, raw.begin() + (long)(data + size));
            else if (kind == 1)
            {
                lzo_uint outSize = buffer.size();
                if (lzo1x_decompress_safe(&raw[data], size, buffer.data(), &outSize, nullptr) != LZO_E_OK)
                {
                    error = "LZO data does not decode";
                    return false;
                }
                out.insert(out.end(), buffer.begin(), buffer.begin() + (long)outSize);
            }
            data += size; // 0xCF: skipped bytes
        }
        pos = (data + kBlockHeader - 1) & ~(kBlockHeader - 1);
    }
    return !out.empty();
}

bool ParseIwi27(const uint8_t *data, size_t size, Iwi27Info &info)
{
    if (size < kIwi27HeaderSize || memcmp(data, "IWi", 3) || data[3] != 27)
        return false;
    info.format = data[4];
    info.flags = data[5];
    memcpy(&info.width, data + 6, 2);
    memcpy(&info.height, data + 8, 2);
    memcpy(&info.depth, data + 10, 2);
    memcpy(&info.gamma, data + 12, 4);
    for (int i = 0; i < 8; ++i)
        info.fileSizeForPicmip[i] = Le32(data + 32 + 4 * i);
    return true;
}

bool Iwi27ToIwi13(const std::vector<uint8_t> &in, std::vector<uint8_t> &out)
{
    Iwi27Info info;
    if (!ParseIwi27(in.data(), in.size(), info))
        return false;
    constexpr size_t kIwi13HeaderSize = 48;
    out.assign(kIwi13HeaderSize, 0);
    memcpy(out.data(), "IWi", 3);
    out[3] = 13;
    out[4] = info.format;
    out[5] = info.flags;
    memcpy(&out[6], &info.width, 2);
    memcpy(&out[8], &info.height, 2);
    memcpy(&out[10], &info.depth, 2);
    memcpy(&out[12], &info.gamma, 4);
    for (int i = 0; i < 8; ++i)
    {
        int32_t s = (int32_t)info.fileSizeForPicmip[i] - (int32_t)(kIwi27HeaderSize - kIwi13HeaderSize);
        memcpy(&out[16 + 4 * i], &s, 4);
    }
    out.insert(out.end(), in.begin() + kIwi27HeaderSize, in.end());
    return true;
}
} // namespace t6
