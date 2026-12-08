#include "t4_zone.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cstdlib>

// the engine's own zlib (src/zlib) when built into it: the system header's inflateInit would not match that library
#if __has_include(<zlib/zlib.h>)
#include <zlib/zlib.h>
#else
#include <zlib.h>
#endif

namespace t4
{
namespace
{
const char *const kAssetTypeNames[] = {
    "xmodelpieces", "physpreset", "physconstraints", "destructibledef", "xanim", "xmodel", "material", "techset",
    "image", "sound", "loaded_sound", "clipmap", "clipmap_pvs", "comworld", "gameworld_sp", "gameworld_mp",
    "map_ents", "gfxworld", "lightdef", "ui_map", "font", "menufile", "menu", "localize", "weapon",
    "snddriverglobals", "fx", "impactfx", "aitype", "mptype", "character", "xmodelalias", "rawfile", "stringtable",
    "packindex",
};
constexpr uint32_t kFollows = 0xFFFFFFFFu;
constexpr uint32_t kInsert = 0xFFFFFFFEu;
} // namespace

#ifdef T4ZONE_TRACE
#define T4_TRACE(z, what, count)                                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        if (getenv("T4ZONE_TRACE"))                                                                                    \
            fprintf(stderr, "  %s x%u at 0x%zx v=0x%x\n", what, (unsigned)(count), (z).streamPos(), (z).blockUsed(4));                          \
    } while (0)
// T4ZONE_ALIGN="Struct.member=16,..." overrides allocation alignments (to work out the WaW layout)
static uint32_t T4AlignOverride(const char *key, uint32_t def)
{
    const char *env = getenv("T4ZONE_ALIGN");
    if (!env)
        return def;
    const size_t n = strlen(key);
    for (const char *p = strstr(env, key); p; p = strstr(p + 1, key))
        if ((p == env || p[-1] == ',') && p[n] == '=')
            return (uint32_t)atoi(p + n + 1);
    return def;
}
#define T4_ALIGN(key, def) T4AlignOverride(key, def)
#else
#define T4_TRACE(z, what, count) ((void)0)
#define T4_ALIGN(key, def) (def)
#endif

// The generated stream loaders (Load_<struct>, Load_XAssetHeader).
#include "t4_load_gen.inc"

const char *AssetTypeName(int type)
{
    return type >= 0 && type < (int)(sizeof(kAssetTypeNames) / sizeof(kAssetTypeNames[0])) ? kAssetTypeNames[type]
                                                                                           : "?";
}

unsigned int ZoneFileVersion(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    unsigned char head[12];
    const size_t n = fread(head, 1, sizeof(head), f);
    fclose(f);
    if (n != sizeof(head) || memcmp(head, "IWff", 4) != 0)
        return 0;
    return head[8] | (head[9] << 8) | (head[10] << 16) | ((unsigned int)head[11] << 24);
}

void Zone::Fail(const char *fmt, ...)
{
    if (!m_error.empty())
        return; // keep the first error
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    char where[96];
    snprintf(where, sizeof(where), " (stream 0x%zx, block %d)", m_pos, m_block);
    m_error = std::string(buf) + where;
}

bool Zone::Load(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f)
    {
        m_error = std::string("can't open ") + path;
        return false;
    }
    std::vector<uint8_t> file;
    uint8_t chunk[1 << 16];
    size_t n;
    while ((n = fread(chunk, 1, sizeof(chunk), f)) > 0)
        file.insert(file.end(), chunk, chunk + n);
    fclose(f);
    return LoadFromMemory(file.data(), file.size());
}

