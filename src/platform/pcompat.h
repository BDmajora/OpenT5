// pcompat.h - compiler / ABI portability for the decompiled engine.
//
// Force-included into every translation unit (MSVC: /FI, clang/gcc: -include), so no file has to include it.
// On MSVC for Win32 it changes nothing: every definition below is guarded by !defined(_MSC_VER) or adds a name
// MSVC does not have. Everywhere else it supplies, in this order:
//   1. MSVC keywords and builtins (__cdecl, __int64, __declspec(...), __debugbreak, __forceinline, ...)
//   2. the Hex-Rays helper types/macros the decompile still uses (_DWORD, LOBYTE, HIDWORD, __PAIR64__, ...)
//   3. MS CRT names (_stricmp, _snprintf, _vsnprintf, _itoa, ...) mapped to ISO/POSIX ones
//   4. the Win32 type names game code still uses (DWORD, HANDLE, BOOL, ...) - src/platform/win_types.h
// New code should not use any of these; they exist so the decompile compiles unchanged while it is cleaned up.
#pragma once

#if defined(__cplusplus)
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <cstdarg>
#include <cctype>
#include <cmath>
#include <cfloat>
#include <climits>
#else
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdarg.h>
#include <ctype.h>
#include <math.h>
#include <float.h>
#include <limits.h>
#endif

// ---------------------------------------------------------------------------------------------------------------
// Platform identification. Exactly one PLAT_* is 1.
// ---------------------------------------------------------------------------------------------------------------
#if defined(_WIN32)
#define PLAT_WINDOWS 1
#elif defined(__SWITCH__)
#define PLAT_SWITCH 1
#elif defined(__PROSPERO__) || defined(__ORBIS__) || defined(PS5)
#define PLAT_PS5 1
#elif defined(__APPLE__)
#define PLAT_MACOS 1
#elif defined(__linux__)
#define PLAT_LINUX 1
#else
#define PLAT_UNKNOWN 1
#endif

#if !defined(PLAT_WINDOWS)
#define PLAT_POSIX 1
#endif

#if defined(_M_X64) || defined(__x86_64__) || defined(__aarch64__) || defined(_M_ARM64) || defined(__LP64__)
#define PLAT_64BIT 1
#else
#error "BO1Zombies targets 64-bit platforms only (x86-64, ARM64)"
#endif

#if defined(_M_X64) || defined(__x86_64__)
#define PLAT_X86 1
#elif defined(__aarch64__) || defined(_M_ARM64)
#define PLAT_ARM 1
#endif

// ---------------------------------------------------------------------------------------------------------------
// 1. MSVC keywords and builtins
// ---------------------------------------------------------------------------------------------------------------
#if !defined(_MSC_VER)

// Calling conventions only mean something on 32-bit x86, which is not a target; they are dropped.
#define __cdecl
#define __stdcall
#define __fastcall
#define __thiscall
#define __clrcall
#define __vectorcall
#define _cdecl
#define _stdcall
#define _fastcall
#define __pascal
#define WINAPI
#define APIENTRY
#define CALLBACK
#define __ptr32
#define __ptr64
#define __unaligned
#define __w64
#define __restrict__ __restrict

#define __int8 char
#define __int16 short
#define __int32 int
#define __int64 long long

#define __forceinline inline __attribute__((always_inline))
#define __inline inline
#define __noop(...) ((void)0)
#define __assume(e) ((void)0)

// __declspec(x) -> PCOMPAT_DECLSPEC_x. Each form the code uses has a definition; an unknown one is a compile
// error naming it, so it gets a definition instead of being dropped silently.
#define __declspec(x) PCOMPAT_DECLSPEC_##x
#define _declspec(x) PCOMPAT_DECLSPEC_##x
#define PCOMPAT_DECLSPEC_align(n) __attribute__((aligned(n)))
#define PCOMPAT_DECLSPEC_noinline __attribute__((noinline))
#define PCOMPAT_DECLSPEC_noreturn __attribute__((noreturn))
#define PCOMPAT_DECLSPEC_nothrow
#define PCOMPAT_DECLSPEC_novtable
#define PCOMPAT_DECLSPEC_selectany __attribute__((weak))
#define PCOMPAT_DECLSPEC_thread thread_local
#define PCOMPAT_DECLSPEC_dllexport __attribute__((visibility("default")))
#define PCOMPAT_DECLSPEC_dllimport
#define PCOMPAT_DECLSPEC_naked __attribute__((naked))
#define PCOMPAT_DECLSPEC_restrict
#define PCOMPAT_DECLSPEC_noalias
#define PCOMPAT_DECLSPEC_deprecated __attribute__((deprecated))

