#include "mem_userhunk.h"
#include "assertive.h"
#include <qcommon/threads.h>
#include "mem_firstfit.h"
#include "com_memory.h"
#include <qcommon/mem_track.h>
#include "q_shared.h"
#include <qcommon/common.h>
#include "mem_fixed.h"

// Portable rewrite of the decompiled user-hunk dispatcher and its default / debug schemes. Behaviour matches the
// original (page-granular commit, chaining, HF_FIXEDSIZE / HF_FROMBUFFER / HF_TRACK); addresses are pointers.

#define HUNK_PAGE 4096

HunkUser *g_DebugHunkUser;

static inline uintptr_t AlignUp(uintptr_t v, uintptr_t a) { return (v + a - 1) & ~(a - 1); }
static inline uintptr_t AlignDown(uintptr_t v, uintptr_t a) { return v & ~(a - 1); }

// ---- debug scheme: a first-fit heap in a fully committed range ---------------------------------------------------
struct DebugHunkUser
{
    HunkUser hunkUser;
    HunkUser *heap;
};

HunkUser *__cdecl Hunk_UserDebugInit(unsigned int *buffer, int size, HU_ALLOCATION_SCHEME scheme, unsigned int flags,
                                     void *scheme_specific_data, const char *name, int type)
{
    DebugHunkUser *user = (DebugHunkUser *)buffer;
    const uintptr_t heapStart = AlignUp((uintptr_t)(user + 1), 16);

    iassert(scheme == HU_SCHEME_DEBUG);
    iassert(Sys_IsMainThread());
    memset(user, 0, sizeof(*user));
    user->heap = Hunk_FirstFitInit((unsigned int *)heapStart, (unsigned int)((uintptr_t)buffer + size - heapStart),
                                   HU_SCHEME_FIRSTFIT, flags, nullptr, name, type);
    user->hunkUser.scheme = scheme;
    user->hunkUser.flags = flags;
    user->hunkUser.name = name;
    user->hunkUser.type = type;
    return &user->hunkUser;
}

void __cdecl Hunk_UserDebugReset(HunkUser *_user)
{
    Hunk_FirstFitReset(((DebugHunkUser *)_user)->heap);
}

void __cdecl Hunk_UserDebugDestroy(HunkUser *_user)
{
    iassert(_user->scheme == HU_SCHEME_DEBUG);
    iassert(Sys_IsMainThread());
    Z_VirtualFree(_user, _user->type);
}

void *__cdecl Hunk_UserDebugAlloc(HunkUser *_user, int size, int alignment)
{
    iassert(_user);
    iassert(_user->scheme == HU_SCHEME_DEBUG);
    iassert(Sys_IsMainThread());
    iassert((alignment & (alignment - 1)) == 0);
    iassert(alignment <= HUNK_PAGE);
    return Hunk_FirstFitAlloc(((DebugHunkUser *)_user)->heap, size, alignment);
}

void __cdecl Hunk_UserDebugFree(HunkUser *_user, unsigned int *ptr)
{
    iassert(_user->scheme == HU_SCHEME_DEBUG);
    iassert(Sys_IsMainThread());
    Hunk_FirstFitFree(((DebugHunkUser *)_user)->heap, ptr);
}

// ---- default scheme ----------------------------------------------------------------------------------------------
HunkUser *__cdecl Hunk_UserDefaultInit(unsigned __int8 *buffer, int size, HU_ALLOCATION_SCHEME scheme, unsigned int flags,
                                       void *scheme_specific_data, const char *name, int type)
{
    HunkUserDefault *user = (HunkUserDefault *)buffer;

    iassert(scheme == HU_SCHEME_DEFAULT);
    memset(user, 0, offsetof(HunkUserDefault, buf)); // audit:size-ok clears the header only
    user->end = buffer + size;
    user->pos = (unsigned char *)AlignUp((uintptr_t)user->buf, 32);
    // a caller's buffer is all usable; a reserved range commits its pages as allocations reach them
    user->locked = (flags & HF_FROMBUFFER) ? user->end : (unsigned char *)AlignUp((uintptr_t)user->pos, HUNK_PAGE);
    user->maxSize = size;
    user->current = user;
    user->hunkUser.scheme = scheme;
    user->hunkUser.flags = flags;
    user->hunkUser.name = name;
    user->hunkUser.type = type;
    return &user->hunkUser;
}