bool Zone::LoadFromMemory(const uint8_t *data, size_t size)
{
    m_error.clear();
    if (size < 12 || memcmp(data, "IWff", 4) != 0)
    {
        m_error = "not a fastfile";
        return false;
    }
    const unsigned int version = data[8] | (data[9] << 8) | (data[10] << 16) | ((unsigned int)data[11] << 24);
    if (version != kZoneVersion)
    {
        char buf[96];
        snprintf(buf, sizeof(buf), "fastfile version 0x%X is not World at War (0x%X)", version, kZoneVersion);
        m_error = buf;
        return false;
    }

    // inflate the zlib stream after the 12-byte header
    z_stream zs = {};
    if (inflateInit(&zs) != Z_OK)
    {
        m_error = "inflateInit failed";
        return false;
    }
    zs.next_in = (Bytef *)(data + 12);
    zs.avail_in = (uInt)(size - 12);
    m_data.clear();
    m_data.resize(size * 4 + (1 << 20));
    int rc;
    do
    {
        if (zs.total_out >= m_data.size())
            m_data.resize(m_data.size() * 2);
        zs.next_out = m_data.data() + zs.total_out;
        zs.avail_out = (uInt)(m_data.size() - zs.total_out);
        rc = inflate(&zs, Z_NO_FLUSH);
    } while (rc == Z_OK);
    const size_t total = zs.total_out;
    inflateEnd(&zs);
    if (rc != Z_STREAM_END)
    {
        m_error = "zone data does not decompress";
        return false;
    }
    m_data.resize(total);
    return Parse();
}

uint32_t Zone::Encode(int block, uint32_t offset) const
{
    return ((uint32_t)block << m_shift | offset) + 1;
}

void *Zone::ResolveRaw(uint32_t handle) const
{
    if (handle == 0 || handle >= kInsert)
        return nullptr;
    const uint32_t block = (handle - 1) >> m_shift;
    const uint32_t offset = (handle - 1) & ((1u << m_shift) - 1);
    if (block == BLOCK_TEMP)
        return offset < m_temp.size() ? m_temp[offset].get() : nullptr;
    if (block >= (uint32_t)kBlockCount || offset >= m_blocks[block].size())
        return nullptr;
    return (void *)(m_blocks[block].data() + offset);
}

const char *Zone::String(T4Ptr<char> p) const
{
    const char *s = (const char *)ResolveRaw(p.v);
    return s ? s : "";
}

const char *Zone::String(T4Ptr<const char> p) const
{
    const char *s = (const char *)ResolveRaw(p.v);
    return s ? s : "";
}

void Zone::Push(int block)
{
    m_stack.push_back({m_block, m_blockPos[block]});
    m_block = block;
}

void Zone::Pop()
{
    if (m_stack.empty())
    {
        Fail("stream pop without a push");
        return;
    }
    const StackEntry e = m_stack.back();
    m_stack.pop_back();
    m_block = e.block;
}

uint8_t *Zone::AllocNoRead(uint32_t size, uint32_t align, uint32_t *handle)
{
    if (failed())
    {
        static uint8_t dummy[64];
        *handle = 0;
        return size <= sizeof(dummy) ? (memset(dummy, 0, sizeof(dummy)), dummy) : nullptr;
    }
    if (m_block == BLOCK_TEMP)
    {
        // kept: TEMP data (image pixels, asset structs) is used after loading
        m_temp.emplace_back(new uint8_t[size ? size : 1]());
        *handle = Encode(BLOCK_TEMP, (uint32_t)(m_temp.size() - 1));
        return m_temp.back().get();
    }
    uint32_t &pos = m_blockPos[m_block];
    if (align > 1)
        pos = (pos + align - 1) & ~(align - 1);
    std::vector<uint8_t> &blk = m_blocks[m_block];
    if ((uint64_t)pos + size > blk.size())
    {
        Fail("block %d overflow: %u + %u > %zu", m_block, pos, size, blk.size());
        *handle = 0;
        return nullptr;
    }
    uint8_t *p = blk.data() + pos;
    *handle = Encode(m_block, pos);
    m_allocStarts.insert(*handle);
    pos += size;
    return p;
}

void Zone::ReadBytes(void *dst, uint32_t size)
{
    if (failed())
        return;
    if (m_pos + size > m_data.size())
    {
        Fail("read of %u bytes past the end of the zone", size);
        return;
    }
    memcpy(dst, m_data.data() + m_pos, size);
    m_pos += size;
}

