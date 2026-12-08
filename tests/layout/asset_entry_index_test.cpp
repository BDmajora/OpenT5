// Asset registry links are indices into the entry pool (src/database/db_registry.h).
// The exe stored (byte offset >> 4), which equals the index only for its 16-byte pool entries. Entries are larger on a
// 64-bit build, so every hash and override link written that way pointed at another entry.
#include <database/db_registry.h>

#include <cstdio>
#include <cstdlib>

static void Check(bool ok, const char *what)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", what);
        std::exit(1);
    }
}

static XAssetEntryPoolEntry pool[2048];

int main()
{
    // The reproduction: with this build's entry size the legacy arithmetic disagrees with the index.
    Check(sizeof(XAssetEntryPoolEntry) != 16, "pool entries are not the exe's 16 bytes on this build (legacy formula is wrong here)");
    unsigned wrongLegacy = 0;
    for (unsigned i = 0; i < 2048; ++i)
    {
        const unsigned legacy = (unsigned)(((char *)&pool[i].entry - (char *)pool) >> 4);
        wrongLegacy += legacy != i;
        Check(DB_AssetEntryPoolIndex(pool, &pool[i].entry) == i, "DB_AssetEntryPoolIndex returns the element index");
        Check(&pool[DB_AssetEntryPoolIndex(pool, &pool[i].entry)].entry == &pool[i].entry, "the index reads back the same entry");
    }
    Check(wrongLegacy > 0, "the legacy byte-offset formula returns wrong indices");
    std::printf("PASS: asset entry pool index (sizeof entry %zu: legacy formula wrong for %u of 2048 entries)\n",
                sizeof(XAssetEntryPoolEntry), wrongLegacy);
    return 0;
}
