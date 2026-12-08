#include "mem_fixed.h"
#include "assertive.h"

// Portable rewrite of the decompiled fixed-size block pool: a singly linked free list of equal blocks.

static inline FixedHunkUser *Fixed(HunkUser *user) { return (FixedHunkUser *)user; }

static inline uintptr_t Fixed_Start(FixedHunkUser *hunk) { return ((uintptr_t)(hunk + 1) + 15) & ~(uintptr_t)15; }

HunkUser *__cdecl Hunk_FixedInit(void *buffer, unsigned int size, HU_ALLOCATION_SCHEME scheme, unsigned int flags,
                                 int *scheme_specific_data, const char *name, int type)
{
    FixedHunkUser *hunk = (FixedHunkUser *)buffer;
    const int blockSize = *scheme_specific_data;

    iassert((flags & HF_FROMBUFFER) != 0);
    iassert(size > sizeof(FixedHunkUser) + sizeof(_fixed_heapnode));
    vassert(blockSize == (blockSize & -blockSize), "%s", "scheme_data->block_size is a power of two");
    hunk->hunkUser.scheme = scheme;
    hunk->hunkUser.flags = flags;
    hunk->hunkUser.name = name;
    hunk->hunkUser.type = type;
    hunk->size = size;
    hunk->blockSize = blockSize < (int)sizeof(_fixed_heapnode) ? (intptr_t)sizeof(_fixed_heapnode) : blockSize;
    Hunk_FixedReset(&hunk->hunkUser);
    return &hunk->hunkUser;
}

void __cdecl Hunk_FixedReset(HunkUser *_user)
{
    FixedHunkUser *hunk = Fixed(_user);
    const uintptr_t start = Fixed_Start(hunk);
    const uintptr_t end = (uintptr_t)hunk + hunk->size;
    _fixed_heapnode **link = &hunk->freeBlocks;

    for ( uintptr_t p = start; p + hunk->blockSize <= end; p += hunk->blockSize )
    {
        *link = (_fixed_heapnode *)p;
        link = &(*link)->next;
    }
    *link = nullptr;
}

void __cdecl Hunk_FixedDestroy(HunkUser *_user)
{
    FixedHunkUser *hunk = Fixed(_user);
    hunk->hunkUser.scheme = HU_SCHEME_DEFAULT;
    hunk->hunkUser.flags = 0;
    hunk->hunkUser.name = nullptr;
    hunk->hunkUser.type = 0;
    hunk->size = 0;
    hunk->blockSize = 0;
    hunk->freeBlocks = nullptr;
}

void *__cdecl Hunk_FixedAlloc(HunkUser *_user)
{
    FixedHunkUser *hunk = Fixed(_user);
    _fixed_heapnode *block = hunk->freeBlocks;
    if ( block )
        hunk->freeBlocks = block->next;
    return block;
}

void __cdecl Hunk_FixedFree(HunkUser *_user, char *ptr)
{
    FixedHunkUser *hunk = Fixed(_user);
    if ( !ptr )
        return;
    if ( ptr <= (char *)hunk || ptr >= (char *)hunk + hunk->size )
    {
        vassert(0, "%s", "invalid pointer passed into fixed free");
        return;
    }
    ((_fixed_heapnode *)ptr)->next = hunk->freeBlocks;
    hunk->freeBlocks = (_fixed_heapnode *)ptr;
}