void __cdecl Hunk_UserDefaultReset(HunkUserDefault *_user)
{
    iassert(_user->hunkUser.scheme == HU_SCHEME_DEFAULT);
    if ( _user->next )
    {
        Hunk_UserDefaultDestroy(_user->next);
        _user->current = _user;
        _user->next = nullptr;
    }
    if ( (_user->hunkUser.flags & HF_FROMBUFFER) != 0 )
    {
        _user->pos = _user->buf;
        _user->locked = _user->end;
    }
    else
    {
        // the header's page stays committed; everything after it is given back
        unsigned char *firstPage = (unsigned char *)AlignUp((uintptr_t)_user->buf, HUNK_PAGE);
        unsigned char *usedEnd = (unsigned char *)AlignUp((uintptr_t)_user->pos, HUNK_PAGE);
        if ( usedEnd > firstPage )
            Z_VirtualDecommit((char *)firstPage, (int)(usedEnd - firstPage), _user->hunkUser.type);
        _user->pos = _user->buf;
        _user->locked = firstPage;
        memset(_user->buf, 0, firstPage - _user->buf);
    }
}

void __cdecl Hunk_UserDefaultDestroy(HunkUserDefault *_user)
{
    HunkUserDefault *current;
    HunkUserDefault *newCurrent;

    iassert(_user->hunkUser.scheme == HU_SCHEME_DEFAULT);
    if ( (_user->hunkUser.flags & HF_TRACK) != 0 )
        track_userhunk_freerange(_user->buf, _user->maxSize);
    if ( (_user->hunkUser.flags & HF_FROMBUFFER) == 0 )
    {
        for ( current = _user->next; current; current = newCurrent )
        {
            newCurrent = current->next;
            Z_VirtualFree(current, _user->hunkUser.type);
        }
        Z_VirtualFree(_user, _user->hunkUser.type);
    }
}

void *__cdecl Hunk_UserDefaultAlloc(HunkUserDefault *user, unsigned int size, int alignment, const char *name)
{
    HunkUserDefault *current;
    unsigned char *ptr;

    iassert(user);
    iassert(user->hunkUser.scheme == HU_SCHEME_DEFAULT);
    vassert(size <= (unsigned int)(user->maxSize - (int)offsetof(HunkUserDefault, buf)), "size: %d, maxSize: %d", size,
            user->maxSize - (int)offsetof(HunkUserDefault, buf));
    iassert((alignment & (alignment - 1)) == 0);
    iassert(alignment <= HUNK_PAGE);
    if ( alignment < 1 )
        alignment = 1;
    for ( current = user->current;; )
    {
        ptr = (unsigned char *)AlignUp((uintptr_t)current->pos, (uintptr_t)alignment);
        if ( ptr + size <= current->end )
            break;
        if ( (user->hunkUser.flags & (HF_FIXEDSIZE | HF_FROMBUFFER)) != 0 )
            Com_Error(ERR_FATAL, "Hunk_UserAlloc: out of memory");
        HunkUserDefault *newCurrent = (HunkUserDefault *)Hunk_UserCreate(user->maxSize, user->hunkUser.scheme, user->hunkUser.flags,
                                                                         nullptr, user->hunkUser.name, user->hunkUser.type);
        user->current = newCurrent;
        current->next = newCurrent;
        current = newCurrent;
    }
    current->pos = ptr + size;
    if ( current->pos > current->locked )
    {
        const intptr_t range = (intptr_t)(AlignDown((uintptr_t)current->pos + HUNK_PAGE, HUNK_PAGE) - (uintptr_t)current->locked);
        iassert(range > 0);
        iassert(range % HUNK_PAGE == 0);
        Z_VirtualCommit((char *)current->locked, (int)range, user->hunkUser.type);
        current->locked += range;
    }
    if ( (user->hunkUser.flags & HF_TRACK) != 0 )
        track_userhunk_alloc(size, ptr, name ? name : user->hunkUser.name, user->hunkUser.type);
    return ptr;
}

