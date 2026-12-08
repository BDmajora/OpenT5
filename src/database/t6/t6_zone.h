#pragma once
// mod: Black Ops II (T6) zone reader. Takes the plain zone stream (t6_fastfile.h decrypts and inflates the .ff) and
// parses it the way the game's loader does, keeping the assets in their 32-bit layout (t6_xasset.h). Pointers stay
// 4-byte handles; Resolve() turns one into an address. Converting assets to the engine's own (Black Ops) structs is
// a separate step, as for World at War (src/database/t4).
//
// Blocks: 0 TEMP (asset structs; kept here, each allocation gets its own handle), 1 RUNTIME_VIRTUAL and
// 2 RUNTIME_PHYSICAL (zero-filled, not in the file), 3/4 DELAY (unused by the PC loader), 5 VIRTUAL (the default and
// the alias-slot block), 6 PHYSICAL, 7 STREAMER_RESERVE. A pointer slot 0xFFFFFFFF = data follows, 0xFFFFFFFE =
// follows and reserve an alias slot, anything else ((block << 29) | offset) + 1 = earlier data (for TEMP data: the
// alias slot holding it).

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "t6_fastfile.h"
#include "t6_xasset.h"

namespace t6
{
constexpr int kBlockCount = 8;
enum : int
{
    BLOCK_TEMP = 0,
    BLOCK_RUNTIME_VIRTUAL = 1,
    BLOCK_RUNTIME_PHYSICAL = 2,
    BLOCK_DELAY_VIRTUAL = 3,
    BLOCK_DELAY_PHYSICAL = 4,
    BLOCK_VIRTUAL = 5,
    BLOCK_PHYSICAL = 6,
    BLOCK_STREAMER_RESERVE = 7,
};

struct ZoneAsset
{
    int type;        // t6::XAssetType
    uint32_t header; // handle of the asset struct
    const char *name;
};

class Zone
{
  public:
    // Decrypts, inflates and parses the whole zone. False with error() set on a bad file or a stream that does not
    // parse; assets() then holds what parsed before the failure.
    bool Load(const char *path);
    bool LoadStream(std::vector<uint8_t> stream, const FastFileInfo *info = nullptr);

    void ReleaseStream() { std::vector<uint8_t>().swap(m_data); m_pos = 0; }

    const std::string &error() const { return m_error; }
    const FastFileInfo &fileInfo() const { return m_info; }
    const std::vector<ZoneAsset> &assets() const { return m_assets; }
    const std::vector<std::string> &scriptStrings() const { return m_scriptStrings; }
    const std::vector<std::string> &depends() const { return m_depends; }
    const char *ScriptString(uint16_t index) const
    {
        return index < m_scriptStrings.size() ? m_scriptStrings[index].c_str() : "";
    }
    // non-reusable pointers that held neither 0 nor "follows" (left zero), by member
    const std::unordered_map<std::string, uint32_t> &stalePointers() const { return m_stale; }

    void *ResolveRaw(uint32_t handle) const;
    template <typename T>
    T *Resolve(T6Ptr<T> p) const
    {
        return (T *)ResolveRaw(p.v);
    }
    const char *String(T6Ptr<char> p) const;
    const char *String(T6Ptr<const char> p) const;

    // ---- used by the generated loaders (t6_load_gen.inc) ----
    void Push(int block);
    void Pop();
    uint8_t *AllocRead(uint32_t size, uint32_t align, uint32_t *handle);
    uint8_t *AllocNoRead(uint32_t size, uint32_t align, uint32_t *handle);
    void ReadBytes(void *dst, uint32_t size);
    // the stream at the current position, at least `size` readable bytes (zero padded past the end)
    const uint8_t *Peek(size_t size);
    uint32_t *InsertPointer();
    void ConvertOffsetToPointer(uint32_t *slot);
    void ConvertOffsetToAlias(uint32_t *slot);
    void RegisterAliasSlot(const void *slot);
    void StalePointer(uint32_t *slot, const char *member);
    void LoadXString(T6Ptr<char> *slot);
    void LoadXString(T6Ptr<const char> *slot);
    void Fail(const char *fmt, ...);
    bool failed() const { return !m_error.empty(); }
    int currentBlock() const { return m_block; }
    uint32_t blockUsed(int b) const { return m_blockPos[b]; }
    size_t blockSize(int b) const { return m_declared[b]; }
    size_t streamPos() const { return m_pos; }

  private:
    bool Parse();
    uint32_t Encode(int block, uint32_t offset) const;

    FastFileInfo m_info;
    std::vector<uint8_t> m_data;
    size_t m_pos = 0;
    std::vector<uint8_t> m_blocks[kBlockCount];
    size_t m_declared[kBlockCount] = {};
    uint32_t m_blockPos[kBlockCount] = {};
    std::vector<std::unique_ptr<uint8_t[]>> m_temp;
    int m_block = BLOCK_VIRTUAL;
    std::vector<int> m_stack;
    static constexpr unsigned int kShift = 29;
    std::vector<std::string> m_scriptStrings;
    std::vector<std::string> m_depends;
    std::vector<ZoneAsset> m_assets;
    std::unordered_set<uint32_t> m_insertSlots;
    std::unordered_map<std::string, uint32_t> m_stale;
    std::vector<uint8_t> m_peek;
    std::string m_error;
};

const char *AssetTypeName(int type);
const char *BlockName(int block);
} // namespace t6
