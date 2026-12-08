#pragma once
// mod: World at War (T4) fastfile reader. Streams a WaW PC zone (header "IWffu100", version 0x183) the way the WaW
// loader does and keeps the assets in their 32-bit layout (t4_xasset.h). Pointers stay 4-byte handles; Resolve()
// turns one into an address. Converting the assets to the engine's own (Black Ops) structs is t4_convert.cpp's job.
//
// Stream model (IW3 family, same as the Black Ops loader in db_stream*.cpp):
//   blocks 0 TEMP (scratch: what a load puts there is gone after its pop), 1 RUNTIME (zero-filled, not in the file),
//   2 LARGE_RUNTIME, 3 PHYSICAL_RUNTIME (read after the asset list), 4 VIRTUAL (the default), 5 LARGE, 6 PHYSICAL.
//   A pointer slot holding 0xFFFFFFFF means "the data follows in the stream", 0xFFFFFFFE "follows, and remember an
//   alias slot for it", anything else is an encoded block offset ((block << shift) | offset) + 1 of earlier data
//   (for asset pointers: of an alias slot that holds the asset's pointer).
// TEMP is not reused here: every TEMP allocation is kept (image pixels and asset structs are needed afterwards), and
// gets a handle in block 0 that indexes the kept allocations instead of a byte offset (nothing refers back into TEMP).

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

#include "t4_xasset.h"

namespace t4
{
constexpr unsigned int kZoneVersion = 0x183;
constexpr int kBlockCount = 7;
enum : int
{
    BLOCK_TEMP = 0,
    BLOCK_RUNTIME = 1,
    BLOCK_LARGE_RUNTIME = 2,
    BLOCK_PHYSICAL_RUNTIME = 3,
    BLOCK_VIRTUAL = 4,
    BLOCK_LARGE = 5,
    BLOCK_PHYSICAL = 6,
};

struct ZoneAsset
{
    int type;        // t4::XAssetType
    uint32_t header; // handle of the asset struct
    const char *name;
};

class Zone
{
  public:
    // Reads and parses the whole zone. False with error() set on a bad file or a stream that does not parse.
    bool Load(const char *path);
    bool LoadFromMemory(const uint8_t *data, size_t size);

    // Frees the decompressed stream once the assets are converted (blocks stay).
    void ReleaseStream() { std::vector<uint8_t>().swap(m_data); m_pos = 0; }

    const std::string &error() const { return m_error; }
    const std::string &firstSuspect() const { return m_firstSuspect; }
    const std::vector<ZoneAsset> &assets() const { return m_assets; }
    const std::vector<std::string> &scriptStrings() const { return m_scriptStrings; }
    const char *ScriptString(uint16_t index) const
    {
        return index < m_scriptStrings.size() ? m_scriptStrings[index].c_str() : "";
    }

    // Address of a loaded handle (null for 0 or a bad handle).
    void *ResolveRaw(uint32_t handle) const;
    template <typename T>
    T *Resolve(T4Ptr<T> p) const
    {
        return (T *)ResolveRaw(p.v);
    }
    template <typename T>
    T *Resolve(const T4Ptr<T> *p) const
    {
        return (T *)ResolveRaw(p->v);
    }
    const char *String(T4Ptr<char> p) const;
    const char *String(T4Ptr<const char> p) const;

    // ---- used by the generated loaders (t4_load_gen.inc) ----
    void Push(int block);
    void Pop();
    // Allocates `size` bytes at the current block position (aligned), reads them from the stream (zero for RUNTIME)
    // and returns the address and its handle.
    uint8_t *AllocRead(uint32_t size, uint32_t align, uint32_t *handle);
    // Allocation that is not read (an alias slot).
    uint8_t *AllocNoRead(uint32_t size, uint32_t align, uint32_t *handle);
    void ReadBytes(void *dst, uint32_t size);
    // A 0xFFFFFFFE pointer's alias slot (4 bytes in VIRTUAL); fill it with the handle once the data is loaded.
    uint32_t *InsertPointer();
    // Encoded offset in a data pointer: keep as a handle (checked). For an asset pointer: the alias slot's content.
    void ConvertOffsetToPointer(uint32_t *slot);
    void ConvertOffsetToAlias(uint32_t *slot);
    // An asset pointer slot in a kept block holds the asset once loaded: later assets may name it as their alias.
    void RegisterAliasSlot(const void *slot);
    // Null-terminated string at the stream position (current block, align 1).
    void LoadXString(T4Ptr<char> *slot);
    void LoadXString(T4Ptr<const char> *slot);
    void Fail(const char *fmt, ...);
    bool failed() const { return !m_error.empty(); }
    int currentBlock() const { return m_block; }
    // bytes used / declared (XFile blockSize) per block: a fully parsed zone uses exactly the declared sizes
    uint32_t blockUsed(int b) const { return m_blockPos[b]; }
    size_t blockSize(int b) const { return m_blocks[b].size(); }
    size_t streamPos() const { return m_pos; }

  private:
    bool Parse();
    uint32_t Encode(int block, uint32_t offset) const;

    std::vector<uint8_t> m_data; // decompressed stream
    size_t m_pos = 0;
    std::vector<uint8_t> m_blocks[kBlockCount];
    uint32_t m_blockPos[kBlockCount] = {};
    std::vector<std::unique_ptr<uint8_t[]>> m_temp; // kept TEMP allocations (handle = block 0, index + 1)
    int m_block = BLOCK_VIRTUAL;
    struct StackEntry
    {
        int block;
        uint32_t pos;
    };
    std::vector<StackEntry> m_stack;
    unsigned int m_shift = 29;
    std::vector<std::string> m_scriptStrings;
    std::vector<ZoneAsset> m_assets;
    std::unordered_set<uint32_t> m_allocStarts; // starts of kept-block allocations (data back references land on one)
    std::string m_firstSuspect;                  // first data back reference that is not an allocation start
    std::unordered_set<uint32_t> m_insertSlots; // handles of alias slots (what asset back references must name)
    std::string m_error;
};

// Asset type names (t4::XAssetType order), "?" when out of range.
const char *AssetTypeName(int type);
// Version in a fastfile header ("IWff..." + 4-byte version), 0 when the file is not a fastfile.
unsigned int ZoneFileVersion(const char *path);
} // namespace t4