void __cdecl Hunk_UserDefaultFree(HunkUser *user, void *ptr)
{
    iassert(user->scheme == HU_SCHEME_DEFAULT);
    if ( (user->flags & HF_TRACK) != 0 )
        track_userhunk_free(ptr);
}

// ---- dispatch ----------------------------------------------------------------------------------------------------
static HunkUser *DefaultInit(void *b, int s, HU_ALLOCATION_SCHEME sc, unsigned int f, void *d, const char *n, int t) { return Hunk_UserDefaultInit((unsigned __int8 *)b, s, sc, f, d, n, t); }
static void DefaultReset(HunkUser *u) { Hunk_UserDefaultReset((HunkUserDefault *)u); }
static void DefaultDestroy(HunkUser *u) { Hunk_UserDefaultDestroy((HunkUserDefault *)u); }
static void *DefaultAlloc(HunkUser *u, int s, int a, const char *n) { return Hunk_UserDefaultAlloc((HunkUserDefault *)u, (unsigned int)s, a, n); }
static HunkUser *DebugInit(void *b, int s, HU_ALLOCATION_SCHEME sc, unsigned int f, void *d, const char *n, int t) { return Hunk_UserDebugInit((unsigned int *)b, s, sc, f, d, n, t); }
static void *DebugAlloc(HunkUser *u, int s, int a, const char *) { return Hunk_UserDebugAlloc(u, s, a); }
static void DebugFree(HunkUser *u, void *p) { Hunk_UserDebugFree(u, (unsigned int *)p); }
static HunkUser *FirstFitInit(void *b, int s, HU_ALLOCATION_SCHEME sc, unsigned int f, void *d, const char *n, int t) { return Hunk_FirstFitInit((unsigned int *)b, (unsigned int)s, sc, f, d, n, t); }
static void *FirstFitAlloc(HunkUser *u, int s, int a, const char *) { return Hunk_FirstFitAlloc(u, s, a); }
static void FirstFitFree(HunkUser *u, void *p) { Hunk_FirstFitFree(u, p); }
static HunkUser *FixedInit(void *b, int s, HU_ALLOCATION_SCHEME sc, unsigned int f, void *d, const char *n, int t) { return Hunk_FixedInit(b, (unsigned int)s, sc, f, (int *)d, n, t); }
static void *FixedAlloc(HunkUser *u, int, int, const char *) { return Hunk_FixedAlloc(u); }
static void FixedFree(HunkUser *u, void *p) { Hunk_FixedFree(u, (char *)p); }

struct ALLOCATION_SCHEME_FUNCTIONS
{
    HunkUser *(__cdecl *Init)(void *, int, HU_ALLOCATION_SCHEME, unsigned int, void *, const char *, int);
    void(__cdecl *Reset)(HunkUser *);
    void(__cdecl *Destroy)(HunkUser *);
    void *(__cdecl *Alloc)(HunkUser *, int, int, const char *);
    void(__cdecl *Free)(HunkUser *, void *);
};

static const ALLOCATION_SCHEME_FUNCTIONS g_HunkUserAllocationSchemeMap[HU_SCHEME_COUNT] = {
    { DefaultInit, DefaultReset, DefaultDestroy, DefaultAlloc, Hunk_UserDefaultFree },
    { DebugInit, Hunk_UserDebugReset, Hunk_UserDebugDestroy, DebugAlloc, DebugFree },
    { FirstFitInit, Hunk_FirstFitReset, Hunk_FirstFitDestroy, FirstFitAlloc, FirstFitFree },
    { FixedInit, Hunk_FixedReset, Hunk_FixedDestroy, FixedAlloc, FixedFree },
};

