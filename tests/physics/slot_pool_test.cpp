// Regression test for the physics slot allocator (src/physics/phys_mem_new.cpp). Original synthetic checks.
//
// Every slot of a pool ends with a trailer (phys_slot_pool::extra_info: the owning pool and the allocation owner, two
// pointers). The decompile sized slots as caller size + 8, the 32-bit trailer; natively the trailer is 16 bytes, so it was
// laid over the last 8 bytes of the stored object. Writing the object then destroyed the trailer and the next PMM_VALIDATE /
// PMM_FREE reported "slot does not belong to this slot_pool" (the first frame of the native client's player movement).
#include "physics/phys_mem_new.h"

#include <cstdio>
#include <cstring>
#include <set>
#include <vector>

static int g_failures = 0, g_checks = 0, g_assertions = 0;
#define CHECK(cond)                                                                                  \
    do {                                                                                             \
        ++g_checks;                                                                                  \
        if (!(cond)) { ++g_failures; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); }   \
    } while (0)

// the tl assertion hook the allocator reports through: count instead of breaking
char __cdecl _tlAssert(const char *, int, const char *, const char *)
{
    ++g_assertions;
    return false; // do not __debugbreak
}

alignas(64) static unsigned char s_arena[4 << 20];

int main()
{
    phys_memory_manager_init(s_arena, (int)sizeof(s_arena));

    struct Case { unsigned size, align; };
    const Case cases[] = {{16, 16}, {52, 4}, {56, 4}, {64, 16}, {144, 4}, {176, 4}, {184, 4}, {192, 16}, {200, 4}, {1000, 4}};

    for (const Case &c : cases)
    {
        std::vector<unsigned char *> slots;
        std::set<unsigned char *> seen;
        for (int i = 0; i < 40; ++i)
        {
            unsigned char *p = (unsigned char *)PMM_ALLOC(c.size, c.align);
            CHECK(p != nullptr);
            if (!p)
                continue;
            CHECK(((uintptr_t)p & 7) == 0);                 // pointer-aligned: the trailer is updated with interlocked pointer ops
            CHECK(c.align < 16 || ((uintptr_t)p & 15) == 0); // an explicit 16-byte request is honoured
            CHECK(seen.insert(p).second);                    // no slot is handed out twice
            memset(p, 0xA5 + i, c.size);                     // the caller fills its WHOLE object
            slots.push_back(p);
        }
        // objects do not overlap one another
        for (size_t i = 0; i + 1 < slots.size(); ++i)
            for (size_t j = i + 1; j < slots.size(); ++j)
                CHECK(slots[i] + c.size <= slots[j] || slots[j] + c.size <= slots[i]);
        // the objects kept their contents (the trailers sit behind them, not over them)
        for (size_t i = 0; i < slots.size(); ++i)
            for (unsigned b = 0; b < c.size; ++b)
                if (slots[i][b] != (unsigned char)(0xA5 + (int)i)) { CHECK(false); break; }
        // the trailers are intact: validation passes and the slots can be freed
        const int before = g_assertions;
        for (unsigned char *p : slots)
            PMM_VALIDATE((char *)p, c.size, c.align);
        CHECK(g_assertions == before);
        for (unsigned char *p : slots)
            PMM_FREE(p, c.size, c.align);
        CHECK(g_assertions == before);
        // freed slots are reusable
        unsigned char *again = (unsigned char *)PMM_ALLOC(c.size, c.align);
        CHECK(again != nullptr && seen.count(again) == 1);
        PMM_FREE(again, c.size, c.align);
    }

    std::printf("%d checks, %d failures, %d allocator assertions\n", g_checks, g_failures, g_assertions);
    return (g_failures || g_assertions) ? 1 : 0;
}
