#pragma once

// User hunks: growable / fixed-size arenas with pluggable allocation schemes (default bump allocator, debug,
// first-fit heap, fixed-size blocks). Portable rewrite of the decompiled originals: same behaviour and API, but
// every header field that holds an address is pointer-typed, so the arenas work on 64-bit targets.

#include <stddef.h>
#include <stdint.h>

#define HF_FROMBUFFER 2
#define HF_FIXEDSIZE 4
#define HF_TRACK 8

enum HU_ALLOCATION_SCHEME : __int32
{
    HU_SCHEME_DEFAULT = 0x0,
    HU_SCHEME_DEBUG = 0x1,
    HU_SCHEME_FIRSTFIT = 0x2,
    HU_SCHEME_FIXED = 0x3,
    HU_SCHEME_COUNT = 0x4,
};

struct HunkUser
{
    HU_ALLOCATION_SCHEME scheme;
    unsigned int flags;
    const char *name;
    int type;
};

// The default scheme: a bump allocator over a reserved range that commits pages as it grows and chains a new
// range when one fills (unless HF_FIXEDSIZE / HF_FROMBUFFER).
struct HunkUserDefault
{
    HunkUser hunkUser;
    HunkUserDefault *current;
    HunkUserDefault *next;
    int maxSize;
    unsigned char *end;    // one past the range
    unsigned char *pos;    // next free byte
    unsigned char *locked; // one past the committed pages
    alignas(16) unsigned char buf[1];
};

HunkUser *__cdecl Hunk_UserDebugInit(unsigned int *buffer, int size, HU_ALLOCATION_SCHEME scheme, unsigned int flags,
                                     void *scheme_specific_data, const char *name, int type);
void __cdecl Hunk_UserDebugReset(HunkUser *_user);
void __cdecl Hunk_UserDebugDestroy(HunkUser *_user);
void *__cdecl Hunk_UserDebugAlloc(HunkUser *_user, int size, int alignment);
void __cdecl Hunk_UserDebugFree(HunkUser *_user, unsigned int *ptr);
HunkUser *__cdecl Hunk_UserDefaultInit(unsigned __int8 *buffer, int size, HU_ALLOCATION_SCHEME scheme, unsigned int flags,
                                       void *scheme_specific_data, const char *name, int type);
void __cdecl Hunk_UserDefaultReset(HunkUserDefault *_user);
void __cdecl Hunk_UserDefaultDestroy(HunkUserDefault *_user);
void *__cdecl Hunk_UserDefaultAlloc(HunkUserDefault *_user, unsigned int size, int alignment, const char *name);
void __cdecl Hunk_UserDefaultFree(HunkUser *user, void *ptr);
void __cdecl Hunk_UserStartup();
void __cdecl Hunk_UserShutdown();
HunkUser *__cdecl Hunk_UserCreateFromBuffer(void *buffer, int size, HU_ALLOCATION_SCHEME scheme, unsigned int flags,
                                            void *scheme_specific_data, const char *name, int type);
HunkUser *__cdecl Hunk_UserCreate(int size, HU_ALLOCATION_SCHEME scheme, unsigned int flags, void *scheme_specific_data,
                                  const char *name, int type);
void *__cdecl Hunk_UserAlloc(HunkUser *user, int size, int alignment, const char *name);
void __cdecl Hunk_UserFree(HunkUser *user, void *ptr);
void __cdecl Hunk_UserReset(HunkUser *user);
void __cdecl Hunk_UserDestroy(HunkUser *user);
void __cdecl Hunk_UserSetPos(HunkUser *_user, unsigned char *pos);
char *__cdecl Hunk_CopyString(HunkUser *user, const char *in);

extern HunkUser *g_DebugHunkUser;
