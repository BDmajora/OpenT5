#pragma once
#include "mem_userhunk.h"

// Fixed-size block pool over a caller-provided buffer: scheme_specific_data points at the block size (a power of two).
struct _fixed_heapnode
{
    _fixed_heapnode *next;
};

struct FixedHunkUser
{
    HunkUser hunkUser;
    intptr_t size;
    intptr_t blockSize;
    _fixed_heapnode *freeBlocks;
};

HunkUser *__cdecl Hunk_FixedInit(void *buffer, unsigned int size, HU_ALLOCATION_SCHEME scheme, unsigned int flags,
                                 int *scheme_specific_data, const char *name, int type);
void __cdecl Hunk_FixedReset(HunkUser *_user);
void __cdecl Hunk_FixedDestroy(HunkUser *_user);
void *__cdecl Hunk_FixedAlloc(HunkUser *_user);
void __cdecl Hunk_FixedFree(HunkUser *_user, char *ptr);
