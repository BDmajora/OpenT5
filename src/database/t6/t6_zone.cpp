// mod: Black Ops II (T6) zone reader. See t6_zone.h.
#include "t6_zone.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace t6
{
namespace
{
const char *const kAssetTypeNames[] = {
    "xmodelpieces", "physpreset", "physconstraints", "destructibledef", "xanim", "xmodel", "material", "techset",
    "image", "soundbank", "soundpatch", "clipmap", "clipmap_pvs", "comworld", "gameworld_sp", "gameworld_mp",
    "map_ents", "gfxworld", "lightdef", "ui_map", "font", "fonticon", "menulist", "menu", "localize", "weapon",
    "weapondef", "weaponvariant", "weaponfull", "attachment", "attachmentunique", "weaponcamo", "snddriverglobals",
    "fx", "impactfx", "aitype", "mptype", "mpbody", "mphead", "character", "xmodelalias", "rawfile", "stringtable",
    "leaderboard", "xglobals", "ddl", "glasses", "emblemset", "scriptparsetree", "keyvaluepairs", "vehicledef",
    "memoryblock", "addon_map_ents", "tracer", "skinnedverts", "qdb", "slug", "footstep_table", "footstepfx_table",
    "zbarrier",
};
static_assert(sizeof(kAssetTypeNames) / sizeof(kAssetTypeNames[0]) == ASSET_TYPE_COUNT, "asset type names");
const char *const kBlockNames[kBlockCount] = { "temp", "runtime_virtual", "runtime_physical", "delay_virtual",
                                               "delay_physical", "virtual", "physical", "streamer_reserve" };
constexpr uint32_t kFollows = 0xFFFFFFFFu;
constexpr uint32_t kInsert = 0xFFFFFFFEu;

// The XFile header and the asset list head as the PC zone stores them.
struct XFile
{
    uint32_t size;
    uint32_t externalSize;
    uint32_t blockSize[kBlockCount];
};
struct ScriptStringList
{
    int count;
    T6Ptr<T6Ptr<const char>> strings;
};
struct XAssetEntry
{
    int type;
    T6Ptr<void> header;
};
struct XAssetListHead
{
    ScriptStringList stringList;
    int dependCount;
    T6Ptr<T6Ptr<const char>> depends;
    int assetCount;
    T6Ptr<XAssetEntry> assets;
};
static_assert(sizeof(XFile) == 40 && sizeof(XAssetListHead) == 24 && sizeof(XAssetEntry) == 8, "T6 zone header layout");
} // namespace

#ifdef T6ZONE_TRACE
#define T6_TRACE(z, what, count)                                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        if (getenv("T6ZONE_TRACE"))                                                                                    \
            fprintf(stderr, "  %s x%u at 0x%zx v=0x%x\n", what, (unsigned)(count), (z).streamPos(),                   \
                    (z).blockUsed(BLOCK_VIRTUAL));                                                                     \
    } while (0)
#else
#define T6_TRACE(z, what, count) ((void)0)
#endif

// The generated stream loaders (Load_<struct>, Load_XAssetHeader, AssetName).
#include "t6_load_gen.inc"

const char *AssetTypeName(int type)
{
    return type >= 0 && type < ASSET_TYPE_COUNT ? kAssetTypeNames[type] : "?";
}

const char *BlockName(int block)
{
    return block >= 0 && block < kBlockCount ? kBlockNames[block] : "?";
}

void Zone::Fail(const char *fmt, ...)
{
    if (!m_error.empty())
        return;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    char where[96];
    snprintf(where, sizeof(where), " (stream 0x%zx, block %s)", m_pos, BlockName(m_block));
    m_error = std::string(buf) + where;
}

bool Zone::Load(const char *path)
{
    std::vector<uint8_t> stream;
    m_error.clear();
    if (!ReadFastFile(path, stream, m_error, &m_info))
        return false;
    return LoadStream(std::move(stream));
}

bool Zone::LoadStream(std::vector<uint8_t> stream, const FastFileInfo *info)
{
    if (info)
        m_info = *info;
    m_data = std::move(stream);
    m_error.clear();
    return Parse();
}