uint8_t *Zone::AllocRead(uint32_t size, uint32_t align, uint32_t *handle)
{
    uint8_t *p = AllocNoRead(size, align, handle);
    if (!p)
    {
        if (!failed())
            Fail("allocation of %u bytes failed", size);
        return nullptr;
    }
    if (m_block >= BLOCK_RUNTIME && m_block <= BLOCK_PHYSICAL_RUNTIME)
        memset(p, 0, size); // runtime blocks are not in the file (2 and 3 are unused by the zones seen)
    else
        ReadBytes(p, size);
    return failed() ? nullptr : p;
}

uint32_t *Zone::InsertPointer()
{
    Push(BLOCK_VIRTUAL);
    uint32_t handle;
    uint32_t *slot = (uint32_t *)AllocNoRead(4, 4, &handle);
    Pop();
    if (slot)
    {
        *slot = 0;
        m_insertSlots.insert(handle);
    }
    return slot;
}

void Zone::ConvertOffsetToPointer(uint32_t *slot)
{
    {
        const uint32_t block = (*slot - 1) >> m_shift, off = (*slot - 1) & ((1u << m_shift) - 1);
        if (block > 0 && block < (uint32_t)kBlockCount && off >= m_blockPos[block])
        {
            Fail("data pointer 0x%08x points past what block %u has loaded (0x%x): stream offsets have drifted", *slot,
                 block, m_blockPos[block]);
            return;
        }
    }
#ifdef T4ZONE_TRACE
    if (!m_allocStarts.count(*slot) && getenv("T4ZONE_TRACE"))
        fprintf(stderr, "  SUSPECT 0x%08x at 0x%zx v=0x%x\n", *slot, m_pos, m_blockPos[BLOCK_VIRTUAL]);
#endif
    if (m_firstSuspect.empty() && !m_allocStarts.count(*slot))
    {
        char buf[160];
        snprintf(buf, sizeof(buf), "data pointer 0x%08x is not an allocation start (stream 0x%zx, asset %zu)", *slot,
                 m_pos, m_assets.size());
        m_firstSuspect = buf;
    }
    if (!ResolveRaw(*slot))
        Fail("data pointer 0x%08x points at nothing loaded", *slot);
}

void Zone::ConvertOffsetToAlias(uint32_t *slot)
{
    if (!m_insertSlots.count(*slot))
    {
        uint32_t below = 0, above = 0xFFFFFFFFu;
        for (uint32_t h : m_insertSlots)
        {
            if (h <= *slot && h > below)
                below = h;
            if (h > *slot && h < above)
                above = h;
        }
        Fail("asset pointer 0x%08x does not name an alias slot (nearest 0x%08x / 0x%08x, block pos 0x%x)", *slot, below,
             above, m_blockPos[BLOCK_VIRTUAL]);
        return;
    }
#ifdef T4ZONE_TRACE
    if (getenv("T4ZONE_TRACE"))
        fprintf(stderr, "  ALIASOK 0x%08x at 0x%zx v=0x%x\n", *slot, m_pos, m_blockPos[BLOCK_VIRTUAL]);
#endif
    const uint32_t *alias = (const uint32_t *)ResolveRaw(*slot);
    if (!alias)
    {
        Fail("asset pointer 0x%08x points at nothing loaded", *slot);
        return;
    }
    *slot = *alias;
}

void Zone::RegisterAliasSlot(const void *slot)
{
    const uint8_t *a = (const uint8_t *)slot;
    for (int b = 1; b < kBlockCount; ++b)
    {
        const std::vector<uint8_t> &blk = m_blocks[b];
        if (!blk.empty() && a >= blk.data() && a < blk.data() + blk.size())
        {
            m_insertSlots.insert(Encode(b, (uint32_t)(a - blk.data())));
            return;
        }
    }
}