#if defined(__clang__)
#define __debugbreak() __builtin_debugtrap()
#elif defined(PLAT_X86)
#define __debugbreak() __asm__ volatile("int3")
#elif defined(PLAT_ARM)
#define __debugbreak() __asm__ volatile("brk #0xf000")
#else
#define __debugbreak() __builtin_trap()
#endif

#ifndef _countof
#if defined(__cplusplus)
template <typename T, size_t N> char (&pcompat_countof_helper(T (&)[N]))[N];
#define _countof(a) (sizeof(pcompat_countof_helper(a)))
#else
#define _countof(a) (sizeof(a) / sizeof((a)[0]))
#endif
#endif

#define _alloca __builtin_alloca
#ifndef alloca
#define alloca __builtin_alloca
#endif

#define _ReturnAddress() __builtin_return_address(0)
#define _AddressOfReturnAddress() ((void *)((char *)__builtin_frame_address(0) + sizeof(void *)))

// SAL annotations
#define _In_
#define _In_opt_
#define _Out_
#define _Out_opt_
#define _Inout_
#define _Inout_opt_
#define _In_z_
#define _Printf_format_string_
#define _Check_return_
#define _Success_(x)






#endif // !_MSC_VER

// MSVC intrinsics that are plain arithmetic (rotates, bit scans, byte swaps). The atomic Interlocked* family is
// in src/platform/patomic.h, the x86 SIMD intrinsics in src/platform/psimd.h.
#if !defined(_MSC_VER)
#if defined(__cplusplus)
extern "C++" {
static inline unsigned int _rotl(unsigned int v, int s) { s &= 31; return s ? (v << s) | (v >> (32 - s)) : v; }
static inline unsigned int _rotr(unsigned int v, int s) { s &= 31; return s ? (v >> s) | (v << (32 - s)) : v; }
static inline unsigned long long _rotl64(unsigned long long v, int s) { s &= 63; return s ? (v << s) | (v >> (64 - s)) : v; }
static inline unsigned long long _rotr64(unsigned long long v, int s) { s &= 63; return s ? (v >> s) | (v << (64 - s)) : v; }
static inline unsigned short _byteswap_ushort(unsigned short v) { return __builtin_bswap16(v); }
static inline unsigned int _byteswap_ulong(unsigned int v) { return __builtin_bswap32(v); }
static inline unsigned long long _byteswap_uint64(unsigned long long v) { return __builtin_bswap64(v); }
template <class I> static inline unsigned char _BitScanForward(I *index, unsigned int mask)
{
    if (!mask) return 0;
    *index = (I)__builtin_ctz(mask);
    return 1;
}
template <class I> static inline unsigned char _BitScanReverse(I *index, unsigned int mask)
{
    if (!mask) return 0;
    *index = (I)(31u - (unsigned int)__builtin_clz(mask));
    return 1;
}
template <class I> static inline unsigned char _BitScanForward64(I *index, unsigned long long mask)
{
    if (!mask) return 0;
    *index = (I)__builtin_ctzll(mask);
    return 1;
}
template <class I> static inline unsigned char _BitScanReverse64(I *index, unsigned long long mask)
{
    if (!mask) return 0;
    *index = (I)(63u - (unsigned int)__builtin_clzll(mask));
    return 1;
}
static inline unsigned int __popcnt(unsigned int v) { return (unsigned int)__builtin_popcount(v); }
static inline unsigned int __lzcnt(unsigned int v) { return v ? (unsigned int)__builtin_clz(v) : 32u; }
}
#endif
#endif

// ---------------------------------------------------------------------------------------------------------------
// 2. Hex-Rays helpers (defs.h). The decompile's sized types are fixed-width: _DWORD is 32 bits on every target,
// which is what the original x86 code meant, also where it held a pointer (those are the 64-bit bugs to fix).
// ---------------------------------------------------------------------------------------------------------------
#if defined(__cplusplus)
#include <type_traits>
typedef int8_t _BYTE_SIGNED_unused;
typedef uint8_t _BYTE;
typedef uint16_t _WORD;
typedef uint32_t _DWORD;
typedef uint64_t _QWORD;
typedef int8_t __int8_t_hr;
typedef bool _BOOL1;
typedef int32_t _BOOL4;
typedef uint8_t _UNKNOWN;

#include "../universal/partial_access.h"