void __cdecl Hunk_UserStartup()
{
    iassert(!g_DebugHunkUser);
    // The retail hunk was 0x1700000 bytes, filled almost completely by the script debugger's lookup tables (opcode, source
    // position, source buffer and archived-string records) in their 32-bit sizes. The native records are 16, 8 and 40 bytes where
    // the 32-bit ones were 12, 8 and 24, and the hunk ran dry on the zombies maps (the next allocation returned null and its
    // memset faulted). It is address space that is only touched as it is used, so it is sized for the native records.
    g_DebugHunkUser = Hunk_UserCreate(0x3000000, HU_SCHEME_DEBUG, 0, 0, "Hunk_InitDebugMemory", 0);
}

void __cdecl Hunk_UserShutdown()
{
    iassert(g_DebugHunkUser);
    Hunk_UserDestroy(g_DebugHunkUser);
    g_DebugHunkUser = nullptr;
}

HunkUser *__cdecl Hunk_UserCreateFromBuffer(void *buffer, int size, HU_ALLOCATION_SCHEME scheme, unsigned int flags,
                                            void *scheme_specific_data, const char *name, int type)
{
    iassert(scheme != HU_SCHEME_DEBUG);
    return g_HunkUserAllocationSchemeMap[scheme].Init(buffer, size, scheme, flags | HF_FROMBUFFER, scheme_specific_data, name, type);
}

HunkUser *__cdecl Hunk_UserCreate(int size, HU_ALLOCATION_SCHEME scheme, unsigned int flags, void *scheme_specific_data,
                                  const char *name, int type)
{
    char *buffer;

    iassert((flags & HF_FROMBUFFER) == 0);
    iassert((unsigned int)scheme < HU_SCHEME_FIRSTFIT);
    iassert(size % HUNK_PAGE == 0);
    buffer = (char *)Z_VirtualReserve(size);
    if ( scheme == HU_SCHEME_DEBUG )
    {
        Z_VirtualCommit(buffer, size, type);
        return g_HunkUserAllocationSchemeMap[HU_SCHEME_DEBUG].Init(buffer, size, HU_SCHEME_DEBUG, flags | HF_FROMBUFFER,
                                                                   scheme_specific_data, name, type);
    }
    Z_VirtualCommit(buffer, (int)sizeof(HunkUserDefault), type);
    return g_HunkUserAllocationSchemeMap[scheme].Init(buffer, size, scheme, flags, scheme_specific_data, name, type);
}

void *__cdecl Hunk_UserAlloc(HunkUser *user, int size, int alignment, const char *name)
{
    return g_HunkUserAllocationSchemeMap[user->scheme].Alloc(user, size, alignment, name);
}

void __cdecl Hunk_UserFree(HunkUser *user, void *ptr)
{
    g_HunkUserAllocationSchemeMap[user->scheme].Free(user, ptr);
}

void __cdecl Hunk_UserReset(HunkUser *user)
{
    g_HunkUserAllocationSchemeMap[user->scheme].Reset(user);
}

void __cdecl Hunk_UserDestroy(HunkUser *user)
{
    g_HunkUserAllocationSchemeMap[user->scheme].Destroy(user);
}

void __cdecl Hunk_UserSetPos(HunkUser *_user, unsigned char *pos)
{
    iassert(_user->scheme == HU_SCHEME_DEFAULT);
    HunkUserDefault *user = (HunkUserDefault *)_user;
    iassert((user->hunkUser.flags & HF_FIXEDSIZE) != 0);
    iassert(pos >= user->buf);
    iassert(pos <= user->pos);
    user->pos = pos;
}

char *__cdecl Hunk_CopyString(HunkUser *user, const char *in)
{
    const size_t len = strlen(in) + 1;
    char *out = (char *)Hunk_UserAlloc(user, (int)len, 1, nullptr);
    memcpy(out, in, len);
    return out;
}
