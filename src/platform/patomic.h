// patomic.h - the MSVC Interlocked* / barrier / timestamp intrinsics on GCC and Clang.
//
// Semantics match MSVC: full barriers (sequentially consistent), ExchangeAdd / Exchange / CompareExchange return
// the previous value, Increment / Decrement return the new one.
//
// The Interlocked* names without a 64 suffix operate on a 32-bit LONG, and the decompile relies on that: a decrement is
// written InterlockedExchangeAdd(&x, 0xFFFFFFFF), which is -1 only on a 32-bit operand. `long` is 64 bits on LP64 hosts, so
// an operand declared `long` silently turns that into "add 4294967295" and no lock built on it ever releases. These
// templates therefore accept 32-bit operands only (static_assert); declare such fields LONG / int32_t / unsigned int. The
// *64 forms take 64-bit operands.
// Included by pcompat.h on every non-MSVC build. New code uses std::atomic instead.
#pragma once
#if !defined(_MSC_VER) && defined(__cplusplus)

#include <stdint.h>
#include <type_traits>

#define PCOMPAT_ATOMIC_T(T) typename std::remove_volatile<T>::type
#define PCOMPAT_INTERLOCKED_32(T) \
    static_assert(sizeof(T) == 4, "Interlocked* (no 64 suffix) operates on a 32-bit LONG: a `long` operand is 64 bits here; use LONG/int32_t")

template <class T, class V> static inline T _InterlockedExchangeAdd(volatile T *dst, V v)
{
    PCOMPAT_INTERLOCKED_32(T);
    return __atomic_fetch_add(dst, (T)v, __ATOMIC_SEQ_CST);
}
template <class T, class V> static inline T _InterlockedExchange(volatile T *dst, V v)
{
    PCOMPAT_INTERLOCKED_32(T);
    return __atomic_exchange_n(dst, (T)v, __ATOMIC_SEQ_CST);
}
template <class T, class V, class C> static inline T _InterlockedCompareExchange(volatile T *dst, V exchange, C comparand)
{
    PCOMPAT_INTERLOCKED_32(T);
    T expected = (T)comparand;
    __atomic_compare_exchange_n(dst, &expected, (T)exchange, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return expected;
}
template <class T> static inline T _InterlockedIncrement(volatile T *dst)
{
    PCOMPAT_INTERLOCKED_32(T);
    return __atomic_add_fetch(dst, (T)1, __ATOMIC_SEQ_CST);
}
template <class T> static inline T _InterlockedDecrement(volatile T *dst)
{
    PCOMPAT_INTERLOCKED_32(T);
    return __atomic_sub_fetch(dst, (T)1, __ATOMIC_SEQ_CST);
}
template <class T, class V> static inline T _InterlockedAnd(volatile T *dst, V v)
{
    PCOMPAT_INTERLOCKED_32(T);
    return __atomic_fetch_and(dst, (T)v, __ATOMIC_SEQ_CST);
}
template <class T, class V> static inline T _InterlockedOr(volatile T *dst, V v)
{
    PCOMPAT_INTERLOCKED_32(T);
    return __atomic_fetch_or(dst, (T)v, __ATOMIC_SEQ_CST);
}
template <class T, class V> static inline T _InterlockedXor(volatile T *dst, V v)
{
    PCOMPAT_INTERLOCKED_32(T);
    return __atomic_fetch_xor(dst, (T)v, __ATOMIC_SEQ_CST);
}

// 64-bit operands
template <class T, class V> static inline T _InterlockedExchangeAdd64(volatile T *dst, V v)
{
    static_assert(sizeof(T) == 8, "_InterlockedExchangeAdd64 on a non-64-bit operand");
    return __atomic_fetch_add(dst, (T)v, __ATOMIC_SEQ_CST);
}
template <class T, class V> static inline T _InterlockedExchange64(volatile T *dst, V v)
{
    static_assert(sizeof(T) == 8, "_InterlockedExchange64 on a non-64-bit operand");
    return __atomic_exchange_n(dst, (T)v, __ATOMIC_SEQ_CST);
}
template <class T, class V, class C> static inline T _InterlockedCompareExchange64(volatile T *dst, V exchange, C comparand)
{
    static_assert(sizeof(T) == 8, "_InterlockedCompareExchange64 on a non-64-bit operand");
    T expected = (T)comparand;
    __atomic_compare_exchange_n(dst, &expected, (T)exchange, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return expected;
}
template <class T, class V> static inline T InterlockedExchange64(volatile T *dst, V v) { return _InterlockedExchange64(dst, v); }

static inline void *InterlockedExchangePointer(void *volatile *dst, void *v)
{
    return __atomic_exchange_n(dst, v, __ATOMIC_SEQ_CST);
}
static inline void *InterlockedCompareExchangePointer(void *volatile *dst, void *exchange, void *comparand)
{
    void *expected = comparand;
    __atomic_compare_exchange_n(dst, &expected, exchange, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return expected;
}
template <class P> static inline P *InterlockedExchangePointer(P *volatile *dst, P *v)
{
    return __atomic_exchange_n(dst, v, __ATOMIC_SEQ_CST);
}
template <class P, class Q, class R> static inline P *InterlockedCompareExchangePointer(P *volatile *dst, Q exchange, R comparand)
{
    P *expected = (P *)comparand;
    __atomic_compare_exchange_n(dst, &expected, (P *)exchange, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return expected;
}

#define InterlockedExchangeAdd _InterlockedExchangeAdd
#define InterlockedExchange _InterlockedExchange
#define InterlockedCompareExchange _InterlockedCompareExchange
#define InterlockedCompareExchange64 _InterlockedCompareExchange64
#define InterlockedIncrement _InterlockedIncrement
#define InterlockedDecrement _InterlockedDecrement
#define InterlockedAnd _InterlockedAnd
#define InterlockedOr _InterlockedOr

#define _ReadWriteBarrier() __atomic_signal_fence(__ATOMIC_SEQ_CST)
#define _ReadBarrier() __atomic_signal_fence(__ATOMIC_SEQ_CST)
#define _WriteBarrier() __atomic_signal_fence(__ATOMIC_SEQ_CST)
#define MemoryBarrier() __atomic_thread_fence(__ATOMIC_SEQ_CST)

#if defined(__x86_64__)
#define YieldProcessor() __builtin_ia32_pause()
#elif defined(__aarch64__)
#define YieldProcessor() __asm__ volatile("yield")
#else
#define YieldProcessor() ((void)0)
#endif

// __rdtsc: a raw, fast, monotonic tick. Only ever used for relative timing in profiling code here, so any
// constant-rate counter will do: the TSC on x86, the virtual counter on ARM64, steady_clock elsewhere.
#if defined(__x86_64__)
#include <x86intrin.h>
#elif defined(__aarch64__)
static inline unsigned long long __rdtsc()
{
    unsigned long long v;
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(v));
    return v;
}
#else
#include <chrono>
static inline unsigned long long __rdtsc()
{
    return (unsigned long long)std::chrono::steady_clock::now().time_since_epoch().count();
}
#endif

#endif