// x87 / SSE compare-flag helpers Hex-Rays emits for float compares it could not fold.
#define __SETP__(a, b) (std::isnan((double)(a)) || std::isnan((double)(b)))
template <class T> static inline T __CFADD__(T a, T b) { return (T)((T)(a + b) < a); }
template <class T> static inline bool __CFSUB__(T a, T b) { return a < b; }
template <class T> static inline bool __OFSUB__(T a, T b)
{
    typedef typename std::make_signed<T>::type S;
    S r;
    return __builtin_sub_overflow((S)a, (S)b, &r);
}
template <class T> static inline bool __OFADD__(T a, T b)
{
    typedef typename std::make_signed<T>::type S;
    S r;
    return __builtin_add_overflow((S)a, (S)b, &r);
}
#endif // __cplusplus

// ---------------------------------------------------------------------------------------------------------------
// 3. MS CRT names
// ---------------------------------------------------------------------------------------------------------------
#if !defined(_MSC_VER)
#include <strings.h>
#include <wchar.h>

// rand(): the MS CRT returns 0..32767 (RAND_MAX 0x7FFF) and the engine's callers scale by 1/32768, 1/32767 or `% n`. glibc's
// rand() returns up to 2^31-1, so every one of those expressions came out 65536 times too large. The first symptom was
// GaussianRandom (rejection sampling on x, y in [-1, 1)) never accepting a sample: the renderer's particle-cloud setup spun
// forever. rand() is mapped to the MS range; the high 15 bits are taken, as the MS CRT's linear generator does.
#undef RAND_MAX
#define RAND_MAX 0x7FFF
static inline int pcompat_rand(void) { return (int)((unsigned)rand() >> 16) & 0x7FFF; }
#define rand() pcompat_rand()
#if defined(__cplusplus)
namespace std { using ::pcompat_rand; } // library headers that spell it std::rand() (std::random_shuffle) expand to std::pcompat_rand()
#endif
#define _stricmp strcasecmp
#define _strnicmp strncasecmp
#define stricmp strcasecmp
#define strnicmp strncasecmp
#define _strcmpi strcasecmp
#define strcmpi strcasecmp
#define _wcsicmp wcscasecmp
#define _snprintf snprintf
#define _vsnprintf vsnprintf
#define _snwprintf swprintf
#define _strdup strdup
#define _fileno fileno
#define _isnan(x) std::isnan(x)
#define _finite(x) std::isfinite(x)
#define _hypot hypot
#define _copysign copysign
#define _chgsign(x) (-(x))
#define _access access
#define _unlink unlink
#define _getcwd getcwd
#define _chdir chdir
#define _rmdir rmdir
#define _putenv putenv
#define _timezone timezone
#define _tzset tzset
#define _getpid getpid
#define _fseeki64 fseeko
#define _ftelli64 ftello
#define _atoi64 atoll
#define _strtoi64 strtoll
#define _strtoui64 strtoull
#define ARRAYSIZE(a) (sizeof(a) / sizeof((a)[0]))
#define _MAX_PATH 260
#define MAX_PATH 260
#define _MAX_FNAME 256
#define _MAX_EXT 256
#define _MAX_DIR 256
#define _MAX_DRIVE 3
#define _TRUNCATE ((size_t)-1)

