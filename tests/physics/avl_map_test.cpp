// generic AVL map test (64-bit port): drives the real phys_generic_avl_map.cpp (the map the movers, convex hulls and
// character-controller database use) against std::map with many keys, including keys above 32 bits. Regression for
// generic_avl_map_add/generic_avl_map_destroy being declared but never defined, which left the engine unlinkable.
#include <physics/phys_local.h>
#include <physics/phys_collision.h>
#include <physics/phys_gjk.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <vector>

// ---- engine services the map's allocator uses (the physics memory manager), backed by the C heap -----------------
static int g_liveBlocks;

char *__cdecl PMM_ALLOC(unsigned int size, unsigned int alignment)
{
    ++g_liveBlocks;
    return (char *)aligned_alloc(alignment < sizeof(void *) ? sizeof(void *) : alignment, (size + alignment - 1) / alignment * alignment);
}

void __cdecl PMM_FREE(unsigned __int8 *ptr, unsigned int, unsigned int)
{
    --g_liveBlocks;
    free(ptr);
}

void __cdecl PMM_VALIDATE(char *, unsigned int, unsigned int) {}

bool Assert_MyHandler(const char *filename, int line, int, const char *fmt, ...)
{
    fprintf(stderr, "assert at %s:%d: %s\n", filename, line, fmt ? fmt : "");
    exit(2);
}

// ------------------------------------------------------------------------------------------------------------------
typedef phys_inplace_avl_tree<uintptr_t, generic_avl_map_node_t, generic_avl_map_node_t> AvlMap;

static void Check(bool ok, const char *what)
{
    if (!ok)
    {
        fprintf(stderr, "FAIL: %s\n", what);
        exit(1);
    }
}

// Height of the tree below `node`; also verifies ordering and the stored balance factors.
static int Verify(const generic_avl_map_node_t *node, uintptr_t low, uintptr_t high, bool hasLow, bool hasHigh, size_t *count)
{
    if (!node)
        return 0;
    Check(!hasLow || node->m_avl_key > low, "in-order keys increase (left bound)");
    Check(!hasHigh || node->m_avl_key < high, "in-order keys increase (right bound)");
    ++*count;
    const int left = Verify(node->m_avl_tree_node.m_left, low, node->m_avl_key, hasLow, true, count);
    const int right = Verify(node->m_avl_tree_node.m_right, node->m_avl_key, high, true, hasHigh, count);
    Check(right - left == node->m_avl_tree_node.m_balance, "stored balance equals the height difference");
    Check(right - left >= -1 && right - left <= 1, "the tree stays balanced");
    return 1 + (left > right ? left : right);
}

int main()
{
    AvlMap map;
    std::map<uintptr_t, void *> reference;
    unsigned long long state = 0x9E3779B97F4A7C15ull;
    auto next = [&state]() { state = state * 6364136223846793005ull + 1442695040888963407ull; return state >> 11; };

    // Keys cover the full pointer width: entity addresses on a 64-bit host do not fit 32 bits.
    for (int round = 0; round < 6000; ++round)
    {
        const uintptr_t key = (uintptr_t)(next() & 0x3FFF) * 0x100000001ull; // plenty of collisions in the low range
        void *data = (void *)(uintptr_t)(round + 1);
        if (reference.count(key))
        {
            void *removed = generic_avl_map_destroy(&map, key);
            Check(removed == reference[key], "destroy returns the data that was added");
            reference.erase(key);
            Check(map.find(key) == nullptr, "a destroyed key is gone");
        }
        else
        {
            generic_avl_map_node_t *node = generic_avl_map_add(&map, data, key);
            Check(node && node->m_data == data && node->m_avl_key == key, "add returns the node holding the data and key");
            Check(map.find(key) == node, "find locates the added node");
            reference[key] = data;
        }
        if (round % 256 == 0)
        {
            size_t count = 0;
            Verify(map.m_tree_root, 0, 0, false, false, &count);
            Check(count == reference.size(), "the tree holds exactly the live keys");
        }
    }

    size_t count = 0;
    Verify(map.m_tree_root, 0, 0, false, false, &count);
    Check(count == reference.size() && g_liveBlocks == (int)reference.size(), "live nodes match the live keys (no leaks)");
    Check(generic_avl_map_destroy(&map, 0x123456789ABCull) == nullptr, "destroying an absent key returns null");

    for (auto &entry : reference)
        Check(generic_avl_map_destroy(&map, entry.first) == entry.second, "teardown returns each stored pointer");
    Check(map.m_tree_root == nullptr && g_liveBlocks == 0, "an emptied map owns nothing");
    printf("PASS: generic AVL map, %zu keys alive at the end of the run, all 64-bit keys balanced and freed\n", reference.size());
    return 0;
}
