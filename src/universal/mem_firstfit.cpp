#include "mem_firstfit.h"
#include "assertive.h"
#include <win32/win_common.h>

// Portable rewrite of the decompiled first-fit heap (same policy: first fit, split when more than 1 KB would be
// left over, address-ordered free list coalesced on free; the last block is never handed out whole).

#define FIRSTFIT_ALLOCATED ((_firstfit_heapnode *)(intptr_t)0xDEADBEEF)
#define FIRSTFIT_MIN_SPLIT 1024

static inline FirstFitHunkUser *FirstFit(HunkUser *user) { return (FirstFitHunkUser *)user; }

static inline uintptr_t FirstFit_HeapStart(FirstFitHunkUser *hunk)
{
    return ((uintptr_t)(hunk + 1) + 15) & ~(uintptr_t)15;
}

HunkUser *__cdecl Hunk_FirstFitInit(unsigned int *buffer, unsigned int size, HU_ALLOCATION_SCHEME scheme, unsigned int flags,
                                    void *scheme_specific_data, const char *name, int type)
{
    FirstFitHunkUser *hunk = (FirstFitHunkUser *)buffer;

    iassert((flags & HF_FROMBUFFER) != 0);
    iassert(size > sizeof(FirstFitHunkUser) + 2 * sizeof(_firstfit_heapnode));
    hunk->hunkUser.scheme = scheme;
    hunk->hunkUser.flags = flags;
    hunk->hunkUser.name = name;
    hunk->hunkUser.type = type;
    hunk->size = size;
    hunk->reserved = -1;
    Hunk_FirstFitReset(&hunk->hunkUser);
    return &hunk->hunkUser;
}

void __cdecl Hunk_FirstFitReset(HunkUser *_user)
{
    FirstFitHunkUser *hunk = FirstFit(_user);
    const uintptr_t start = FirstFit_HeapStart(hunk);

    hunk->freeBlocks = (_firstfit_heapnode *)start;
    hunk->freeBlocks->next = nullptr;
    hunk->freeBlocks->size = (intptr_t)((uintptr_t)hunk + hunk->size - start);
    hunk->used = (intptr_t)(start - (uintptr_t)hunk);
}

void __cdecl Hunk_FirstFitDestroy(HunkUser *_user)
{
    FirstFitHunkUser *hunk = FirstFit(_user);
    hunk->hunkUser.scheme = HU_SCHEME_DEFAULT;
    hunk->hunkUser.flags = 0;
    hunk->hunkUser.name = nullptr;
    hunk->hunkUser.type = 0;
    hunk->size = 0;
    hunk->freeBlocks = nullptr;
    hunk->reserved = 0;
    hunk->used = 0;
}

void *__cdecl Hunk_FirstFitAlloc(HunkUser *_user, int size, int alignment)
{
    FirstFitHunkUser *hunk = FirstFit(_user);
    _firstfit_heapnode *block;
    _firstfit_heapnode *last = nullptr;
    uintptr_t userPtr = 0;
    intptr_t blockSize = 0;

    iassert(alignment > 0 && (alignment & (alignment - 1)) == 0);
    if ( alignment < (int)sizeof(void *) )
        alignment = sizeof(void *);
    Sys_EnterCriticalSection(CRITSECT_MEMFIRSTFIT);
    for ( block = hunk->freeBlocks; block; last = block, block = block->next )
    {
        // header, then a back pointer to it right in front of the (aligned) user pointer
        userPtr = ((uintptr_t)block + sizeof(_firstfit_heapnode) + sizeof(void *) + alignment - 1) & ~(uintptr_t)(alignment - 1);
        blockSize = (intptr_t)(userPtr - (uintptr_t)block) + size;
        blockSize = (blockSize + (intptr_t)sizeof(void *) - 1) & ~(intptr_t)(sizeof(void *) - 1);
        if ( block->size >= blockSize )
            break;
    }
    if ( !block || (!block->next && block->size - blockSize <= FIRSTFIT_MIN_SPLIT) )
    {
        Sys_LeaveCriticalSection(CRITSECT_MEMFIRSTFIT);
        return nullptr;
    }
    if ( block->size - blockSize > FIRSTFIT_MIN_SPLIT )
    {
        _firstfit_heapnode *rest = (_firstfit_heapnode *)((char *)block + blockSize);
        rest->next = block->next;
        rest->size = block->size - blockSize;
        block->next = rest;
        block->size = blockSize;
    }
    if ( last )
        last->next = block->next;
    else
        hunk->freeBlocks = block->next;
    block->next = FIRSTFIT_ALLOCATED;
    ((_firstfit_heapnode **)userPtr)[-1] = block;
    hunk->used += block->size;
    Sys_LeaveCriticalSection(CRITSECT_MEMFIRSTFIT);
    return (void *)userPtr;
}

void __cdecl Hunk_FirstFitFree(HunkUser *_user, void *ptr)
{
    FirstFitHunkUser *hunk = FirstFit(_user);
    _firstfit_heapnode *block;
    _firstfit_heapnode *scan;
    _firstfit_heapnode *last = nullptr;

    if ( !ptr )
        return;
    Sys_EnterCriticalSection(CRITSECT_MEMFIRSTFIT);
    block = ((_firstfit_heapnode **)ptr)[-1];
    if ( (uintptr_t)block < (uintptr_t)hunk || (uintptr_t)block >= (uintptr_t)hunk + hunk->size || block->next != FIRSTFIT_ALLOCATED )
    {
        vassert(0, "%s", "buffer overrun or underrun or illegal ptr detected");
        Sys_LeaveCriticalSection(CRITSECT_MEMFIRSTFIT);
        return;
    }
    hunk->used -= block->size;
    iassert(hunk->freeBlocks != nullptr);
    for ( scan = hunk->freeBlocks; scan; last = scan, scan = scan->next )
    {
        if ( scan > block )
            break;
    }
    if ( !scan )
    {
        vassert(0, "%s", "invalid pointer passed into first fit free");
        Sys_LeaveCriticalSection(CRITSECT_MEMFIRSTFIT);
        return;
    }
    block->next = scan;
    if ( last )
        last->next = block;
    else
        hunk->freeBlocks = block;
    if ( last && (_firstfit_heapnode *)((char *)last + last->size) == block )
    {
        last->size += block->size;
        last->next = block->next;
        block = last;
    }
    if ( block->next && (_firstfit_heapnode *)((char *)block + block->size) == block->next )
    {
        block->size += block->next->size;
        block->next = block->next->next;
    }
    Sys_LeaveCriticalSection(CRITSECT_MEMFIRSTFIT);
}
