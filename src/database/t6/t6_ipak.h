#pragma once
// mod: Black Ops II image packs (.ipak). Images whose pixels are not in the zone are streamed from these: each entry
// is an IWI version 27 file, keyed by (the image's name hash, its streamed part's data hash). Layout (OpenAssetTools
// IPakTypes.h): header "KAPI", version 0x50000, size, section count; sections {type, offset, size, item count}
// (1 = index of {dataHash, nameHash, offset, size} entries, 2 = data); an entry's data is a run of 128-byte block
// headers {offset:24 | count:8, 31 commands {size:24 | compressed:8}} each followed by its commands' bytes
// (compressed 0 = stored, 1 = LZO1X, 0xCF = skip), headers 128-aligned, within 0x8000-byte chunks.

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace t6
{
// The image name hash the packs use (R_HashString, case-folded).
uint32_t IPakHashName(const char *name);

class IPak
{
  public:
    ~IPak();
    bool Open(const char *path, std::string &error);
    void Close();
    // Decompressed entry (an IWI v27 file) for the image, false if the pack does not hold it or it does not decode.
    bool Read(uint32_t nameHash, uint32_t dataHash, std::vector<uint8_t> &out, std::string &error) const;
    bool Contains(uint32_t nameHash, uint32_t dataHash) const;
    size_t entryCount() const { return m_entries.size(); }
    const std::string &path() const { return m_path; }

  private:
    struct Entry
    {
        uint64_t key; // dataHash | nameHash << 32
        uint32_t offset;
        uint32_t size;
    };
    const Entry *Find(uint32_t nameHash, uint32_t dataHash) const;
    FILE *m_file = nullptr;
    std::string m_path;
    uint32_t m_dataOffset = 0;
    std::vector<Entry> m_entries; // sorted by key
};

// IWI v27 (Black Ops II) header -> the facts the converter needs.
struct Iwi27Info
{
    uint8_t format = 0;
    uint8_t flags = 0;
    uint16_t width = 0, height = 0, depth = 0;
    float gamma = 0;
    uint32_t fileSizeForPicmip[8] = {};
};
constexpr size_t kIwi27HeaderSize = 64;
bool ParseIwi27(const uint8_t *data, size_t size, Iwi27Info &info);
// Rewrites an IWI v27 file as the version 13 file the Black Ops loader reads (same format codes and smallest-mip-first
// data; the 16 per-mip gloss bytes are dropped and the picmip sizes moved with them).
bool Iwi27ToIwi13(const std::vector<uint8_t> &in, std::vector<uint8_t> &out);
} // namespace t6