uint32_t Zone::Encode(int block, uint32_t offset) const
{
    return ((uint32_t)block << kShift | offset) + 1;
}

void *Zone::ResolveRaw(uint32_t handle) const
{
    if (handle == 0 || handle >= kInsert)
        return nullptr;
    const uint32_t block = (handle - 1) >> kShift;
    const uint32_t offset = (handle - 1) & ((1u << kShift) - 1);
    if (block == BLOCK_TEMP)
        return offset < m_temp.size() ? m_temp[offset].get() : nullptr;
    if (block >= (uint32_t)kBlockCount || offset >= m_blocks[block].size())
        return nullptr;
    return (void *)(m_blocks[block].data() + offset);
}

const char *Zone::String(T6Ptr<char> p) const
{
    const char *s = (const char *)ResolveRaw(p.v);
    return s ? s : "";
}

const char *Zone::String(T6Ptr<const char> p) const
{
    const char *s = (const char *)ResolveRaw(p.v);
    return s ? s : "";
}

void Zone::Push(int block)
{
    m_stack.push_back(m_block);
    m_block = block;
}

void Zone::Pop()
{
    if (m_stack.empty())
    {
        Fail("stream pop without a push");
        return;
    }
    m_block = m_stack.back();
    m_stack.pop_back();
}

