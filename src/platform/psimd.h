// psimd.h - x86 SSE intrinsics on every target.
// x86 / x86-64: the compiler's own <immintrin.h>. Other targets use the installed SIMDe headers, which
// implements the same _mm_* API with NEON or scalar code, so math/skinning/physics code is unchanged.
#pragma once
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#include <immintrin.h>
#else
#define SIMDE_ENABLE_NATIVE_ALIASES
#include <simde/x86/sse4.1.h>
#endif
