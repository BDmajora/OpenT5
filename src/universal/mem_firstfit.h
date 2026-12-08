#pragma once
#include "mem_userhunk.h"

// First-fit heap over a caller-provided buffer (HF_FROMBUFFER). Free blocks form an address-ordered list and are
// coalesced on free; each allocation keeps its block header in front of the returned pointer.
struct _firstfit_heapnode
{
    _firstfit_heapnode *next; // free: next free block; allocated: FIRSTFIT_ALLOCATED
    intptr_t size;            // bytes of the block including this header
};

struct FirstFitHunkUser
{
    HunkUser hunkUser;
    intptr_t size;                  // bytes of the whole buffer
    _firstfit_heapnode *freeBlocks; // address-ordered
    intptr_t reserved;
    intptr_t used;                  // header + allocated blocks
};

HunkUser *__cdecl Hunk_FirstFitInit(unsigned int *buffer, unsigned int size, HU_ALLOCATION_SCHEME scheme, unsigned int flags,
                                    void *scheme_specific_data, const char *name, int type);
void __cdecl Hunk_FirstFitReset(HunkUser *_user);
void __cdecl Hunk_FirstFitDestroy(HunkUser *_user);
void *__cdecl Hunk_FirstFitAlloc(HunkUser *_user, int size, int alignment);
void __cdecl Hunk_FirstFitFree(HunkUser *_user, void *ptr);