void Zone::LoadXString(T4Ptr<char> *slot)
{
    if (slot->v == 0)
        return;
    if (slot->v != kFollows)
    {
        ConvertOffsetToPointer(&slot->v);
        return;
    }
    if (failed())
        return;
    const uint8_t *start = m_data.data() + m_pos;
    const void *end = memchr(start, 0, m_data.size() - m_pos);
    if (!end)
    {
        Fail("unterminated string");
        return;
    }
    const uint32_t len = (uint32_t)((const uint8_t *)end - start) + 1;
    T4_TRACE(*this, "XString", len);
    AllocRead(len, 1, &slot->v);
}

void Zone::LoadXString(T4Ptr<const char> *slot)
{
    LoadXString((T4Ptr<char> *)slot);
}

bool Zone::Parse()
{
    for (auto &b : m_blocks)
        b.clear();
    m_temp.clear();
    m_assets.clear();
    m_scriptStrings.clear();
    m_insertSlots.clear();
    m_allocStarts.clear();
    m_firstSuspect.clear();
    m_stack.clear();
    m_pos = 0;
    memset(m_blockPos, 0, sizeof(m_blockPos));

    XFile xfile;
    ReadBytes(&xfile, sizeof(xfile));
    if (failed())
        return false;
    for (int i = 1; i < kBlockCount; ++i)
        m_blocks[i].assign(xfile.blockSize[i], 0);
    // handles carry the block in the top bits: WaW's 7 blocks need 3, the IW3 encoding uses 4
    m_shift = 29; // handles carry the block in the top 3 bits (as in Black Ops)

    m_block = BLOCK_VIRTUAL;
    m_stack.clear();
    Push(BLOCK_VIRTUAL);
    // the asset list head itself is not in a zone block (later data refers back into the string and asset arrays)
    uint32_t listHandle;
    Push(BLOCK_TEMP);
    XAssetList *list = (XAssetList *)AllocRead(sizeof(XAssetList), 4, &listHandle);
    Pop();
    if (!list)
        return false;
    // script strings
    if (list->stringList.strings.v)
    {
        if (list->stringList.strings.v != kFollows)
            Fail("script string list is not inline");
        uint32_t h;
        const int count = list->stringList.count;
        T4Ptr<char> *strs = (T4Ptr<char> *)AllocRead(4u * count, 4, &h);
        list->stringList.strings.v = h;
        for (int i = 0; strs && i < count && !failed(); ++i)
        {
            LoadXString(&strs[i]);
            m_scriptStrings.emplace_back(String(strs[i]));
        }
    }
    if (failed())
        return false;
    if (list->assets.v)
    {
        if (list->assets.v != kFollows)
            Fail("asset list is not inline");
        uint32_t h;
        const int count = list->assetCount;
        XAsset *assets = (XAsset *)AllocRead(sizeof(XAsset) * count, 4, &h);
        list->assets.v = h;
        // each entry's header slot holds its asset once loaded: later assets name an earlier one through it
        for (int i = 0; assets && i < count; ++i)
            m_insertSlots.insert(h + (uint32_t)(i * sizeof(XAsset) + offsetof(XAsset, header)));
        for (int i = 0; assets && i < count && !failed(); ++i)
        {
            const size_t before = m_pos;
            Load_XAssetHeader(*this, assets[i].type, &assets[i].header);
            if (failed())
            {
                char buf[160];
                snprintf(buf, sizeof(buf), " [asset %d of %d, %s, started at stream 0x%zx]", i, count,
                         AssetTypeName(assets[i].type), before);
                m_error += buf;
                break;
            }
            m_assets.push_back({assets[i].type, assets[i].header.data.v, AssetName(*this, assets[i].type,
                                                                                    assets[i].header.data.v)});
        }
    }
    Pop();
    if (failed())
        return false;
    if (m_pos != m_data.size())
    {
        char buf[128];
        snprintf(buf, sizeof(buf), "%zu bytes left after the last asset", m_data.size() - m_pos);
        m_error = buf;
        return false;
    }
    return true;
}
} // namespace t4