#if defined(__cplusplus)
extern "C++" {
static inline char *_strlwr(char *s) { for (char *p = s; *p; ++p) *p = (char)tolower((unsigned char)*p); return s; }
static inline char *_strupr(char *s) { for (char *p = s; *p; ++p) *p = (char)toupper((unsigned char)*p); return s; }
static inline char *strlwr(char *s) { return _strlwr(s); }
static inline char *strupr(char *s) { return _strupr(s); }
static inline char *pcompat_utoa(unsigned long long v, char *buf, int radix, bool neg)
{
    char tmp[72];
    int n = 0;
    if (radix < 2 || radix > 36) radix = 10;
    do { int d = (int)(v % (unsigned)radix); tmp[n++] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v /= (unsigned)radix; } while (v);
    char *o = buf;
    if (neg) *o++ = '-';
    while (n) *o++ = tmp[--n];
    *o = 0;
    return buf;
}
static inline char *_itoa(int v, char *buf, int radix)
{
    return (radix == 10 && v < 0) ? pcompat_utoa(0ull - (unsigned long long)(long long)v, buf, radix, true)
                                  : pcompat_utoa((unsigned int)v, buf, radix, false);
}
static inline char *itoa(int v, char *buf, int radix) { return _itoa(v, buf, radix); }
static inline char *_ultoa(unsigned long v, char *buf, int radix) { return pcompat_utoa(v, buf, radix, false); }
static inline char *_ui64toa(unsigned long long v, char *buf, int radix) { return pcompat_utoa(v, buf, radix, false); }
static inline char *_i64toa(long long v, char *buf, int radix)
{
    return (radix == 10 && v < 0) ? pcompat_utoa(0ull - (unsigned long long)v, buf, radix, true)
                                  : pcompat_utoa((unsigned long long)v, buf, radix, false);
}
static inline int _vscprintf(const char *fmt, va_list ap)
{
    va_list c;
    va_copy(c, ap);
    int n = vsnprintf(nullptr, 0, fmt, c);
    va_end(c);
    return n;
}
static inline int _scprintf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(nullptr, 0, fmt, ap);
    va_end(ap);
    return n;
}
// Secure-CRT forms: the buffer size is honoured and the result always terminated, like MSVC's _TRUNCATE mode.
static inline int strcpy_s(char *d, size_t n, const char *s)
{
    if (!d || !n) return 22;
    size_t l = strlen(s);
    if (l >= n) l = n - 1;
    memcpy(d, s, l);
    d[l] = 0;
    return 0;
}
template <size_t N> static inline int strcpy_s(char (&d)[N], const char *s) { return strcpy_s(d, N, s); }
static inline int strncpy_s(char *d, size_t n, const char *s, size_t c)
{
    if (!d || !n) return 22;
    size_t l = strnlen(s, c);
    if (l >= n) l = n - 1;
    memcpy(d, s, l);
    d[l] = 0;
    return 0;
}
template <size_t N> static inline int strncpy_s(char (&d)[N], const char *s, size_t c) { return strncpy_s(d, N, s, c); }
static inline int strcat_s(char *d, size_t n, const char *s)
{
    size_t l = strnlen(d, n);
    return l >= n ? 22 : strcpy_s(d + l, n - l, s);
}
template <size_t N> static inline int strcat_s(char (&d)[N], const char *s) { return strcat_s(d, N, s); }
static inline int vsprintf_s(char *d, size_t n, const char *fmt, va_list ap) { return vsnprintf(d, n, fmt, ap); }
static inline int vsnprintf_s(char *d, size_t n, size_t, const char *fmt, va_list ap) { return vsnprintf(d, n, fmt, ap); }
static inline int sprintf_s(char *d, size_t n, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(d, n, fmt, ap);
    va_end(ap);
    return r;
}
template <size_t N> static inline int sprintf_s(char (&d)[N], const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(d, N, fmt, ap);
    va_end(ap);
    return r;
}
static inline int _snprintf_s(char *d, size_t n, size_t, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(d, n, fmt, ap);
    va_end(ap);
    return r;
}
template <size_t N> static inline int _snprintf_s(char (&d)[N], size_t, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(d, N, fmt, ap);
    va_end(ap);
    return r;
}
template <size_t N> static inline int vsprintf_s(char (&d)[N], const char *fmt, va_list ap) { return vsnprintf(d, N, fmt, ap); }
template <size_t N> static inline int strcat_s(char (&d)[N], const char *s, size_t) { return strcat_s(d, N, s); }
static inline int fopen_s(FILE **f, const char *name, const char *mode)
{
    *f = fopen(name, mode);
    return *f ? 0 : 2;
}
static inline int _stricmp_l(const char *a, const char *b, void *) { return strcasecmp(a, b); }
}
#endif
#endif // !_MSC_VER

#include "patomic.h"

// The decompile's struct layout checks pin the original 32-bit x86 exe's layout. No build has that layout any more
// (64-bit only), so they are annotations: each LAYOUT32_ASSERT marks a struct whose original size / offsets matter
// for data written by the old exe (zones, saves, demos, network), which is read through explicit 32-bit disk
// structs instead (src/database/db_disk32.h, tools/layout32.py).
#define LAYOUT32_ASSERT(...) static_assert(true, "")

// The current OS thread id.
#define PLAT_CURRENT_THREAD_ID() GetCurrentThreadId()

// ---------------------------------------------------------------------------------------------------------------
// 4. Win32 type names
// ---------------------------------------------------------------------------------------------------------------
#if !defined(_WIN32)
#include "win_types.h"
#endif

// Pointer-width helpers for code that still stores a pointer in an int-sized slot. PCOMPAT_PTR_TO_U32 traps when
// the pointer does not fit, so a truncation shows up at the cast instead of as memory corruption later.
#if defined(__cplusplus)
static inline uint32_t pcompat_ptr_to_u32(const void *p)
{
    uintptr_t v = (uintptr_t)p;
#if defined(PLAT_64BIT)
    if (v > 0xFFFFFFFFull) __builtin_trap();
#endif
    return (uint32_t)v;
}
#endif