uint8_t *Zone::AllocNoRead(uint32_t size, uint32_t align, uint32_t *handle)
{
    *handle = 0;
    if (failed())
        return nullptr;
    if (m_block == BLOCK_TEMP)
    {
        m_temp.emplace_back(new uint8_t[size ? size : 1]());
        *handle = Encode(BLOCK_TEMP, (uint32_t)(m_temp.size() - 1));
        return m_temp.back().get();
    }
    if (m_block == BLOCK_DELAY_VIRTUAL || m_block == BLOCK_DELAY_PHYSICAL)
    {
        Fail("allocation in a delay block");
        return nullptr;
    }
    uint32_t &pos = m_blockPos[m_block];
    if (align > 1)
    {
        if (align & (align - 1))
        {
            Fail("alignment %u is not a power of two", align);
            return nullptr;
        }
        pos = (pos + align - 1) & ~(align - 1);
    }
    std::vector<uint8_t> &blk = m_blocks[m_block];
    if ((uint64_t)pos + size > blk.size())
    {
        Fail("block %s overflow: %u + %u > %zu", BlockName(m_block), pos, size, blk.size());
        return nullptr;
    }
    uint8_t *p = blk.data() + pos;
    *handle = Encode(m_block, pos);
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

const uint8_t *Zone::Peek(size_t size)
{
    if (m_pos + size <= m_data.size())
        return m_data.data() + m_pos;
    m_peek.assign(size, 0);
    if (m_pos < m_data.size())
        memcpy(m_peek.data(), m_data.data() + m_pos, m_data.size() - m_pos);
    return m_peek.data();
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
    if (m_block == BLOCK_RUNTIME_VIRTUAL || m_block == BLOCK_RUNTIME_PHYSICAL)
        memset(p, 0, size); // runtime blocks are not in the file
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
    const uint32_t block = (*slot - 1) >> kShift, off = (*slot - 1) & ((1u << kShift) - 1);
    if (block == BLOCK_TEMP || block >= (uint32_t)kBlockCount)
    {
        Fail("data pointer 0x%08x names block %u", *slot, block);
        return;
    }
    if (off >= m_blockPos[block] && !(block == BLOCK_RUNTIME_VIRTUAL || block == BLOCK_RUNTIME_PHYSICAL))
    {
        Fail("data pointer 0x%08x points past what block %s has loaded (0x%x): stream offsets have drifted", *slot,
             BlockName((int)block), m_blockPos[block]);
        return;
    }
    if (!ResolveRaw(*slot))
        Fail("data pointer 0x%08x points at nothing loaded", *slot);
}

void Zone::ConvertOffsetToAlias(uint32_t *slot)
{
    if (!m_insertSlots.count(*slot))
    {
        Fail("asset pointer 0x%08x does not name an alias slot (block pos 0x%x)", *slot, m_blockPos[BLOCK_VIRTUAL]);
        return;
    }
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

void Zone::StalePointer(uint32_t *slot, const char *member)
{
    ++m_stale[member];
    *slot = 0;
}

void Zone::LoadXString(T6Ptr<char> *slot)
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
    T6_TRACE(*this, "XString", len);
    AllocRead(len, 1, &slot->v);
}

void Zone::LoadXString(T6Ptr<const char> *slot)
{
    LoadXString((T6Ptr<char> *)slot);
}

bool Zone::Parse()
{
    for (auto &b : m_blocks)
        b.clear();
    m_temp.clear();
    m_assets.clear();
    m_scriptStrings.clear();
    m_depends.clear();
    m_insertSlots.clear();
    m_stale.clear();
    m_stack.clear();
    m_pos = 0;
    memset(m_blockPos, 0, sizeof(m_blockPos));

    XFile xfile;
    ReadBytes(&xfile, sizeof(xfile));
    if (failed())
        return false;
    if ((uint64_t)xfile.size + sizeof(XFile) != m_data.size())
    {
        Fail("XFile size %u does not match the %zu-byte stream", xfile.size, m_data.size() - sizeof(XFile));
        return false;
    }
    for (int i = 1; i < kBlockCount; ++i)
    {
        m_declared[i] = xfile.blockSize[i];
        m_blocks[i].assign(xfile.blockSize[i], 0);
    }
    m_declared[BLOCK_TEMP] = xfile.blockSize[BLOCK_TEMP];

    m_block = BLOCK_VIRTUAL;
    XAssetListHead list;
    ReadBytes(&list, sizeof(list)); // not in a zone block
    Push(BLOCK_VIRTUAL);
    if (list.stringList.strings.v)
    {
        if (list.stringList.strings.v != kFollows)
            Fail("script string list is not inline");
        uint32_t h;
        const int count = list.stringList.count;
        T6Ptr<char> *strs = (T6Ptr<char> *)AllocRead(4u * (uint32_t)count, 4, &h);
        for (int i = 0; strs && i < count && !failed(); ++i)
        {
            LoadXString(&strs[i]);
            m_scriptStrings.emplace_back(String(strs[i]));
        }
    }
    if (list.depends.v && !failed())
    {
        if (list.depends.v != kFollows)
            Fail("dependency list is not inline");
        uint32_t h;
        const int count = list.dependCount;
        T6Ptr<char> *deps = (T6Ptr<char> *)AllocRead(4u * (uint32_t)count, 4, &h);
        for (int i = 0; deps && i < count && !failed(); ++i)
        {
            LoadXString(&deps[i]);
            m_depends.emplace_back(String(deps[i]));
        }
    }
    if (list.assets.v && !failed())
    {
        if (list.assets.v != kFollows)
            Fail("asset list is not inline");
        uint32_t h;
        const int count = list.assetCount;
        XAssetEntry *assets = (XAssetEntry *)AllocRead((uint32_t)sizeof(XAssetEntry) * (uint32_t)count, 4, &h);
        // each entry's header slot holds its asset once loaded: later assets name an earlier one through it
        for (int i = 0; assets && i < count; ++i)
            m_insertSlots.insert(h + (uint32_t)(i * sizeof(XAssetEntry) + offsetof(XAssetEntry, header)));
        for (int i = 0; assets && i < count && !failed(); ++i)
        {
            const size_t before = m_pos;
            Load_XAssetHeader(*this, assets[i].type, &assets[i].header);
            if (failed())
            {
                char buf[192];
                snprintf(buf, sizeof(buf), " [asset %d of %d, %s, started at stream 0x%zx; previous: %s]", i, count,
                         AssetTypeName(assets[i].type), before,
                         m_assets.empty() ? "-" : m_assets.back().name);
                m_error += buf;
                break;
            }
            m_assets.push_back({assets[i].type, assets[i].header.v,
                                AssetName(*this, assets[i].type, assets[i].header.v)});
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
} // namespace t6
